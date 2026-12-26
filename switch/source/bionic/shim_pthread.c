/* shim_pthread.c -- pthread extras the engine imports: rwlocks, semaphores, timed waits.
 *
 * Split out of libc_shim.c, forked from badpiggies_nx by ChanseyIsTheBest
 * (https://github.com/ChanseyIsTheBest/badpiggies_nx, commit 7726be3); changed for realdrift_nx.
 * MIT (see LICENSE). */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <switch.h>
#include <time.h>

#include <errno.h>
#include "diag.h"
#include "rd_perfstat.h"

#include "util.h"
#include "libc_shim.h"

#define LINUX_ETIMEDOUT 110   /* what the Android libraries expect for a timeout */


// ---------------------------------------------------------------------------
// pthread extras: rwlocks, semaphores, timed locks
// ---------------------------------------------------------------------------

typedef struct { RwLock lock; } FakeRwLock;

/* The libnx RwLock behind a bionic rwlock slot, created on first use. */
static FakeRwLock *get_rwlock(void **storage) {
  if (!*storage) { FakeRwLock *l = calloc(1, sizeof(*l)); rwlockInit(&l->lock); *storage = l; }
  return *storage;
}
/* init clears the slot (the libnx lock is made on first use): the engine's rwlock can sit in
 * memory that was used before, and a slot left as it was got locked as if it were a pointer. */
int pthread_rwlock_init_fake(void **rw, const void *attr) { (void)attr; if (rw) *rw = NULL; return 0; }
int pthread_rwlock_destroy_fake(void **rw) { if (rw && *rw) { free(*rw); *rw = NULL; } return 0; }
int pthread_rwlock_rdlock_fake(void **rw) { RwLock *l=&get_rwlock(rw)->lock; diag_wait_enter(DIAG_W_RWLOCK,l); rwlockReadLock(l); diag_wait_exit(); return 0; }
int pthread_rwlock_wrlock_fake(void **rw) { RwLock *l=&get_rwlock(rw)->lock; diag_wait_enter(DIAG_W_RWLOCK,l); rwlockWriteLock(l); diag_wait_exit(); return 0; }
int pthread_rwlock_unlock_fake(void **rw) {
  FakeRwLock *l = get_rwlock(rw);
  if (rwlockIsWriteLockHeldByCurrentThread(&l->lock)) rwlockWriteUnlock(&l->lock);
  else rwlockReadUnlock(&l->lock);
  return 0;
}

typedef struct { Semaphore sem; } FakeSem;
int sem_init_fake(void **s, int pshared, unsigned int value) { (void)pshared; FakeSem *fs = calloc(1, sizeof(*fs)); semaphoreInit(&fs->sem, value); *s = fs; return 0; }
int sem_destroy_fake(void **s) { if (s && *s) { free(*s); *s = NULL; } return 0; }
int sem_post_fake(void **s) { RD_SYNC_COUNT(sem_posts, 1); if (s && *s) semaphoreSignal(&((FakeSem *)*s)->sem); return 0; }
int sem_wait_fake(void **s) { RD_SYNC_COUNT(sem_waits, 1); if (s && *s) { Semaphore *sm=&((FakeSem *)*s)->sem; diag_wait_enter(DIAG_W_SEM,sm); semaphoreWait(sm); diag_wait_exit(); } return 0; }
int sem_trywait_fake(void **s) { if (s && *s && semaphoreTryWait(&((FakeSem *)*s)->sem)) return 0; errno = EAGAIN; return -1; }
int sem_getvalue_fake(void **s, int *val) { if (s && *s) *val = (int)((FakeSem *)*s)->sem.count; else *val = 0; return 0; }
// no native timed wait on libnx Semaphore; poll with a short backoff to the
// deadline. The engine uses it as a yield-with-timeout in its task scheduler.
int sem_timedwait_fake(void **s, const struct timespec *abs) {
  (void)abs;
  RD_SYNC_COUNT(sem_timedwaits, 1);
  for (int i = 0; i < 1000; i++) {
    if (sem_trywait_fake(s) == 0) return 0;
    RD_SYNC_COUNT(sem_polls, 1);
    svcSleepThread(1000000ull); // 1 ms
  }
  RD_SYNC_COUNT(sem_timeouts, 1);
  errno = LINUX_ETIMEDOUT;
  return -1;
}

