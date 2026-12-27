/* nier_octo_http.c -- the game's asset downloader, natively. See nier_octo_http.h.
 *
 * One thread per download: a plain HTTP GET, streamed to the file with its MD5, following
 * redirects. The game polls the result object every frame (isComplete, writtenLength, ...)
 * and never uses the Java callback, so none is delivered.
 *
 * The request is HTTP/1.0 so the body is never chunked and ends when the server closes.
 * Sockets are non-blocking and the thread sleeps between attempts: a socket call that waits
 * inside the network service holds one of its few sessions, which the game's gRPC and the
 * engine's own HTTP need too. Reads are at most NX_NET_MAX_IO bytes (see nx_net.h).
 *
 * A download's record (about 200 bytes) is never freed: the game holds JNI references to the
 * task and result objects and the fake JNI does not count them.
 * MIT (see LICENSE). */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <switch.h>

#include "util.h"
#include "shim_fs.h"
#include "nx_net.h"
#ifdef NIER_STANDALONE
#include "nx_loop.h"
#include "nx_assets.h"
#endif
#include "nier_octo_http.h"

#define OH_TAG          0x4f485431u   /* 'OHT1' */
#define OH_MAX_ACTIVE   4             /* downloads on the wire at once; the rest wait */
#define OH_STACK        0x10000
#define OH_CHUNK        (64 * 1024)
#define OH_FILE_BUFFER  (256 * 1024)
#define OH_CONNECT_MS   15000
#define OH_IDLE_MS      30000         /* no byte for this long: give up */
#define OH_REDIRECTS    5

enum { OH_TASK, OH_RESULT };
typedef struct Download Download;
typedef struct { uint32_t tag; int kind; Download *d; } OctoHandle;

struct Download {
  OctoHandle task, result;
  Mutex lock;                       /* guards the fields the game polls */
  int complete, io_error, status, content_length, written;
  char md5[33];
  char *error_code, *error_message;
  volatile int abort;
  char *url, *path;                 /* worker's; freed when it ends */
  Thread thread;
  volatile int ended;               /* worker returned: the thread can be closed */
  Download *next;                   /* list of downloads whose thread is not closed yet */
};

static Mutex g_lock;                /* g_threads, g_active, g_started */
static Download *g_threads;
static int g_active;
static unsigned g_started;

/* ---- MD5 (RFC 1321) ---- */
typedef struct { uint32_t s[4]; uint8_t block[64]; size_t used; uint64_t length; } Md5;
static void md5_init(Md5 *m) {
  m->s[0] = 0x67452301; m->s[1] = 0xefcdab89; m->s[2] = 0x98badcfe; m->s[3] = 0x10325476;
  m->used = 0; m->length = 0;
}
static uint32_t rotl(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }
static void md5_block(Md5 *m, const uint8_t *p) {
  static const uint32_t k[64] = {
    0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
    0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
    0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
    0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
    0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
    0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
    0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
    0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
  static const uint8_t r[64] = {7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
                                4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
  uint32_t w[16];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)p[i*4] | (uint32_t)p[i*4+1] << 8 | (uint32_t)p[i*4+2] << 16 | (uint32_t)p[i*4+3] << 24;
  uint32_t a = m->s[0], b = m->s[1], c = m->s[2], d = m->s[3];
  for (int i = 0; i < 64; i++) {
    uint32_t f; int g;
    if (i < 16)      { f = (b & c) | (~b & d); g = i; }
    else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
    else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) % 16; }
    else             { f = c ^ (b | ~d);       g = (7 * i) % 16; }
    const uint32_t t = d; d = c; c = b; b = b + rotl(a + f + k[i] + w[g], r[i]); a = t;
  }
  m->s[0] += a; m->s[1] += b; m->s[2] += c; m->s[3] += d;
}
static void md5_update(Md5 *m, const uint8_t *data, size_t size) {
  m->length += size;
  while (size) {
    size_t take = 64 - m->used; if (take > size) take = size;
    memcpy(m->block + m->used, data, take); m->used += take; data += take; size -= take;
    if (m->used == 64) { md5_block(m, m->block); m->used = 0; }
  }
}
static void md5_hex(Md5 *m, char out[33]) {
  const uint64_t bits = m->length * 8;
  static const uint8_t pad[64] = {0x80};
  md5_update(m, pad, m->used < 56 ? 56 - m->used : 120 - m->used);
  uint8_t tail[8]; for (int i = 0; i < 8; i++) tail[i] = (uint8_t)(bits >> (8 * i));
  md5_update(m, tail, 8);
  for (int i = 0; i < 16; i++) snprintf(out + i * 2, 3, "%02x", (m->s[i / 4] >> (8 * (i % 4))) & 0xff);
}

