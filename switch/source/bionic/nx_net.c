/* nx_net.c -- real sockets for the Android libraries: the Linux/bionic socket API on top of
 * the Switch network service (libnx "bsd"). See nx_net.h. IPv4 only: an IPv6 socket is
 * refused, which makes gRPC fall back to IPv4. MIT (see LICENSE). */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <switch.h>

#include "fakefd.h"
#include "nx_net.h"
#include "util.h"

/* ---- Linux-side numbers --------------------------------------------------------------- */
#define LX_AF_INET        2
#define LX_AF_INET6       10
#define LX_SOCK_NONBLOCK  0x800
#define LX_SOCK_CLOEXEC   0x80000
#define LX_O_NONBLOCK     0x800
#define LX_F_GETFL        3
#define LX_F_SETFL        4
#define LX_FIONREAD       0x541B
#define LX_FIONBIO        0x5421
#define LX_SOL_SOCKET     1
#define LX_MSG_PEEK       0x2
#define LX_MSG_DONTWAIT   0x40
#define LX_MSG_WAITALL    0x100
#define LX_EAI_NONAME     8
#define LX_EAI_FAIL       4
#define LX_EAI_MEMORY     10
#define LX_AI_PASSIVE     1

typedef struct { uint16_t family; uint16_t port; uint32_t addr; uint8_t zero[8]; } lx_sockaddr_in;
typedef struct { void *base; size_t len; } lx_iovec;
typedef struct {
  void *name; uint32_t namelen; lx_iovec *iov; size_t iovlen;
  void *control; size_t controllen; int flags;
} lx_msghdr;
typedef struct lx_addrinfo {
  int flags, family, socktype, protocol; uint32_t addrlen;
  char *canonname; void *addr; struct lx_addrinfo *next;
} lx_addrinfo;

static int g_net_up;
#define NX_SOCK_FDS 1024
static uint8_t g_is_sock[NX_SOCK_FDS];
#ifdef NIER_STANDALONE
#include "nx_loop.h"
/* Keep the SDK descriptor for fcntl, options and descriptor ownership.
 * A loopback client uses the embedded stream for all data and polling. */
static int local_stream[NX_SOCK_FDS], local_flags[NX_SOCK_FDS];
int nx_net_local(int fd) {
  return fd >= 0 && fd < NX_SOCK_FDS ? local_stream[fd] : 0;
}
#endif
#ifdef NIER_EMU
/* Eden accepts these switches but returns zero on readback. gRPC verifies both
 * before connect. Leave SO_ERROR and other live socket state with BSD. */
static struct { uint8_t nodelay, reuseaddr; } g_options[NX_SOCK_FDS];
static uint8_t *saved_option(int fd, int level, int name) {
  if (fd < 0 || fd >= NX_SOCK_FDS || !g_is_sock[fd]) return NULL;
  if (level == IPPROTO_TCP && name == TCP_NODELAY) return &g_options[fd].nodelay;
  if (level == SOL_SOCKET && name == SO_REUSEADDR) return &g_options[fd].reuseaddr;
  return NULL;
}
#endif

static int is_sock(int fd) { return fd >= 0 && fd < NX_SOCK_FDS && g_is_sock[fd]; }
void nx_net_forget(int fd) {
  if (fd < 0 || fd >= NX_SOCK_FDS) return;
#ifdef NIER_STANDALONE
  if (local_stream[fd]) nx_loop_close(local_stream[fd]);
  local_stream[fd] = local_flags[fd] = 0;
#endif
  g_is_sock[fd] = 0;
#ifdef NIER_EMU
  memset(&g_options[fd], 0, sizeof g_options[fd]);
#endif
}