// ---------------------------------------------------------------------------
// pthread: bionic allocates the opaque types inline and zero-inits them, so we
// lazily back them with heap-allocated newlib objects stashed through the
// caller's pointer slot.
// ---------------------------------------------------------------------------

int pthread_mutex_init_fake(pthread_mutex_t **uid, const int *attr) {
  pthread_mutex_t *m = calloc(1, sizeof(pthread_mutex_t));
  if (!m) return -1;
  const int recursive = (attr && *attr == 1); // bionic PTHREAD_MUTEX_RECURSIVE == 1
  int ret;
  if (recursive) {
    pthread_mutexattr_t a; pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    ret = pthread_mutex_init(m, &a); pthread_mutexattr_destroy(&a);
  } else {
    ret = pthread_mutex_init(m, NULL);
  }
  if (ret != 0) { free(m); return -1; }
  *uid = m; return 0;
}
int pthread_mutex_destroy_fake(pthread_mutex_t **uid) {
  if (uid && *uid && (uintptr_t)*uid > 0x8000) { pthread_mutex_destroy(*uid); free(*uid); *uid = NULL; }
  return 0;
}
/* Backs a bionic mutex slot that still holds a static initializer (any value below 0x10000)
 * with a real newlib mutex, recursive for 0x4000. Returns 0 or the init error. */
static int ensure_mutex(pthread_mutex_t **uid) {
  // A real (already-initialized) handle is a heap pointer; anything small is a
  // bionic static initializer left in place: 0 = normal, 0x4000 = recursive,
  // 0x8000 = errorcheck, etc. Back ALL of those with a real newlib mutex.
  // (Was only handling 0 and 0x4000 -> a 0x8000 errorcheck static was treated
  // as a valid pointer and locked at address 0x8000: wild deref / hang.)
  if ((uintptr_t)*uid < 0x10000) {
    int recursive = ((uintptr_t)*uid == 0x4000);
    int a = 1;
    return pthread_mutex_init_fake(uid, recursive ? &a : NULL);
  }
  return 0;
}
int pthread_mutex_lock_fake(pthread_mutex_t **uid) {
  if (ensure_mutex(uid) < 0) return -1;
  if (pthread_mutex_trylock(*uid) == 0) return 0;        // uncontended: no beacon
  diag_wait_enter(DIAG_W_MUTEX, *uid);
  int r = pthread_mutex_lock(*uid);
  diag_wait_exit();
  return r;
}
int pthread_mutex_trylock_fake(pthread_mutex_t **uid) { if (ensure_mutex(uid) < 0) return -1; return pthread_mutex_trylock(*uid); }
int pthread_mutex_unlock_fake(pthread_mutex_t **uid) { if (ensure_mutex(uid) < 0) return -1; return pthread_mutex_unlock(*uid); }
int pthread_mutex_timedlock_fake(pthread_mutex_t **uid, const struct timespec *abs) {
  (void)abs;
  if (ensure_mutex(uid) < 0) return -1;
  for (int i = 0; i < 1000; i++) {
    if (pthread_mutex_trylock(*uid) == 0) return 0;
    RD_SYNC_COUNT(mutex_polls, 1);
    svcSleepThread(1000000ull);
  }
  return LINUX_ETIMEDOUT;
}

int pthread_cond_init_fake(pthread_cond_t **cnd, const int *attr) {
  (void)attr;
  pthread_cond_t *c = calloc(1, sizeof(pthread_cond_t));
  if (!c) return -1;
  if (pthread_cond_init(c, NULL) < 0) { free(c); return -1; }
  *cnd = c; return 0;
}
/* Backs a bionic condition-variable slot that still holds a static initializer with a real
 * newlib condition variable. */
