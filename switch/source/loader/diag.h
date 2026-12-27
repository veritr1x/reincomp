/* diag.h -- thread registry + stall watchdog for the frame-1 black-hang hunt.
 *
 * Purpose: a parked thread prints nothing, so we make the hang self-report.
 * Every thread that can block forever publishes a "wait beacon" (what kind of
 * wait, on which object, since when) into a small registry. An independent
 * libnx watchdog thread (NOT routed through the pthread shim we are debugging)
 * notices when frame progress stops and dumps every thread's state to the log.
 *
 * Overhead is near-zero on the happy path: a wait beacon is a few volatile
 * stores, and nothing is logged until a stall is actually detected.
 *
 * This software may be modified and distributed under the terms of the MIT
 * license. See the LICENSE file for details.
 * Forked from badpiggies_nx by ChanseyIsTheBest (https://github.com/ChanseyIsTheBest/badpiggies_nx,
 * commit 7726be3), from the so-loader lineage; changed for realdrift_nx. MIT (see LICENSE).
 */
#ifndef DIAG_H
#define DIAG_H

#include "rd_loadprof.h"   /* rd_loadprof_thread */
#include "rd_thrstat.h"    /* rd_thrstat_thread */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* wait kinds, kept in sync with diag_wait_kind_name() in diag.c */
enum {
  DIAG_W_NONE = 0,
  DIAG_W_COND,        /* pthread_cond_wait / timedwait                       */
  DIAG_W_JOIN,        /* pthread_join                                        */
  DIAG_W_SEM,         /* sem_wait / semaphoreWait                            */
  DIAG_W_MUTEX,       /* contended pthread_mutex_lock (uncontended skips it) */
  DIAG_W_RWLOCK,      /* rwlock read/write lock                              */
  DIAG_W_FUTEX,       /* infinite FUTEX_WAIT (re-poll spin)                  */
};

/* Called from the thread that is about to run engine code. `entry` is the
 * guest entry fn (for labelling), is_main_engine marks the first engine thread
 * (android_main). Safe to call once per thread; sets this thread's TLS slot. */
void diag_thread_register(const void *entry, int is_main_engine);
void diag_thread_unregister(void);

/* Record a human name for the current thread (from pthread_setname_np/prctl).
 * If `target` is non-NULL it is a host pthread_t to match; NULL means "self". */
void diag_set_name(void *target_pthread, const char *name);

/* Wait beacons. enter() publishes (kind,obj,now); exit() clears. Cheap. */
void diag_wait_enter(int kind, const void *obj);
void diag_wait_exit(void);

/* Liveness counter for the futex re-poll path: a thread spinning here is alive
 * (value never satisfied), distinct from a hard-parked cond/sem/join. */
void diag_futex_spin(const void *obj);

/* Main render loop calls this once per frame so the watchdog can see progress.
 * `frame` is the current frame index (recorded for the dump header). */
void diag_frame(int frame);

/* Spawn the watchdog. Idempotent. Call once after boot, before the loop. */
void diag_watchdog_start(void);
void diag_watchdog_stop(void);

/* debug_load (rd_loadprof.h): fills out[0..max) with every registered engine thread's id, name
 * and CPU time so far (svcGetInfo ThreadTickCount); returns how many. Any thread. */
int diag_thread_cpu(rd_loadprof_thread *out, int max);

/* debug_threads (rd_thrstat.h): fills out[0..max) with every registered engine thread's id,
 * name, priority, ideal core, affinity mask and CPU time on all cores so far; returns how
 * many. Any thread; takes no lock (a thread that registers meanwhile may be missed). */
int diag_thread_sample(rd_thrstat_thread *out, int max);

/* Logs the calling thread like a stall dump does (caller address, frame-pointer backtrace,
 * game return addresses on the stack), every line starting with `tag`, under a header naming
 * `what`. For rd_exitlog.c: the process is about to exit. Takes no locks of its own. */
void diag_report_self(const char *tag, const char *what);

/* Horizon handle of the registered thread `want` (lock-free), or 0. */
#include <pthread.h>
#include <switch.h>
Handle diag_handle_for_pthread(pthread_t want);

#ifdef __cplusplus
}
#endif

#endif /* DIAG_H */