/* newlib error number -> Linux error number (the libraries read errno as Linux values). */
static int lx_errno(int e) {
  switch (e) {
    case EINPROGRESS:     return 115;  case EALREADY:      return 114;
    case EISCONN:         return 106;  case ENOTCONN:      return 107;
    case ECONNREFUSED:    return 111;  case ECONNRESET:    return 104;
    case ETIMEDOUT:       return 110;  case EADDRINUSE:    return 98;
    case ENETUNREACH:     return 101;  case EHOSTUNREACH:  return 113;
    case ECONNABORTED:    return 103;  case EMSGSIZE:      return 90;
    case ENOBUFS:         return 105;  case EAFNOSUPPORT:  return 97;
    case ENOTSOCK:        return 88;   case EOPNOTSUPP:    return 95;
    case EPROTONOSUPPORT: return 93;   case EADDRNOTAVAIL: return 99;
    case ENETDOWN:        return 100;  case EDESTADDRREQ:  return 89;
    case EPROTOTYPE:      return 91;   case ENOPROTOOPT:   return 92;
    case ENETRESET:       return 102;
    default:              return e;    /* EAGAIN, EINTR, EBADF, EINVAL, EPIPE... are equal */
  }
}
static long fail(void) { errno = lx_errno(errno); return -1; }
static size_t io_len(size_t len) { return len > NX_NET_MAX_IO ? NX_NET_MAX_IO : len; }

/* Traffic summary, at most one line a second while something moves: bytes in and out, how
 * many reads found nothing, and poll calls. Enough to tell a stalled transfer from a slow one. */
static struct { uint64_t in, out, empty, polls, last_tick, poll_ns, poll_ready, poll_timeout_ms; } g_traffic;
static void traffic(long got, int sending) {
  if (got > 0) { if (sending) g_traffic.out += (uint64_t)got; else g_traffic.in += (uint64_t)got; }
  else if (!sending) g_traffic.empty++;
  const uint64_t now = armGetSystemTick();
  if (armTicksToNs(now - g_traffic.last_tick) < 1000000000ull) return;
  g_traffic.last_tick = now;
  debugPrintf("[net] traffic: %llu bytes in, %llu out, %llu empty reads, %llu polls (%llu ready, %llu ms inside, %llu ms asked)\n",
              (unsigned long long)g_traffic.in, (unsigned long long)g_traffic.out,
              (unsigned long long)g_traffic.empty, (unsigned long long)g_traffic.polls,
              (unsigned long long)g_traffic.poll_ready, (unsigned long long)(g_traffic.poll_ns / 1000000),
              (unsigned long long)g_traffic.poll_timeout_ms);
}

int nx_net_init(void) {
  if (g_net_up) return 1;
  SocketInitConfig cfg = *socketGetDefaultInitConfig();
  cfg.num_bsd_sessions = 8;            /* each call that waits holds one session */
  const Result rc = socketInitialize(&cfg);
  g_net_up = R_SUCCEEDED(rc);
  debugPrintf("[net] network service: %s (rc=0x%x)\n", g_net_up ? "up" : "unavailable", (unsigned)rc);
  return g_net_up;
}
int nx_net_is_up(void) { return g_net_up; }

