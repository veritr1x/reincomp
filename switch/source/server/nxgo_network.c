/* Local stream transport for the standalone player. It keeps the game's
 * protocol unchanged, avoids a round trip through the Switch BSD service
 * for every packet and never exposes a player account on a network port.
 *
 * The Go side sees Linux-style negative error numbers and edge-triggered
 * epoll. The Android/Octo client side uses the nx_loop_* calls below.
 * Stream lifecycle, the listener queue, and buffers share one mutex. */
#include "nxgo_internal.h"
#include "nx_loop.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

enum { NET_BASE = 1024, NET_MAX = 128, EPOLL_FD = NET_BASE + NET_MAX };
enum { IN = 1, OUT = 4, ERR = 8, HUP = 16 };
enum { FREE, EVENT, SOCKET, LISTENER, STREAM };
enum { CAPACITY = 64 * 1024, QUEUE = 32 };
typedef struct { uint32_t events, pad; uint64_t data; } EpEvent;
typedef struct { uint16_t family, port; uint32_t address; unsigned char zero[8]; } LinuxAddress;
typedef struct {
  unsigned kind;
  EpEvent interest;
  uint32_t delivered;
  uint64_t wake;
  uint16_t port, remote;
  int peer, eof, closed;
  unsigned char *buffer;
  unsigned head, count;
  int pending[QUEUE];
} Channel;
static Channel channels[NET_MAX];
static Mutex net_lock;
static CondVar changed;

int nxgo_virtual_fd(int fd) { return fd >= NET_BASE && fd <= EPOLL_FD; }

static Channel *channel(int fd) {
  if (fd < NET_BASE || fd >= EPOLL_FD) return NULL;
  Channel *ch = &channels[fd - NET_BASE];
  return ch->kind == FREE ? NULL : ch;
}

static int install(unsigned kind) {
  for (int i = 0; i < NET_MAX; i++) {
    if (channels[i].kind != FREE) continue;
    channels[i] = (Channel){ .kind = kind };
    return NET_BASE + i;
  }
  return -24;
}

static void close_channel(Channel *ch) {
  if (ch->kind == LISTENER) {
    while (ch->count) {
      Channel *pending = channel(ch->pending[(ch->head + --ch->count) % QUEUE]);
      if (pending) close_channel(pending);
    }
  } else if (ch->kind == STREAM) {
    Channel *peer = channel(ch->peer);
    if (peer) {
      peer->peer = 0;
      peer->eof = 1;
      peer->closed = 1;
      peer->delivered = 0;
    }
    free(ch->buffer);
  }
  *ch = (Channel){0};
  condvarWakeAll(&changed);
}

static int connect_to(int fd, Channel *client, unsigned port) {
  if (client->kind != SOCKET) return -106;
  Channel *listener = NULL;
  for (int i = 0; i < NET_MAX; ++i)
    if (channels[i].kind == LISTENER && channels[i].port == port) {
      listener = &channels[i];
      break;
    }
  if (!listener) return -111;
  if (listener->count == QUEUE) return -11;
  int child = install(STREAM);
  if (child < 0) return child;
  Channel *server = channel(child);
  server->buffer = malloc(CAPACITY);
  client->buffer = malloc(CAPACITY);
  if (!server->buffer || !client->buffer) {
    free(client->buffer);
    client->buffer = NULL;
    close_channel(server);
    return -12;
  }
  server->port = (uint16_t)port;
  server->peer = fd;
  client->kind = STREAM;
  client->peer = child;
  client->port = (uint16_t)(49152 + fd - NET_BASE);
  client->remote = server->port;
  server->remote = client->port;
  listener->pending[(listener->head + listener->count) % QUEUE] = child;
  if (!listener->count++) listener->delivered &= ~IN;
  condvarWakeAll(&changed);
  return 0;
}

static int shutdown_stream(Channel *ch, int how) {
  if (ch->kind != STREAM) return -107;
  if (how < 0 || how > 2) return -22;
  Channel *peer = channel(ch->peer);
  if (how != 1) {
    ch->eof = 1;
    ch->count = 0;
    if (peer) peer->closed = 1;
  }
  if (how != 0) {
    ch->closed = 1;
    if (peer) peer->eof = 1;
  }
  ch->delivered = 0;
  if (peer) peer->delivered = 0;
  condvarWakeAll(&changed);
  return 0;
}

static uint32_t ready(const Channel *ch) {
  if (ch->kind == EVENT) return ch->wake ? IN : 0;
  if (ch->kind == LISTENER) return ch->count ? IN : 0;
  if (ch->kind != STREAM) return 0;
  const Channel *peer = channel(ch->peer);
  uint32_t mask = ch->count || ch->eof ? IN : 0;
  if (!peer) return mask | HUP | OUT;
  return mask | ((ch->closed || peer->count < CAPACITY) ? OUT : 0);
}

