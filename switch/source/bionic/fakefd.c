/* fakefd.c -- fake file-descriptor pipes for the Switch port.
 *
 * libc_shim.c routes pipe()/read()/write()/close() on high-numbered fds through
 * these so the engine's pipe()/eventfd-style thread signalling works without a
 * real OS fd table. Inherited from the so-loader lineage, standalone: Unity
 * uses ALooper only as a wait/wake primitive (no addFd), so this needs no looper
 * coupling. Thread-safe; lazily initialised.
 * Forked from badpiggies_nx by ChanseyIsTheBest (https://github.com/ChanseyIsTheBest/badpiggies_nx,
 * commit 7726be3), from the so-loader lineage; changed for realdrift_nx. MIT (see LICENSE).
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <switch.h>
#include "fakefd.h"

#define FAKE_FD_BASE 0x40000000
#define MAX_FAKE_FDS 256
#define PIPE_CAP     4096

enum { FD_NONE = 0, FD_PIPE_R, FD_PIPE_W, FD_EVENT };

typedef struct { uint8_t buf[PIPE_CAP]; size_t head, len; int refs; } Pipe;
typedef struct { int kind; Pipe *pipe; uint64_t count; } FakeFd;   /* count: eventfd counter */

static FakeFd  g_fds[MAX_FAKE_FDS];
static Mutex   g_lock;
static CondVar g_cond;
static int     g_inited = 0;

/* Initialises the lock and condition variable on first use (the first pipe() may come from any
 * thread). */
static void fakefd_once(void) {
  if (!g_inited) { mutexInit(&g_lock); condvarInit(&g_cond); g_inited = 1; }
}
/* Index of a free fd slot, or -1; caller holds g_lock. */
static int alloc_slot(void) {
  for (int i = 0; i < MAX_FAKE_FDS; i++)
    if (g_fds[i].kind == FD_NONE) return i;
  return -1;
}

int fakefd_is_fake(int fd) {
  return fd >= FAKE_FD_BASE && fd < FAKE_FD_BASE + MAX_FAKE_FDS;
}

int fakefd_pipe(int fds[2]) {
  fakefd_once();
  mutexLock(&g_lock);
  int r = alloc_slot();
  if (r < 0) { mutexUnlock(&g_lock); return -1; }
  g_fds[r].kind = FD_PIPE_R;
  int w = alloc_slot();
  if (w < 0) { g_fds[r].kind = FD_NONE; mutexUnlock(&g_lock); return -1; }
  g_fds[w].kind = FD_PIPE_W;
  Pipe *p = calloc(1, sizeof(*p));
  if (!p) { g_fds[r].kind = g_fds[w].kind = FD_NONE; mutexUnlock(&g_lock); return -1; }
  p->refs = 2;
  g_fds[r].pipe = g_fds[w].pipe = p;
  mutexUnlock(&g_lock);
  fds[0] = FAKE_FD_BASE + r;
  fds[1] = FAKE_FD_BASE + w;
  return 0;
}

long fakefd_write(int fd, const void *buf, unsigned long n) {
  const int slot = fd - FAKE_FD_BASE;
  if (slot < 0 || slot >= MAX_FAKE_FDS) return -1;
  fakefd_once();
  mutexLock(&g_lock);
  if (g_fds[slot].kind == FD_EVENT) {          /* eventfd: add the 8-byte value to the counter */
    if (n < 8) { mutexUnlock(&g_lock); errno = EINVAL; return -1; }
    uint64_t v; memcpy(&v, buf, 8);
    g_fds[slot].count += v;
    condvarWakeAll(&g_cond);
    mutexUnlock(&g_lock);
    return 8;
  }
  Pipe *p = g_fds[slot].pipe;
  if (g_fds[slot].kind != FD_PIPE_W || !p) { mutexUnlock(&g_lock); return -1; }
  size_t wrote = 0;
  const uint8_t *src = buf;
  while (wrote < n && p->len < PIPE_CAP) {
    const size_t tail = (p->head + p->len) % PIPE_CAP;
    p->buf[tail] = src[wrote++];
    p->len++;
  }
  condvarWakeAll(&g_cond);
  mutexUnlock(&g_lock);
  return (long)wrote;
}

long fakefd_read(int fd, void *buf, unsigned long n) {
  const int slot = fd - FAKE_FD_BASE;
  if (slot < 0 || slot >= MAX_FAKE_FDS) return -1;
  fakefd_once();
  mutexLock(&g_lock);
  if (g_fds[slot].kind == FD_EVENT) {          /* eventfd (always non-blocking): take the counter */
    if (n < 8 || !g_fds[slot].count) {
      const int bad = n < 8;
      mutexUnlock(&g_lock); errno = bad ? EINVAL : EAGAIN; return -1;
    }
    memcpy(buf, &g_fds[slot].count, 8);
    g_fds[slot].count = 0;
    mutexUnlock(&g_lock);
    return 8;
  }
  Pipe *p = g_fds[slot].pipe;
  if (g_fds[slot].kind != FD_PIPE_R || !p) { mutexUnlock(&g_lock); return -1; }
  /* block until data arrives or all writers close (refs drops to the reader) */
  while (p->len == 0 && p->refs > 1) condvarWait(&g_cond, &g_lock);
  size_t got = 0;
  uint8_t *dst = buf;
  while (got < n && p->len > 0) {
    dst[got++] = p->buf[p->head];
    p->head = (p->head + 1) % PIPE_CAP;
    p->len--;
  }
  mutexUnlock(&g_lock);
  return (long)got;            /* 0 == EOF (writers gone, buffer drained) */
}

int fakefd_close(int fd) {
  const int slot = fd - FAKE_FD_BASE;
  if (slot < 0 || slot >= MAX_FAKE_FDS) return -1;
  fakefd_once();
  mutexLock(&g_lock);
  FakeFd *f = &g_fds[slot];
  if (f->pipe && --f->pipe->refs <= 0) free(f->pipe);
  memset(f, 0, sizeof(*f));
  condvarWakeAll(&g_cond);      /* wake any blocked reader -> treats as EOF */
  mutexUnlock(&g_lock);
  return 0;
}

/* nier_nx: eventfd() as a fake fd (gRPC's wake-up descriptor). Non-blocking whatever the flags. */
int fakefd_eventfd(unsigned initval) {
  fakefd_once();
  mutexLock(&g_lock);
  const int slot = alloc_slot();
  if (slot < 0) { mutexUnlock(&g_lock); errno = EMFILE; return -1; }
  g_fds[slot].kind = FD_EVENT; g_fds[slot].pipe = NULL; g_fds[slot].count = initval;
  mutexUnlock(&g_lock);
  return FAKE_FD_BASE + slot;
}

/* poll() readiness of a fake fd: POLLIN 0x1, POLLOUT 0x4, POLLHUP 0x10, POLLNVAL 0x20. */
int fakefd_ready(int fd) {
  const int slot = fd - FAKE_FD_BASE;
  if (slot < 0 || slot >= MAX_FAKE_FDS) return 0x20;
  fakefd_once();
  mutexLock(&g_lock);
  const FakeFd *f = &g_fds[slot];
  int r = 0;
  switch (f->kind) {
    case FD_EVENT:  r = 0x4 | (f->count ? 0x1 : 0); break;
    case FD_PIPE_R: if (f->pipe && f->pipe->len) r = 0x1; else if (!f->pipe || f->pipe->refs <= 1) r = 0x10; break;
    case FD_PIPE_W: if (f->pipe && f->pipe->len < PIPE_CAP) r = 0x4; break;
    default:        r = 0x20; break;
  }
  mutexUnlock(&g_lock);
  return r;
}