/* Linux address -> BSD address. Returns the BSD length, or 0 if it cannot be expressed. */
static socklen_t to_bsd(const void *addr, unsigned len, struct sockaddr_in *out) {
  if (!addr || len < sizeof(lx_sockaddr_in)) return 0;
  const lx_sockaddr_in *in = addr;
  memset(out, 0, sizeof *out);
  out->sin_len = sizeof *out;
  out->sin_family = AF_INET;
  if (in->family == LX_AF_INET) {
    out->sin_port = in->port; out->sin_addr.s_addr = in->addr;
    return sizeof *out;
  }
  if (in->family == LX_AF_INET6 && len >= 28) {      /* ::ffff:a.b.c.d */
    const uint8_t *b = addr;                          /* family, port, flowinfo, addr[16] */
    static const uint8_t mapped[12] = { 0,0,0,0,0,0,0,0,0,0,0xff,0xff };
    if (memcmp(b + 8, mapped, 12)) return 0;
    memcpy(&out->sin_port, b + 2, 2); memcpy(&out->sin_addr.s_addr, b + 20, 4);
    return sizeof *out;
  }
  return 0;
}
/* BSD address -> Linux address in the caller's buffer. */
static void from_bsd(const struct sockaddr_in *in, void *addr, unsigned *len) {
  if (!addr || !len) return;
  lx_sockaddr_in o = { LX_AF_INET, in->sin_port, in->sin_addr.s_addr, {0} };
  memcpy(addr, &o, *len < sizeof o ? *len : sizeof o);
  *len = sizeof o;
}
static int bsd_flags(int f) {
  int o = 0;
  if (f & LX_MSG_PEEK)     o |= MSG_PEEK;
  if (f & LX_MSG_DONTWAIT) o |= MSG_DONTWAIT;
  if (f & LX_MSG_WAITALL)  o |= MSG_WAITALL;
  return o;                              /* MSG_NOSIGNAL: there are no signals here */
}
static const char *ip_text(const struct sockaddr_in *a, char *buf, size_t cap) {
  const uint8_t *b = (const uint8_t *)&a->sin_addr.s_addr;
  snprintf(buf, cap, "%u.%u.%u.%u:%u", b[0], b[1], b[2], b[3], (unsigned)ntohs(a->sin_port));
  return buf;
}

int nx_net_socket(int domain, int type, int proto) {
  if (!g_net_up || domain != LX_AF_INET) { errno = 97 /* EAFNOSUPPORT */; return -1; }
  const int fd = socket(AF_INET, type & 0xf, proto);
  if (fd < 0) return (int)fail();
  if (fd < NX_SOCK_FDS) g_is_sock[fd] = 1;
  if (type & LX_SOCK_NONBLOCK) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  debugPrintf("[net] socket(type=%d) -> fd %d\n", type & 0xf, fd);
  return fd;
}
int nx_net_connect(int fd, const void *addr, unsigned len) {
  struct sockaddr_in a; char t[32];
  const socklen_t al = to_bsd(addr, len, &a);
  if (!al) { errno = 97; return -1; }
#ifdef NIER_STANDALONE
  if (a.sin_addr.s_addr != htonl(INADDR_LOOPBACK) || !is_sock(fd)) { errno = 13; return -1; }
  if (nx_net_local(fd)) { errno = 106; return -1; }
  int stream = nx_loop_open(ntohs(a.sin_port));
  if (stream < 0) return (int)fail();
  local_flags[fd] = (fcntl(fd, F_GETFL, 0) & O_NONBLOCK) ? MSG_DONTWAIT : 0;
  local_stream[fd] = stream;
  const int r = 0;
#else
  const int r = connect(fd, (struct sockaddr *)&a, al);
#endif
  int e = errno;
#ifdef NIER_EMU
  /* Nonblocking connects on a Windows socket backend may report WSAEWOULDBLOCK. */
  if (r < 0 && e == EWOULDBLOCK) e = EINPROGRESS;
#endif
  debugPrintf("[net] connect(fd %d, %s) -> %d%s\n", fd, ip_text(&a, t, sizeof t), r,
              r < 0 ? (e == EINPROGRESS ? " (in progress)" : " (failed)") : "");
  errno = e;
  return r < 0 ? (int)fail() : r;
}
int nx_net_bind(int fd, const void *addr, unsigned len) {
  struct sockaddr_in a;
  const socklen_t al = to_bsd(addr, len, &a);
  if (!al) { errno = 97; return -1; }
  return bind(fd, (struct sockaddr *)&a, al) < 0 ? (int)fail() : 0;
}
int nx_net_listen(int fd, int backlog) { return listen(fd, backlog) < 0 ? (int)fail() : 0; }
int nx_net_accept(int fd, void *addr, unsigned *len) {
  struct sockaddr_in a; socklen_t al = sizeof a;
  const int r = accept(fd, (struct sockaddr *)&a, &al);
  if (r < 0) return (int)fail();
  if (r < NX_SOCK_FDS) g_is_sock[r] = 1;
  from_bsd(&a, addr, len);
  return r;
}
static long stream_send(int fd, const void *buf, size_t len, int flags) {
#ifdef NIER_STANDALONE
  if (nx_net_local(fd)) return nx_loop_send(local_stream[fd], buf, len, flags | local_flags[fd]);
#endif
  return send(fd, buf, io_len(len), flags);
}