static int ensure_cond(pthread_cond_t **cnd) {
  // like ensure_mutex: any small value is a bionic static cond initializer that
  // needs a real newlib object (was only treating 0 as needing init, so a
  // non-zero sentinel was waited/signalled on as a garbage pointer).
  if ((uintptr_t)*cnd < 0x10000) return pthread_cond_init_fake(cnd, NULL);
  return 0;
}
int pthread_cond_broadcast_fake(pthread_cond_t **cnd) { if (ensure_cond(cnd) < 0) return -1; return pthread_cond_broadcast(*cnd); }
int pthread_cond_signal_fake(pthread_cond_t **cnd) { if (ensure_cond(cnd) < 0) return -1; return pthread_cond_signal(*cnd); }
int pthread_cond_destroy_fake(pthread_cond_t **cnd) { if (cnd && (uintptr_t)*cnd >= 0x10000) { pthread_cond_destroy(*cnd); free(*cnd); *cnd = NULL; } return 0; }
#define COND_WAIT_CAP_MS 16
int pthread_cond_wait_fake(pthread_cond_t **cnd, pthread_mutex_t **mtx) {
  if (ensure_cond(cnd) < 0 || ensure_mutex(mtx) < 0) return -1;
  diag_wait_enter(DIAG_W_COND, *cnd);
  // Cap the UNTIMED wait too (not just the timed one below). Unity's engine
  // (job system, GfxDevice sync, PreloadManager) blocks the main thread in a
  // plain pthread_cond_wait; a raced/lost pthread_cond_signal -- or a
  // bionic-static-cond object mismatch across signal/wait -- would then hang the
  // whole engine forever (every worker idle, UnityMain parked in
  // svcWaitProcessWideKeyAtomic == the observed frame-2 deadlock). Waking every
  // ~16ms and returning as a spurious wakeup lets the caller re-check its
  // predicate (POSIX-legal: correct waiters always loop on the predicate), which
  // breaks a lost-wakeup stall without changing correct behaviour.
  struct timespec cap;
  clock_gettime(CLOCK_MONOTONIC, &cap);
  long add = COND_WAIT_CAP_MS * 1000000L;
  cap.tv_sec  += (cap.tv_nsec + add) / 1000000000L;
  cap.tv_nsec  = (cap.tv_nsec + add) % 1000000000L;
  RD_SYNC_COUNT(cond_waits, 1);
  int r = pthread_cond_timedwait(*cnd, *mtx, &cap);
  diag_wait_exit();
  if (r == ETIMEDOUT) RD_SYNC_COUNT(cond_capped, 1);
  return (r == ETIMEDOUT) ? 0 : r;   // timeout -> report as spurious wakeup
}
// Bound every timed cond-wait to at most COND_WAIT_CAP_MS. The .so libs (libc++
// std::condition_variable, and Swappy's frame pacer) compute an ABSOLUTE deadline
// against CLOCK_MONOTONIC, but newlib/libnx's pthread_cond_timedwait may measure
// "now" against a different clock -- a mismatch turns a ~16 ms vsync wait into an
// effectively infinite one (the Swappy hang: engine wedged in condvarWaitTimeout,
// frame counter frozen, black screen). Re-deriving the deadline as
// now(MONOTONIC)+min(requested, CAP) guarantees the wait can't exceed the cap
// regardless of which clock newlib uses, so the pacer hits its timeout fallback
// and keeps pacing. Spurious/early wakeups are POSIX-legal (every correct waiter
// re-checks its predicate), so this is safe in general.
int pthread_cond_timedwait_fake(pthread_cond_t **cnd, pthread_mutex_t **mtx, const struct timespec *t) {
  if (ensure_cond(cnd) < 0 || ensure_mutex(mtx) < 0) return -1;
  struct timespec now, cap;
  clock_gettime(CLOCK_MONOTONIC, &now);
  long add = COND_WAIT_CAP_MS * 1000000L;
  cap.tv_sec  = now.tv_sec + (now.tv_nsec + add) / 1000000000L;
  cap.tv_nsec = (now.tv_nsec + add) % 1000000000L;
  // honor the caller's deadline if it's sooner than our cap; else clamp to cap
  const struct timespec *use = &cap;
  if (t && (t->tv_sec < cap.tv_sec ||
            (t->tv_sec == cap.tv_sec && t->tv_nsec <= cap.tv_nsec)))
    use = t;
  diag_wait_enter(DIAG_W_COND, *cnd);
  RD_SYNC_COUNT(cond_waits, 1);
  int r = pthread_cond_timedwait(*cnd, *mtx, use);
  diag_wait_exit();
  /* nier_nx: the libraries compare the result with Linux's ETIMEDOUT (110), not newlib's
   * (116); gRPC aborts on any other non-zero value. */
  return r == ETIMEDOUT ? LINUX_ETIMEDOUT : r;
}