static int wait_ready(EpEvent *events, int max, int timeout_ms) {
  if (!events || max < 1) return -22;
  uint64_t start = armGetSystemTick();
  int count = 0;
  mutexLock(&net_lock);
  for (;;) {
    for (int i = 0; i < NET_MAX && count < max; ++i) {
      Channel *ch = &channels[i];
      if (!ch->interest.events) continue;
      unsigned mask = ready(ch) & (ch->interest.events | ERR | HUP) & ~ch->delivered;
      if (mask) {
        events[count++] = (EpEvent){ mask, 0, ch->interest.data };
        if (ch->kind != EVENT) ch->delivered |= mask;
      }
    }
    if (count || !timeout_ms) break;
    uint64_t ns = UINT64_MAX;
    if (timeout_ms > 0) {
      uint64_t elapsed = armTicksToNs(armGetSystemTick() - start);
      uint64_t duration = (uint64_t)timeout_ms * 1000000;
      if (elapsed >= duration) break;
      ns = duration - elapsed;
    }
    condvarWaitTimeout(&changed, &net_lock, ns);
  }
  mutexUnlock(&net_lock);
  return count;
}

static long stream_io(Channel *ch, void *buffer, size_t size, int writing, int peek) {
  if (ch->kind == EVENT) {
    if (size < 8) return -22;
    if (writing) {
      ch->wake += *(uint64_t *)buffer;
      condvarWakeAll(&changed);
    } else {
      if (!ch->wake) return -11;
      *(uint64_t *)buffer = ch->wake;
      ch->wake = 0;
    }
    return 8;
  }
  if (ch->kind != STREAM) return -107;
  if (!size) return 0;
  Channel *peer = channel(ch->peer);
  if (writing && (!peer || ch->closed)) return -32;
  Channel *ring = writing ? peer : ch;
  size_t available = writing ? CAPACITY - ring->count : ring->count;
  if (!available) {
    ch->delivered &= ~(writing ? OUT : IN);
    return !writing && ch->eof ? 0 : -11;
  }
  if (size > available) size = available;
  unsigned at = writing ? (ring->head + ring->count) % CAPACITY : ring->head;
  size_t first = size < CAPACITY - at ? size : CAPACITY - at;
  unsigned char *bytes = buffer;
  if (writing) {
    memcpy(ring->buffer + at, bytes, first);
    memcpy(ring->buffer, bytes + first, size - first);
    if (!ring->count) {
      ring->delivered &= ~IN;
      condvarWakeAll(&changed);
    }
    ring->count += size;
  } else {
    memcpy(bytes, ring->buffer + at, first);
    memcpy(bytes + first, ring->buffer, size - first);
    if (!peek) {
      if (peer && ring->count == CAPACITY) {
        peer->delivered &= ~OUT;
        condvarWakeAll(&changed);
      }
      ring->head = (at + size) % CAPACITY;
      ring->count -= size;
    }
  }
  return (long)size;
}

long nxgo_fd_io(int number, int fd, long arg, long size) {
  if (fd == EPOLL_FD && number == 57) return 0;
  long ret = -9;
  mutexLock(&net_lock);
  Channel *ch = channel(fd);
  if (ch) {
    switch (number) {
      case 57:
        close_channel(ch);
        ret = 0;
        break;
      case 63: case 64:
        ret = stream_io(ch, (void *)arg, (size_t)size, number == 64, 0);
        break;
      case 66: {
        const uintptr_t *vec = (const uintptr_t *)arg;
        ret = 0;
        for (long i = 0; i < size; ++i) {
          long part = stream_io(ch, (void *)vec[2*i], vec[2*i+1], 1, 0);
          if (part < 0) { if (!ret) ret = part; break; }
          ret += part;
          if ((size_t)part < vec[2*i+1]) break;
        }
        break;
      }
      case 25: ret = arg == 3 ? 0x800 : 0; break;
      default: ret = -25; break;
    }
  }
  mutexUnlock(&net_lock);
  return ret;
}

static void put_addr(LinuxAddress *out, unsigned *length, uint16_t port) {
  if (!out || !length) return;
  LinuxAddress translated = { 2, htons(port), htonl(INADDR_LOOPBACK), {0} };
  memcpy(out, &translated, *length < sizeof translated ? *length : sizeof translated);
  *length = sizeof translated;
}