/* ---- the worker ---- */

static uint64_t now_ms(void) { return armTicksToNs(armGetSystemTick()) / 1000000; }
static void nap(int *ms) { svcSleepThread((int64_t)*ms * 1000000); if (*ms < 8) *ms *= 2; }

/* Ends the download as failed. io: a transport or file error (isIoError), as the Java helper
 * reports them; these carry no error code. */
static void fail(Download *d, const char *message) {
  mutexLock(&d->lock);
  if (!d->complete) {
    d->io_error = 1; free(d->error_message); d->error_message = strdup(message); d->complete = 1;
  }
  mutexUnlock(&d->lock);
}

/* A connected non-blocking socket to host:port, or -1 with the download failed. */
static int open_socket(Download *d, const char *host, const char *port) {
#ifdef NIER_STANDALONE
  int s = strcmp(host, "127.0.0.1") ? -1 : nx_loop_open((unsigned)atoi(port));
  if (s < 0) fail(d, "cannot reach local Bunker");
  return s;
#else
  struct addrinfo hints = {0}, *found = NULL, literal = {0};
  struct sockaddr_in addr = {0};
  hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
  /* an address literal needs no lookup (and the resolver service may be absent) */
  if (inet_pton(AF_INET, host, &addr.sin_addr) == 1) {
    addr.sin_family = AF_INET; addr.sin_port = htons((uint16_t)atoi(port));
    literal.ai_family = AF_INET; literal.ai_socktype = SOCK_STREAM;
    literal.ai_addr = (struct sockaddr *)&addr; literal.ai_addrlen = sizeof addr;
  } else if (getaddrinfo(host, port, &hints, &found) || !found) { fail(d, "cannot resolve the host"); return -1; }
  int s = -1;
  for (struct addrinfo *ai = found ? found : &literal; ai && s < 0; ai = ai->ai_next) {
    s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s < 0) continue;
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    int ok = connect(s, ai->ai_addr, ai->ai_addrlen) == 0;
    if (!ok && errno == EINPROGRESS) {
      const uint64_t start = now_ms(); int ms = 1;
      while (!d->abort && now_ms() - start < OH_CONNECT_MS) {
        struct pollfd p = { .fd = s, .events = POLLOUT };
        if (poll(&p, 1, 0) > 0 && p.revents) {
          int err = 0; socklen_t len = sizeof err;
          ok = !(p.revents & (POLLERR | POLLHUP | POLLNVAL)) &&
               getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0;
          break;
        }
        nap(&ms);
      }
    }
    if (!ok) { close(s); s = -1; }
  }
  if (found) freeaddrinfo(found);
  if (s < 0) fail(d, d->abort ? "aborted" : "cannot connect to the server");
  return s;
#endif
}

/* Sends all of buf; 0 on failure. */
static int send_all(Download *d, int s, const char *buf, size_t len) {
  const uint64_t start = now_ms(); int ms = 1;
  while (len) {
#ifdef NIER_STANDALONE
    const ssize_t n = nx_loop_send(s, buf, len, MSG_DONTWAIT);
#else
    const ssize_t n = send(s, buf, len > NX_NET_MAX_IO ? NX_NET_MAX_IO : len, 0);
#endif
    if (n > 0) { buf += n; len -= (size_t)n; ms = 1; continue; }
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return 0;
    if (d->abort || now_ms() - start > OH_IDLE_MS) return 0;
    nap(&ms);
  }
  return 1;
}