int pthread_once_fake(volatile int *once, void (*init)(void)) {
  if (!once || !init) return -1;
  if (__sync_lock_test_and_set(once, 1) == 0) (*init)();
  return 0;
}

int pthread_mutexattr_init_fake(int *a) { if (a) *a = 0; return 0; }
int pthread_mutexattr_settype_fake(int *a, int t) { if (a) *a = t; return 0; }

// bionic pthread_attr_t is opaque storage we own; stash size/detach there
#define ATTR_MAGIC 0x41545452 /* 'ATTR' */
typedef struct { uint32_t magic; uint32_t detach; size_t stacksize; } OurAttr;

int pthread_attr_init_fake(void *a) { if (a) { OurAttr *o = a; o->magic = ATTR_MAGIC; o->detach = 0; o->stacksize = 0; } return 0; }
int pthread_attr_destroy_fake(void *a) { (void)a; return 0; }
int pthread_attr_setdetachstate_fake(void *a, int s) { if (a) { OurAttr *o = a; if (o->magic == ATTR_MAGIC) o->detach = (uint32_t)s; } return 0; }
int pthread_attr_setstacksize_fake(void *a, size_t s) { if (a) { OurAttr *o = a; if (o->magic == ATTR_MAGIC) o->stacksize = s; } return 0; }

/* An engine thread, from its creation until it is joined or, when detached, reaped.
 *
 * libnx frees a thread (its stack, 2 MB and up) only in pthread_join; it has no detach. The
 * engine detaches most of its short-lived threads (about 90 per scene load), so each one kept
 * its stack for good and an hour of play ran the heap out. Here a detached thread is joined by
 * the loader once it has finished: the list below is walked at the next create, join or detach. */
typedef struct ThreadStart {
  void *(*entry)(void *); void *arg; int is_main;
  pthread_t handle;
  volatile int detached, finished;
  uint64_t finished_tick;
  struct ThreadStart *next;
  uint8_t tls[BIONIC_TLS_SIZE];
} ThreadStart;
static volatile int g_first_engine_thread_taken = 0;
static pthread_mutex_t g_threads_lock = PTHREAD_MUTEX_INITIALIZER;
static ThreadStart *g_threads;              /* every thread not yet joined */
static unsigned g_threads_live, g_threads_made, g_threads_reaped;
static __thread ThreadStart *t_self;

#define BIONIC_CREATE_DETACHED 1
#define REAP_AFTER_NS 200000000ull          /* a finished thread has left its entry code by then */

/* Joins the detached threads that finished a while ago. A join right after the thread's last
 * line would wait for its exit; these have exited, so it returns at once. */
static void reap_threads(void) {
  ThreadStart *dead = NULL;
  const uint64_t now = armGetSystemTick();
  pthread_mutex_lock(&g_threads_lock);
  for (ThreadStart **pp = &g_threads; *pp;) {
    ThreadStart *t = *pp;
    if (t->detached && t->finished && armTicksToNs(now - t->finished_tick) >= REAP_AFTER_NS) {
      *pp = t->next; t->next = dead; dead = t;
      g_threads_live--; g_threads_reaped++;
    } else pp = &t->next;
  }
  pthread_mutex_unlock(&g_threads_lock);
  while (dead) {
    ThreadStart *t = dead; dead = t->next;
    pthread_join(t->handle, NULL);
    free(t);
  }
}