static long stream_recv(int fd, void *buf, size_t len, int flags, struct sockaddr_in *addr, socklen_t *alen) {
#ifdef NIER_STANDALONE
  if (nx_net_local(fd)) {
    if (addr) {
      *addr = (struct sockaddr_in){.sin_len = sizeof *addr, .sin_family = AF_INET,
          .sin_port = htons(nx_loop_port(local_stream[fd], 1)), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
      *alen = sizeof *addr;
    }
    return nx_loop_recv(local_stream[fd], buf, len, flags | local_flags[fd]);
  }
#endif
  return addr ? recvfrom(fd, buf, len, flags, (struct sockaddr *)addr, alen) : recv(fd, buf, io_len(len), flags);
}

long nx_net_send(int fd, const void *buf, size_t len, int flags) {
  const long r = stream_send(fd, buf, len, bsd_flags(flags));
  traffic(r, 1);
  return r < 0 ? fail() : r;
}
long nx_net_recv(int fd, void *buf, size_t len, int flags) {
  const long r = stream_recv(fd, buf, len, bsd_flags(flags), NULL, NULL);
  { const int e = errno; traffic(r, 0); errno = e; }
  return r < 0 ? fail() : r;
}
/* A connected socket is written with send(): a send-to request without an address is a
 * separate service command, and the test emulator fails on it. */
static long send_to(int fd, const void *buf, size_t len, int flags, const struct sockaddr *to, socklen_t tolen) {
#ifdef NIER_STANDALONE
  if (nx_net_local(fd)) return stream_send(fd, buf, len, flags);
#endif
  return to ? sendto(fd, buf, len, flags, to, tolen) : stream_send(fd, buf, len, flags);
}
long nx_net_sendto(int fd, const void *buf, size_t len, int flags, const void *addr, unsigned alen) {
  struct sockaddr_in a;
  const socklen_t al = addr ? to_bsd(addr, alen, &a) : 0;
  if (addr && !al) { errno = 97; return -1; }
  const long r = send_to(fd, buf, len, bsd_flags(flags), al ? (struct sockaddr *)&a : NULL, al);
  return r < 0 ? fail() : r;
}
long nx_net_recvfrom(int fd, void *buf, size_t len, int flags, void *addr, unsigned *alen) {
  struct sockaddr_in a; socklen_t al = sizeof a;
  memset(&a, 0, sizeof a);
  const long r = stream_recv(fd, buf, len, bsd_flags(flags), addr ? &a : NULL, &al);
  if (r < 0) return fail();
  if (addr) from_bsd(&a, addr, alen);
  return r;
}
/* The service has no sendmsg/recvmsg. A stream socket may move fewer bytes than asked, so
 * sendmsg gathers what fits in one buffer and recvmsg fills the first buffer only; the
 * callers (gRPC's TCP code) carry on from the returned count. */
#define NX_SENDMSG_MAX (64 * 1024)
long nx_net_sendmsg(int fd, const void *msg, int flags) {
  const lx_msghdr *m = msg;
  if (!m || !m->iovlen) return 0;
  struct sockaddr_in a;
  const socklen_t al = m->name ? to_bsd(m->name, m->namelen, &a) : 0;
  const struct sockaddr *to = al ? (struct sockaddr *)&a : NULL;
  long r;
  if (m->iovlen == 1) {
    r = send_to(fd, m->iov[0].base, m->iov[0].len, bsd_flags(flags), to, al);
  } else {
    size_t total = 0;
    for (size_t i = 0; i < m->iovlen && total < NX_SENDMSG_MAX; i++) total += m->iov[i].len;
    if (total > NX_SENDMSG_MAX) total = NX_SENDMSG_MAX;
    uint8_t *tmp = malloc(total ? total : 1);
    if (!tmp) { errno = ENOMEM; return -1; }
    size_t at = 0;
    for (size_t i = 0; i < m->iovlen && at < total; i++) {
      const size_t n = m->iov[i].len < total - at ? m->iov[i].len : total - at;
      memcpy(tmp + at, m->iov[i].base, n); at += n;
    }
    r = send_to(fd, tmp, total, bsd_flags(flags), to, al);
    const int e = errno; free(tmp); errno = e;
  }
  const int saved = errno;
  traffic(r, 1);
  errno = saved;
  return r < 0 ? fail() : r;
}
long nx_net_recvmsg(int fd, void *msg, int flags) {
  lx_msghdr *m = msg;
  if (!m || !m->iovlen) return 0;
  struct sockaddr_in a; socklen_t al = sizeof a;
  memset(&a, 0, sizeof a);
  size_t i = 0;
  while (i + 1 < m->iovlen && !m->iov[i].len) i++;
  const long r = stream_recv(fd, m->iov[i].base, m->iov[i].len, bsd_flags(flags), m->name ? &a : NULL, &al);
  { const int e = errno; traffic(r, 0); errno = e; }
  if (r < 0) return fail();
  if (m->name) from_bsd(&a, m->name, &m->namelen);
  m->controllen = 0; m->flags = 0;
  return r;
}
int nx_net_shutdown(int fd, int how) {
#ifdef NIER_STANDALONE
  if (nx_net_local(fd)) return nx_loop_shutdown(local_stream[fd], how) < 0 ? (int)fail() : 0;
#endif
  return shutdown(fd, how) < 0 ? (int)fail() : 0;
}

/* Linux socket option -> BSD. Returns 0 when the option has no counterpart (answered as
 * accepted: keep-alive tuning, IP-level options and the like). */
static int map_opt(int level, int name, int *blevel, int *bname) {
  if (level == LX_SOL_SOCKET) {
    *blevel = SOL_SOCKET;
    switch (name) {
      case 2:  *bname = SO_REUSEADDR; return 1;   case 3:  *bname = SO_TYPE;      return 1;
      case 4:  *bname = SO_ERROR;     return 1;   case 6:  *bname = SO_BROADCAST; return 1;
      case 7:  *bname = SO_SNDBUF;    return 1;   case 8:  *bname = SO_RCVBUF;    return 1;
      case 9:  *bname = SO_KEEPALIVE; return 1;   case 13: *bname = SO_LINGER;    return 1;
      case 15: *bname = SO_REUSEPORT; return 1;   case 20: *bname = SO_RCVTIMEO;  return 1;
      case 21: *bname = SO_SNDTIMEO;  return 1;
    }
    return 0;
  }
  if (level == IPPROTO_TCP && name == 1) { *blevel = IPPROTO_TCP; *bname = TCP_NODELAY; return 1; }
  return 0;
}
int nx_net_setsockopt(int fd, int level, int name, const void *val, unsigned len) {
  int bl, bn;
  if (!map_opt(level, name, &bl, &bn)) return 0;
  if (setsockopt(fd, bl, bn, val, len) < 0)
    debugPrintf("[net] setsockopt(fd %d, level %d, option %d) refused (errno %d); ignored\n", fd, level, name, errno);
#ifdef NIER_EMU
  else if (val && len >= sizeof(int)) {
    uint8_t *saved = saved_option(fd, bl, bn);
    int value;
    memcpy(&value, val, sizeof value);
    if (saved) *saved = value ? 2 : 1;
  }
#endif
  return 0;
}
int nx_net_getsockopt(int fd, int level, int name, void *val, unsigned *len) {
  int bl, bn;
  if (!map_opt(level, name, &bl, &bn)) {
    if (val && len && *len >= sizeof(int)) { memset(val, 0, *len); *len = sizeof(int); }
    return 0;
  }
#ifdef NIER_EMU
  const uint8_t *saved = saved_option(fd, bl, bn);
  if (saved && *saved && val && len && *len >= sizeof(int)) {
    const int value = *saved - 1;
    memcpy(val, &value, sizeof value);
    *len = sizeof value;
    return 0;
  }
#endif
  socklen_t l = len ? *len : 0;
  if (getsockopt(fd, bl, bn, val, &l) < 0) return (int)fail();
  if (len) *len = l;
  if (bn == SO_ERROR && val && l >= sizeof(int)) { int e; memcpy(&e, val, sizeof e); e = lx_errno(e); memcpy(val, &e, sizeof e); }
  return 0;
}
int nx_net_getsockname(int fd, void *addr, unsigned *len) {
  struct sockaddr_in a; socklen_t al = sizeof a;
#ifdef NIER_STANDALONE
  if (nx_net_local(fd)) {
    a = (struct sockaddr_in){.sin_len = sizeof a, .sin_family = AF_INET,
        .sin_port = htons(nx_loop_port(local_stream[fd], 0)), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    from_bsd(&a, addr, len);
    return 0;
  }
#endif
  if (getsockname(fd, (struct sockaddr *)&a, &al) < 0) return (int)fail();
  from_bsd(&a, addr, len);
  return 0;
}
int nx_net_getpeername(int fd, void *addr, unsigned *len) {
  struct sockaddr_in a; socklen_t al = sizeof a;
#ifdef NIER_STANDALONE
  if (nx_net_local(fd)) {
    a = (struct sockaddr_in){.sin_len = sizeof a, .sin_family = AF_INET,
        .sin_port = htons(nx_loop_port(local_stream[fd], 1)), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    from_bsd(&a, addr, len);
    return 0;
  }
#endif
  if (getpeername(fd, (struct sockaddr *)&a, &al) < 0) return (int)fail();
  from_bsd(&a, addr, len);
  return 0;
}

/* One result: the addrinfo and its address in one block; freeaddrinfo frees the chain. */
static lx_addrinfo *make_ai(uint32_t ip, uint16_t port_be, const lx_addrinfo *hints) {
  lx_addrinfo *ai = calloc(1, sizeof *ai + sizeof(lx_sockaddr_in));
  if (!ai) return NULL;
  lx_sockaddr_in *sa = (lx_sockaddr_in *)(ai + 1);
  sa->family = LX_AF_INET; sa->port = port_be; sa->addr = ip;
  ai->family = LX_AF_INET;
  ai->socktype = hints && hints->socktype ? hints->socktype : SOCK_STREAM;
  ai->protocol = hints && hints->protocol ? hints->protocol : (ai->socktype == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP);
  ai->addrlen = sizeof *sa; ai->addr = sa;
  return ai;
}
int nx_net_getaddrinfo(const char *node, const char *service, const void *hints_, void **res) {
  const lx_addrinfo *hints = hints_;
  if (res) *res = NULL;
  if (!res) return LX_EAI_FAIL;
  if (hints && hints->family == LX_AF_INET6) return LX_EAI_NONAME;
  uint16_t port = 0;
  if (service && *service) {
    char *end; const long p = strtol(service, &end, 10);
    if (!*end) port = (uint16_t)p;
    else if (!strcmp(service, "https")) port = 443;
    else if (!strcmp(service, "http")) port = 80;
    else return LX_EAI_NONAME;
  }
  struct in_addr ip;
  if (!node) {
    ip.s_addr = hints && (hints->flags & LX_AI_PASSIVE) ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
  } else if (inet_pton(AF_INET, node, &ip) != 1) {
    if (strchr(node, ':') || !g_net_up) return LX_EAI_NONAME;      /* IPv6 literal */
    struct addrinfo want = { 0 }, *found = NULL;
    want.ai_family = AF_INET; want.ai_socktype = SOCK_STREAM;
    const int rc = getaddrinfo(node, NULL, &want, &found);
    debugPrintf("[net] getaddrinfo(%s) -> %d\n", node, rc);
    if (rc || !found) return LX_EAI_NONAME;
    lx_addrinfo *head = NULL, **tail = &head;
    for (struct addrinfo *f = found; f; f = f->ai_next) {
      if (f->ai_family != AF_INET || !f->ai_addr) continue;
      lx_addrinfo *ai = make_ai(((struct sockaddr_in *)f->ai_addr)->sin_addr.s_addr, htons(port), hints);
      if (!ai) break;
      *tail = ai; tail = &ai->next;
    }
    freeaddrinfo(found);
    if (!head) return LX_EAI_NONAME;
    *res = head;
    return 0;
  }
  lx_addrinfo *ai = make_ai(ip.s_addr, htons(port), hints);
  if (!ai) return LX_EAI_MEMORY;
  *res = ai;
  return 0;
}
void nx_net_freeaddrinfo(void *res) {
  for (lx_addrinfo *ai = res; ai;) { lx_addrinfo *next = ai->next; free(ai); ai = next; }
}
const char *nx_net_gai_strerror(int code) {
  return code == LX_EAI_NONAME ? "host name not known" : code ? "name lookup failed" : "success";
}

/* poll() over sockets and fake fds (pipes, eventfd) together. The fake ones have no kernel
 * object to wait on, a waiting socket call holds one of the service's few sessions, and the
 * test emulator's poll returns late (about 50 ms) whenever it is given a timeout, even with
 * data ready. So nothing waits inside the service: readiness is checked without blocking, and
 * between checks the thread sleeps, 1 ms at first and up to NX_POLL_SLEEP_MAX_MS while idle. */
#define NX_POLL_SLEEP_MAX_MS 8
int nx_net_poll(void *fds_, unsigned long nfds, int timeout) {
  struct pollfd *fds = fds_;
  struct pollfd stack_real[32], *real = stack_real;
  int stack_idx[32], *idx = stack_idx;
  if (nfds > 32) {
    real = malloc(nfds * sizeof *real); idx = malloc(nfds * sizeof *idx);
    if (!real || !idx) { free(real); free(idx); errno = ENOMEM; return -1; }
  }
  unsigned nreal = 0;
  for (unsigned long i = 0; i < nfds; i++) {
    fds[i].revents = 0;
    if (fds[i].fd < 0) continue;
#ifdef NIER_STANDALONE
    if (nx_net_local(fds[i].fd)) continue;
#endif
    if (fakefd_is_fake(fds[i].fd)) continue;
    if (!is_sock(fds[i].fd)) continue;                 /* a file: never reported ready */
    real[nreal] = fds[i]; idx[nreal++] = (int)i;
  }
  const uint64_t start = armGetSystemTick();
  int ready = 0, err = 0, sleep_ms = 1;
  g_traffic.polls++;
  for (;;) {
    ready = 0;
    for (unsigned long i = 0; i < nfds; i++) {
#ifdef NIER_STANDALONE
      int stream = nx_net_local(fds[i].fd);
      if (stream) {
        fds[i].revents = nx_loop_poll(stream, fds[i].events);
        if (fds[i].revents) ready++;
        continue;
      }
#endif
      if (fds[i].fd < 0 || !fakefd_is_fake(fds[i].fd)) continue;
      const int r = fakefd_ready(fds[i].fd) & (fds[i].events | 0x38);
      fds[i].revents = (short)r;
      if (r) ready++;
    }
    if (nreal) {
      const int r = poll(real, nreal, 0);
      if (r < 0) { err = errno; break; }
      for (unsigned k = 0; k < nreal; k++) {
        fds[idx[k]].revents = real[k].revents;
        if (real[k].revents) ready++;
      }
    }
    if (ready || timeout == 0) break;
    const long long elapsed = (long long)(armTicksToNs(armGetSystemTick() - start) / 1000000);
    if (timeout > 0 && elapsed >= timeout) break;
    long long nap = sleep_ms;
    if (timeout > 0 && nap > timeout - elapsed) nap = timeout - elapsed;
    svcSleepThread(nap * 1000000);
    if (sleep_ms < NX_POLL_SLEEP_MAX_MS) sleep_ms *= 2;
  }
  if (real != stack_real) { free(real); free(idx); }
  g_traffic.poll_ns += armTicksToNs(armGetSystemTick() - start);
  if (ready) g_traffic.poll_ready++;
  if (timeout > 0) g_traffic.poll_timeout_ms += (uint64_t)timeout;
  if (err) { errno = lx_errno(err); return -1; }
  return ready;
}

int nx_net_fcntl(int fd, int cmd, long arg) {
  if (!is_sock(fd)) return 0;
  if (cmd == LX_F_GETFL) {
    const int f = fcntl(fd, F_GETFL, 0);
    return f < 0 ? (int)fail() : 2 /* O_RDWR */ | ((f & O_NONBLOCK) ? LX_O_NONBLOCK : 0);
  }
  if (cmd == LX_F_SETFL) {
    int f = fcntl(fd, F_GETFL, 0);
    if (f < 0) return (int)fail();
    f = (arg & LX_O_NONBLOCK) ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK);
#ifdef NIER_STANDALONE
    if (nx_net_local(fd)) local_flags[fd] = (arg & LX_O_NONBLOCK) ? MSG_DONTWAIT : 0;
#endif
    return fcntl(fd, F_SETFL, f) < 0 ? (int)fail() : 0;
  }
  return 0;                                     /* F_GETFD / F_SETFD: nothing to do */
}
int nx_net_ioctl(int fd, unsigned long req, void *arg) {
  if (!is_sock(fd) || !arg) return -1;
  if (req == LX_FIONBIO)  return nx_net_fcntl(fd, LX_F_SETFL, *(int *)arg ? LX_O_NONBLOCK : 0);
#ifdef NIER_STANDALONE
  if (nx_net_local(fd) && req == LX_FIONREAD) {
    *(int *)arg = nx_loop_available(local_stream[fd]);
    return 0;
  }
#endif
  if (req == LX_FIONREAD) return ioctl(fd, FIONREAD, arg) < 0 ? (int)fail() : 0;
  return -1;
}

int nx_net_inet_pton(int af, const char *src, void *dst) {
  if (af == LX_AF_INET)  return inet_pton(AF_INET, src, dst);
  if (af == LX_AF_INET6) return inet_pton(AF_INET6, src, dst);
  errno = 97; return -1;
}
const char *nx_net_inet_ntop(int af, const void *src, char *dst, unsigned size) {
  if (af == LX_AF_INET)  return inet_ntop(AF_INET, src, dst, size);
  if (af == LX_AF_INET6) return inet_ntop(AF_INET6, src, dst, size);
  errno = 97; return NULL;
}

int nx_net_eventfd(unsigned initval, int flags) { (void)flags; return fakefd_eventfd(initval); }
int nx_net_eventfd_read(int fd, uint64_t *value) { return fakefd_read(fd, value, 8) == 8 ? 0 : -1; }
int nx_net_eventfd_write(int fd, uint64_t value) { return fakefd_write(fd, &value, 8) == 8 ? 0 : -1; }