/* Reads up to cap bytes: the count, 0 at end of stream, -1 on error, timeout or abort. */
static ssize_t receive(Download *d, int s, char *buf, size_t cap) {
  const uint64_t start = now_ms(); int ms = 1;
  for (;;) {
    if (d->abort) return -1;
#ifdef NIER_STANDALONE
    const ssize_t n = nx_loop_recv(s, buf, cap, MSG_DONTWAIT);
#else
    const ssize_t n = recv(s, buf, cap > NX_NET_MAX_IO ? NX_NET_MAX_IO : cap, 0);
#endif
    if (n >= 0) return n;
    if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
    if (now_ms() - start > OH_IDLE_MS) return -1;
    nap(&ms);
  }
}

/* One request. Returns 1 with `url` replaced to follow a redirect, else 0 (done or failed). */
static int fetch(Download *d, char **url, char *chunk) {
  static const char scheme[] = "http://";
  if (strncmp(*url, scheme, sizeof scheme - 1)) { fail(d, "unsupported URL scheme"); return 0; }
  const char *authority = *url + sizeof scheme - 1;
  const char *slash = strchr(authority, '/');
  const char *target = slash ? slash : "/";
  char host[128], port[8] = "80";
  const size_t alen = slash ? (size_t)(slash - authority) : strlen(authority);
  if (alen >= sizeof host) { fail(d, "host name too long"); return 0; }
  memcpy(host, authority, alen); host[alen] = 0;
  char hostport[128]; strcpy(hostport, host);
  { char *colon = strrchr(host, ':'); if (colon) { *colon = 0; snprintf(port, sizeof port, "%s", colon + 1); } }

  const int s = open_socket(d, host, port);
  if (s < 0) return 0;
  int follow = 0; FILE *out = NULL; char *filebuf = NULL;

  const size_t rlen = strlen(target) + strlen(hostport) + 96;
  char *request = malloc(rlen);
  snprintf(request, rlen, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: octo-http\r\nAccept-Encoding: identity\r\n\r\n", target, hostport);
  const int sent = send_all(d, s, request, strlen(request));
  free(request);
  if (!sent) { fail(d, "send failed"); goto done; }

  /* headers: read until the blank line; whatever follows in the chunk is body */
  size_t have = 0; char *body = NULL;
  while (!body) {
    if (have >= OH_CHUNK - 1) { fail(d, "response headers too long"); goto done; }
    const ssize_t n = receive(d, s, chunk + have, OH_CHUNK - 1 - have);
    if (n <= 0) { fail(d, d->abort ? "aborted" : "connection closed before headers"); goto done; }
    have += (size_t)n; chunk[have] = 0;
    body = strstr(chunk, "\r\n\r\n");
  }
  *body = 0; body += 4;
  int status = 0; long long length = -1; char *location = NULL;
  sscanf(chunk, "HTTP/%*d.%*d %d", &status);
  for (char *line = strstr(chunk, "\r\n"); line; ) {
    line += 2;
    char *end = strstr(line, "\r\n"); if (end) *end = 0;
    char *colon = strchr(line, ':');
    if (colon) {
      *colon = 0; char *value = colon + 1; while (*value == ' ') value++;
      if (!strcasecmp(line, "content-length")) length = strtoll(value, NULL, 10);
      else if (!strcasecmp(line, "location")) location = value;
    }
    line = end;
  }
  mutexLock(&d->lock); d->status = status; d->content_length = (int)length; mutexUnlock(&d->lock);

  if (status >= 300 && status < 400 && location) {
    char *next;
    if (location[0] == '/') {
      const size_t n = sizeof scheme + strlen(hostport) + strlen(location);
      next = malloc(n); snprintf(next, n, "%s%s%s", scheme, hostport, location);
    } else next = strdup(location);
    free(*url); *url = next; follow = 1; goto done;
  }
  if (status != 200) { mutexLock(&d->lock); d->complete = 1; mutexUnlock(&d->lock); goto done; }

  mkdir_parents(d->path);
  out = fopen(d->path, "wb");
  if (!out) { fail(d, "cannot open the file"); goto done; }
  filebuf = malloc(OH_FILE_BUFFER);
  if (filebuf) setvbuf(out, filebuf, _IOFBF, OH_FILE_BUFFER);

  Md5 md5; md5_init(&md5);
  long long written = 0;
  size_t pending = have - (size_t)(body - chunk);
  const char *data = body;
  for (;;) {
    if (length >= 0 && written + (long long)pending > length) pending = (size_t)(length - written);
    if (pending) {
      if (fwrite(data, 1, pending, out) != pending) { fail(d, "write failed"); goto done; }
      md5_update(&md5, (const uint8_t *)data, pending);
      written += (long long)pending;
      mutexLock(&d->lock); d->written = (int)written; mutexUnlock(&d->lock);
    }
    if (length >= 0 && written >= length) break;
    const ssize_t n = receive(d, s, chunk, OH_CHUNK);
    if (n < 0) { fail(d, d->abort ? "aborted" : "connection lost"); goto done; }
    if (n == 0) {
      if (length >= 0) { fail(d, "connection closed before the end of the file"); goto done; }
      break;
    }
    data = chunk; pending = (size_t)n;
  }
  { const int bad = fclose(out); out = NULL; if (bad) { fail(d, "close failed"); goto done; } }
  mutexLock(&d->lock);
  md5_hex(&md5, d->md5);
  d->content_length = (int)(length >= 0 ? length : written);
  d->complete = 1;
  mutexUnlock(&d->lock);

done:
  if (out) fclose(out);
  free(filebuf);
#ifdef NIER_STANDALONE
  nx_loop_close(s);
#else
  close(s);
#endif
  return follow;
}

#ifdef NIER_STANDALONE
/* Keep Octo's normal temporary file and atomic cache insertion. Bunker
 * supplies generated resources and anything outside the original catalog. */
static int copy_local(Download *d, char *chunk) {
  char source[1280], expected[33];
  int length = nx_assets_download(d->url, d->path, source, sizeof source, expected);
  if (!length) return 0;
  FILE *in = fopen(source, "rb");
  if (!in) return 0;
  mkdir_parents(d->path);
  FILE *out = fopen(d->path, "wb");
  if (!out) { fclose(in); return 0; }
  Md5 md5;
  md5_init(&md5);
  int written = 0;
  while (written < length && !d->abort) {
    size_t n = fread(chunk, 1, OH_CHUNK, in);
    if (!n || n > (size_t)(length - written) || fwrite(chunk, 1, n, out) != n) break;
    md5_update(&md5, (const uint8_t *)chunk, n);
    written += (int)n;
  }
  char actual[33];
  md5_hex(&md5, actual);
  int ok = written == length && fgetc(in) == EOF && !ferror(in) && !strcasecmp(actual, expected);
  fclose(in);
  if (fclose(out) || !ok) { remove(d->path); return 0; }
  mutexLock(&d->lock);
  memcpy(d->md5, actual, sizeof actual);
  d->content_length = d->written = written;
  d->status = 200;
  d->complete = 1;
  mutexUnlock(&d->lock);
  return 1;
}
#endif

static void worker(void *arg) {
  Download *d = arg;
  /* wait for a free slot */
  for (;;) {
    mutexLock(&g_lock);
    const int go = g_active < OH_MAX_ACTIVE;
    if (go) g_active++;
    mutexUnlock(&g_lock);
    if (go) break;
    if (d->abort) { fail(d, "aborted"); goto out; }
    svcSleepThread(2000000);
  }
  char *chunk = malloc(OH_CHUNK);
  if (!chunk) fail(d, "out of memory");
  else {
#ifdef NIER_STANDALONE
    if (copy_local(d, chunk)) {
      static unsigned copied;
      unsigned n = __atomic_add_fetch(&copied, 1, __ATOMIC_RELAXED);
      if (n == 1 || n % 500 == 0) debugPrintf("[octo] %u objects copied locally\n", n);
    } else
#endif
    for (int i = 0; i < OH_REDIRECTS && fetch(d, &d->url, chunk); i++) {}
    if (!d->complete) fail(d, "too many redirects");
    free(chunk);
  }
  mutexLock(&g_lock); g_active--; mutexUnlock(&g_lock);
out:
  if (d->io_error || d->error_code || d->status != 200)
    debugPrintf("[octo] %s failed: status %d, %s\n", d->url, d->status, d->error_message ? d->error_message : "-");
  free(d->url); d->url = NULL; free(d->path); d->path = NULL;
  d->ended = 1;
}

/* Closes the threads of downloads that have ended. */
static void reap(void) {
  mutexLock(&g_lock);
  for (Download **p = &g_threads; *p; ) {
    Download *d = *p;
    if (!d->ended) { p = &d->next; continue; }
    *p = d->next;
    threadWaitForExit(&d->thread); threadClose(&d->thread);
  }
  mutexUnlock(&g_lock);
}

/* ---- the Java objects ---- */

int nier_octo_is_handle(const void *obj) { return obj && ((const OctoHandle *)obj)->tag == OH_TAG; }
const char *nier_octo_class_of(const void *obj) {
  return ((const OctoHandle *)obj)->kind == OH_TASK ? "jp/qualiarts/octo/lib/HttpAsyncTask"
                                                : "jp/qualiarts/octo/lib/HttpResult";
}
int nier_octo_is_static(const char *cls, const char *name) {
  return !strcmp(cls, "jp/qualiarts/octo/lib/Http") && !strcmp(name, "downloadFile");
}

void *nier_octo_download(const char *url, const char *path) {
  reap();
  Download *d = calloc(1, sizeof *d);
  if (!d) return NULL;
  d->task = (OctoHandle){ OH_TAG, OH_TASK, d }; d->result = (OctoHandle){ OH_TAG, OH_RESULT, d };
  mutexInit(&d->lock);
  d->content_length = -1;
  d->url = strdup(url ? url : ""); d->path = strdup(path ? path : "");
  mutexLock(&g_lock);
  const unsigned n = ++g_started;
  mutexUnlock(&g_lock);
  if (n <= 8 || n % 100 == 0) debugPrintf("[octo] download #%u %s -> %s\n", n, d->url, d->path);
  if (R_FAILED(threadCreate(&d->thread, worker, d, NULL, OH_STACK, 0x2C, -2))) {
    fail(d, "cannot start a download thread");
    return &d->task;
  }
  mutexLock(&g_lock); d->next = g_threads; g_threads = d; mutexUnlock(&g_lock);
  if (R_FAILED(threadStart(&d->thread))) { fail(d, "cannot start a download thread"); d->ended = 1; }
  return &d->task;
}

void *nier_octo_call_object(void *recv, const char *name) {
  OctoHandle *h = recv;
  return h->kind == OH_TASK && !strcmp(name, "getResult") ? &h->d->result : NULL;
}
uint64_t nier_octo_call_int(void *recv, const char *name) {
  Download *d = ((OctoHandle *)recv)->d;
  if (strcmp(name, "isError")) return 0;
  mutexLock(&d->lock);
  const int e = d->io_error || d->error_code;
  mutexUnlock(&d->lock);
  return (uint64_t)e;
}
void nier_octo_call_void(void *recv, const char *name) {
  if (!strcmp(name, "abort")) ((OctoHandle *)recv)->d->abort = 1;
}
uint64_t nier_octo_field_int(void *recv, const char *name) {
  Download *d = ((OctoHandle *)recv)->d;
  mutexLock(&d->lock);
  int v = 0;
  if (!strcmp(name, "isComplete")) v = d->complete;
  else if (!strcmp(name, "isIoError")) v = d->io_error;
  else if (!strcmp(name, "statusCode")) v = d->status;
  else if (!strcmp(name, "contentLength")) v = d->content_length;
  else if (!strcmp(name, "writtenLength")) v = d->written;
  mutexUnlock(&d->lock);
  return (uint64_t)(uint32_t)v;
}
const char *nier_octo_field_text(void *recv, const char *name) {
  Download *d = ((OctoHandle *)recv)->d;
  mutexLock(&d->lock);
  const char *v = NULL;
  if (d->complete) {          /* set once, before complete; stable afterwards */
    if (!strcmp(name, "md5")) v = d->md5[0] ? d->md5 : NULL;
    else if (!strcmp(name, "errorCode")) v = d->error_code;
    else if (!strcmp(name, "errorMessage")) v = d->error_message;
  }
  mutexUnlock(&d->lock);
  return v;
}