static void thread_finished(void) {
  ThreadStart *ts = t_self;
  if (!ts) return;
  ts->finished_tick = armGetSystemTick();
  ts->finished = 1;
}

/* First code of every engine thread: installs the thread's own bionic TLS block and registers
 * it with the stall watchdog around the engine's entry function. */
static void *thread_trampoline(void *p) {
  ThreadStart *ts = (ThreadStart *)p;   /* lives until the join: tpidr points into ts->tls */
  t_self = ts;
  install_bionic_tls(ts->tls);          // this thread's OWN stack-guard block (tpidr_el0+0x28)
  diag_thread_register(ts->entry, ts->is_main);
  void *r = ts->entry(ts->arg);
  diag_thread_unregister();
  thread_finished();
  return r;
}
int pthread_create_fake(pthread_t *thread, const void *bionic_attr, void *entry, void *arg) {
  reap_threads();
  ThreadStart *ts = calloc(1, sizeof(*ts));
  if (!ts) return -1;
  ts->entry = (void *(*)(void *))entry;
  ts->arg = arg;
  ts->is_main = (__sync_lock_test_and_set(&g_first_engine_thread_taken, 1) == 0);
  size_t stack = 0;
  if (bionic_attr) {
    const OurAttr *o = bionic_attr;
    if (o->magic == ATTR_MAGIC) { stack = o->stacksize; ts->detached = o->detach == BIONIC_CREATE_DETACHED; }
  }
  if (stack < (2u << 20)) stack = 2u << 20; // 2 MB floor for the heavy engine threads
  pthread_attr_t attr; pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, stack);
  /* Listed before it runs, the lock held across the create: a thread that ends at once is
   * neither reaped nor looked up before its handle is stored. */
  pthread_mutex_lock(&g_threads_lock);
  pthread_t made;
  const int r = pthread_create(&made, &attr, thread_trampoline, ts);
  if (r == 0) {
    ts->handle = made;
    ts->next = g_threads; g_threads = ts;
    g_threads_live++;
    if ((++g_threads_made & 63) == 0)
      debugPrintf("[thr] %u engine threads made, %u alive, %u detached ones freed\n",
                  g_threads_made, g_threads_live, g_threads_reaped);
  }
  pthread_mutex_unlock(&g_threads_lock);
  pthread_attr_destroy(&attr);
  if (r != 0) { free(ts); return r; }
  if (thread) *thread = made;
  return 0;
}
/* The thread's record leaves the list here; NULL when the engine joins a thread twice or one
 * that is not its own. */
static ThreadStart *unlist_thread(pthread_t thread) {
  ThreadStart *found = NULL;
  pthread_mutex_lock(&g_threads_lock);
  for (ThreadStart **pp = &g_threads; *pp; pp = &(*pp)->next)
    if ((*pp)->handle == thread) { found = *pp; *pp = found->next; g_threads_live--; break; }
  pthread_mutex_unlock(&g_threads_lock);
  return found;
}
int pthread_join_fake(pthread_t thread, void **retval) {
  ThreadStart *ts = unlist_thread(thread);
  diag_wait_enter(DIAG_W_JOIN, (const void *)(uintptr_t)thread);
  int r = pthread_join(thread, retval);
  diag_wait_exit();
  free(ts);
  reap_threads();
  return r;
}
int pthread_detach_fake(pthread_t thread) {
  pthread_mutex_lock(&g_threads_lock);
  for (ThreadStart *t = g_threads; t; t = t->next)
    if (t->handle == thread) { t->detached = 1; break; }
  pthread_mutex_unlock(&g_threads_lock);
  reap_threads();
  return 0;
}
void pthread_exit_fake(void *retval) {
  diag_thread_unregister();
  thread_finished();
  pthread_exit(retval);
}
int pthread_setschedparam_fake(pthread_t t, int policy, const void *p) { (void)t; (void)policy; (void)p; return 0; }
int pthread_sigmask_fake(int how, const void *set, void *old) { (void)how; (void)set; (void)old; return 0; }