static long control(int number, long a, long b, long c, long d, long e) {
  if (number == 19) {
    int fd = install(EVENT);
    if (fd >= 0) channel(fd)->wake = (unsigned)a;
    return fd;
  }
  if (number == 21) { /* epoll_ctl */
    Channel *target = channel(c);
    if (a != EPOLL_FD || !target) return -1;
    if (b != 2 && !d) return -22;
    target->interest = b == 2 ? (EpEvent){0} : *(const EpEvent *)d;
    target->delivered = 0;
    condvarWakeAll(&changed);
    return 0;
  }
  if (number == 198)
    return a == 2 && (b & 15) == 1 && (!c || c == IPPROTO_TCP) ? install(SOCKET) : -97;
  Channel *ch = channel(a);
  if (!ch || ch->kind == EVENT) return -9;
  switch (number) {
    case 200: case 203: { /* bind, connect */
      const LinuxAddress *input = (const LinuxAddress *)b;
      if (!input || c < 8 || input->family != 2 || input->address != htonl(INADDR_LOOPBACK)) return -13;
      unsigned port = ntohs(input->port);
      if (number == 203) return connect_to(a, ch, port);
      if (ch->kind != SOCKET || !port) return -22;
      for (int i = 0; i < NET_MAX; ++i)
        if (channels[i].kind != FREE && channels[i].port == port) return -98;
      ch->port = (uint16_t)port;
      return 0;
    }
    case 201: /* listen */
      if (ch->kind != SOCKET || !ch->port) return -22;
      ch->kind = LISTENER;
      return 0;
    case 202: case 242: { /* accept, accept4 */
      if (ch->kind != LISTENER) return -22;
      if (!ch->count) { ch->delivered &= ~IN; return -11; }
      int child = ch->pending[ch->head];
      ch->head = (ch->head + 1) % QUEUE;
      ch->count--;
      put_addr((LinuxAddress *)b, (unsigned *)c, channel(child)->remote);
      return child;
    }
    case 204: case 205:
      put_addr((LinuxAddress *)b, (unsigned *)c, number == 204 ? ch->port : ch->remote);
      return 0;
    case 206: case 207: return stream_io(ch, (void *)b, c, number == 206, 0);
    case 208: return 0; /* TCP options don't affect an in-process stream. */
    case 209:
      if (!d || !e || *(unsigned *)e < sizeof(int)) return -22;
      *(int *)d = (b == 1 && (c == 7 || c == 8)) ? CAPACITY : 0;
      *(unsigned *)e = sizeof(int);
      return 0;
    case 210: return shutdown_stream(ch, b);
    default: return -38;
  }
}

long nxgo_network(int number, long a, long b, long c, long d, long e, long f) {
  (void)f;
  if (number == 20) return EPOLL_FD;
  if (number == 22) return a == EPOLL_FD ? wait_ready((EpEvent *)b, (int)c, (int)d) : -9;
  mutexLock(&net_lock);
  long ret = control(number, a, b, c, d, e);
  mutexUnlock(&net_lock);
  return ret;
}

int nx_loop_open(unsigned port) {
  mutexLock(&net_lock);
  int fd = install(SOCKET);
  int rc = fd < 0 ? fd : connect_to(fd, channel(fd), port);
  if (fd >= 0 && rc < 0) close_channel(channel(fd));
  mutexUnlock(&net_lock);
  if (rc >= 0) return fd;
  errno = rc == -11 ? EAGAIN : rc == -24 ? EMFILE : rc == -12 ? ENOMEM : ECONNREFUSED;
  return -1;
}

void nx_loop_close(int fd) { nxgo_fd_io(57, fd, 0, 0); }

int nx_loop_shutdown(int fd, int how) {
  long rc = nxgo_network(210, fd, how, 0, 0, 0, 0);
  if (!rc) return 0;
  errno = ENOTCONN;
  return -1;
}

int nx_loop_port(int fd, int peer) {
  mutexLock(&net_lock);
  Channel *ch = channel(fd);
  int port = ch ? (peer ? ch->remote : ch->port) : 0;
  mutexUnlock(&net_lock);
  return port;
}

int nx_loop_available(int fd) {
  mutexLock(&net_lock);
  Channel *ch = channel(fd);
  int count = ch ? (int)ch->count : 0;
  mutexUnlock(&net_lock);
  return count;
}

short nx_loop_poll(int fd, short events) {
  mutexLock(&net_lock);
  Channel *ch = channel(fd);
  uint32_t mask = ch ? ready(ch) : 0;
  short got = ch ? 0 : POLLNVAL;
  if (mask & IN) got |= events & POLLIN;
  if (mask & OUT) got |= events & POLLOUT;
  if (mask & HUP) got |= POLLHUP;
  mutexUnlock(&net_lock);
  return got;
}

/* A short operation is normal for a stream. Blocking callers may yield
 * until the first available byte. Never retain a mutex across that wait. */
static long client_io(int fd, void *data, size_t count, int flags, int writing) {
  mutexLock(&net_lock);
  long result;
  for (;;) {
    Channel *ch = channel(fd);
    result = ch ? stream_io(ch, data, count, writing, flags & MSG_PEEK) : -9;
    if (result != -11 || (flags & MSG_DONTWAIT)) break;
    condvarWait(&changed, &net_lock);
  }
  mutexUnlock(&net_lock);
  if (result >= 0) return result;
  errno = result == -11 ? EAGAIN : result == -32 ? EPIPE : EBADF;
  return -1;
}

long nx_loop_send(int fd, const void *data, size_t count, int flags) {
  return client_io(fd, (void *)data, count, flags, 1);
}

long nx_loop_recv(int fd, void *data, size_t count, int flags) {
  return client_io(fd, data, count, flags, 0);
}
