/* Linux host equivalents of the libnx primitives used by nxgo_network.c. */
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <time.h>
typedef pthread_t Thread;
typedef pthread_mutex_t Mutex;
typedef pthread_cond_t CondVar;
#define mutexLock pthread_mutex_lock
#define mutexUnlock pthread_mutex_unlock
#define condvarWait pthread_cond_wait
#define condvarWakeAll pthread_cond_broadcast
#define armTicksToNs(n) (n)
static inline uint64_t armGetSystemTick(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ULL + t.tv_nsec;
}
static inline int condvarWaitTimeout(CondVar *cv, Mutex *m, uint64_t ns) {
    if (ns == UINT64_MAX) return pthread_cond_wait(cv, m);
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    ns += (uint64_t)t.tv_nsec;
    t.tv_sec += ns / 1000000000;
    t.tv_nsec = ns % 1000000000;
    return pthread_cond_timedwait(cv, m, &t);
}