// ---------------------------------------------------------------------------
// pthread TLS keys, multiplexed over a single real newlib key.
// devkitA64 backs pthread keys with a tiny pool (~16 libnx TLS slots), but
// Unity's runtime creates dozens during init (46 call sites). The ~17th
// pthread_key_create returns EAGAIN, and libunity treats that as fatal
// (asserts the key was created, else BRK). bionic allows 128 keys; emulate
// that: one real key holds a per-thread value array for up to 128 fake keys.
// ---------------------------------------------------------------------------
#define FAKE_KEYS_MAX 128
static pthread_mutex_t g_key_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct { int used; void (*dtor)(void *); } g_key_table[FAKE_KEYS_MAX];
static pthread_key_t g_master_key;
static int g_master_key_ready;
typedef struct { void *values[FAKE_KEYS_MAX]; } KeyValues;

/* Thread-exit destructor of the per-thread value array: runs the destructors of the bionic
 * keys, repeating (up to 4 rounds, as POSIX allows) while destructors set new values. */
static void master_key_dtor(void *p) {
  KeyValues *kv = p;
  for (int iter = 0; iter < 4; iter++) {     // POSIX: rerun while dtors set new values
    int again = 0;
    for (int i = 0; i < FAKE_KEYS_MAX; i++) {
      void *v = kv->values[i];
      if (g_key_table[i].used && g_key_table[i].dtor && v) {
        kv->values[i] = NULL;
        g_key_table[i].dtor(v);
        again = 1;
      }
    }
    if (!again) break;
  }
  free(kv);
}

int pthread_key_create_fake(unsigned *key, void (*dtor)(void *)) {
  pthread_mutex_lock(&g_key_mutex);
  if (!g_master_key_ready) {
    if (pthread_key_create(&g_master_key, master_key_dtor) != 0) {
      pthread_mutex_unlock(&g_key_mutex);
      debugPrintf("pthread_key_create_fake: master key alloc failed\n");
      return EAGAIN;
    }
    g_master_key_ready = 1;
  }
  for (unsigned i = 0; i < FAKE_KEYS_MAX; i++) {
    if (!g_key_table[i].used) {
      g_key_table[i].used = 1;
      g_key_table[i].dtor = dtor;
      *key = i + 1;                 // 1-based: a zeroed key is invalid
      pthread_mutex_unlock(&g_key_mutex);
      return 0;
    }
  }
  pthread_mutex_unlock(&g_key_mutex);
  debugPrintf("pthread_key_create_fake: out of keys\n");
  return EAGAIN;
}

int pthread_key_delete_fake(unsigned key) {
  if (key == 0 || key > FAKE_KEYS_MAX) return EINVAL;
  pthread_mutex_lock(&g_key_mutex);
  g_key_table[key - 1].used = 0;
  g_key_table[key - 1].dtor = NULL;
  pthread_mutex_unlock(&g_key_mutex);
  return 0;
}

void *pthread_getspecific_fake(unsigned key) {
  if (key == 0 || key > FAKE_KEYS_MAX || !g_master_key_ready) return NULL;
  KeyValues *kv = pthread_getspecific(g_master_key);
  return kv ? kv->values[key - 1] : NULL;
}

int pthread_setspecific_fake(unsigned key, const void *value) {
  if (key == 0 || key > FAKE_KEYS_MAX || !g_master_key_ready) return EINVAL;
  KeyValues *kv = pthread_getspecific(g_master_key);
  if (!kv) {
    kv = calloc(1, sizeof(*kv));
    if (!kv) return ENOMEM;
    pthread_setspecific(g_master_key, kv);
  }
  kv->values[key - 1] = (void *)value;
  return 0;
}
