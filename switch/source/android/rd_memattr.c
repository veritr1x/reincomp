/* rd_memattr.c -- config.txt debug_mem: who holds the malloc heap.
 *
 * Every malloc/calloc/realloc/memalign/free of the program (the linker's --wrap) is tallied by
 * the address that called it: live bytes and blocks per caller, for blocks of MEMATTR_MIN bytes
 * or more. Smaller ones are summed, and one in MEMATTR_SAMPLE of them (picked by address) is
 * followed too, its size counted MEMATTR_SAMPLE times, so the callers that hold many small
 * blocks show as well ("small" lines). rd_memattr_log prints the largest callers; an address
 * inside the loader resolves with addr2line on nier_nx.elf, others against the module bases
 * the boot log prints. Off (two compares per call) unless debug_mem is set. MIT (see LICENSE). */
#include <malloc.h>
#include <stdint.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "util.h"

#define MEMATTR_MIN      1024u            /* blocks below this are not followed individually */
#define MEMATTR_SLOTS    (1u << 21)       /* live blocks followed (open addressing) */
#define MEMATTR_CALLERS  4096u
#define MEMATTR_TOP      28
#define MEMATTR_SAMPLE   16u              /* one small block in this many is followed */
#define SMALL_FLAG       0x80000000u      /* Slot.caller: an index into g_small_callers */

void *__real_malloc(size_t n);  void *__wrap_malloc(size_t n);
void *__real_calloc(size_t a, size_t b);  void *__wrap_calloc(size_t a, size_t b);
void *__real_realloc(void *p, size_t n);  void *__wrap_realloc(void *p, size_t n);
void  __real_free(void *p);  void __wrap_free(void *p);
void  rd_memattr_add(void *p, size_t n, void *caller);
void  rd_memattr_log(void);

typedef struct { uintptr_t ptr; uint32_t size, caller; } Slot;
typedef struct { uintptr_t addr; uint64_t bytes, blocks; } Caller;

static Slot *g_slots;                     /* allocated on first use, outside the tally */
static Caller g_callers[MEMATTR_CALLERS];
static Caller g_small_callers[MEMATTR_CALLERS];   /* sampled blocks below MEMATTR_MIN */
static uint64_t g_small_bytes, g_small_blocks, g_lost;
static Mutex g_lock;
static int g_busy;                        /* the tally's own allocation is not tallied */

static unsigned caller_index(Caller *table, uintptr_t addr) {
  unsigned i = (unsigned)((addr >> 2) * 2654435761u) % MEMATTR_CALLERS;
  for (unsigned n = 0; n < MEMATTR_CALLERS; n++, i = (i + 1) % MEMATTR_CALLERS) {
    if (table[i].addr == addr) return i;
    if (!table[i].addr) { table[i].addr = addr; return i; }
  }
  return 0;
}

static int sampled(const void *p) { return ((unsigned)(((uintptr_t)p >> 4) * 2654435761u) >> 16) % MEMATTR_SAMPLE == 0; }

void rd_memattr_add(void *p, size_t n, void *caller) {
  if (!config.debug_mem || !p || g_busy) return;
  mutexLock(&g_lock);
  const int small = n < MEMATTR_MIN;
  if (small) {
    g_small_bytes += n; g_small_blocks++;
    if (!sampled(p)) { mutexUnlock(&g_lock); return; }
  }
  if (!g_slots) { g_busy = 1; g_slots = __real_calloc(MEMATTR_SLOTS, sizeof *g_slots); g_busy = 0; }
  if (g_slots) {
    unsigned i = (unsigned)(((uintptr_t)p >> 4) * 2654435761u) & (MEMATTR_SLOTS - 1), tries = 0;
    while (g_slots[i].ptr > 1 && tries < 64) { i = (i + 1) & (MEMATTR_SLOTS - 1); tries++; }
    if (tries < 64) {
      Caller *table = small ? g_small_callers : g_callers;
      const unsigned c = caller_index(table, (uintptr_t)caller);
      g_slots[i] = (Slot){ (uintptr_t)p, (uint32_t)(n > UINT32_MAX ? UINT32_MAX : n), small ? c | SMALL_FLAG : c };
      table[c].bytes += n; table[c].blocks++;
    } else g_lost++;
  }
  mutexUnlock(&g_lock);
}

static void drop(void *p) {
  if (!config.debug_mem || !p || !g_slots) return;
  mutexLock(&g_lock);
  unsigned i = (unsigned)(((uintptr_t)p >> 4) * 2654435761u) & (MEMATTR_SLOTS - 1);
  for (unsigned tries = 0; tries < 64 && g_slots[i].ptr; tries++, i = (i + 1) & (MEMATTR_SLOTS - 1)) {
    if (g_slots[i].ptr != (uintptr_t)p) continue;
    const uint32_t ci = g_slots[i].caller;
    Caller *c = ci & SMALL_FLAG ? &g_small_callers[ci & ~SMALL_FLAG] : &g_callers[ci];
    c->bytes -= g_slots[i].size; c->blocks--;
    g_slots[i].ptr = 1;                   /* tombstone: later blocks of the chain stay findable */
    break;
  }
  mutexUnlock(&g_lock);
}

void *__wrap_malloc(size_t n) { void *p = __real_malloc(n); rd_memattr_add(p, n, __builtin_return_address(0)); return p; }
void *__wrap_calloc(size_t a, size_t b) { void *p = __real_calloc(a, b); rd_memattr_add(p, a * b, __builtin_return_address(0)); return p; }
void *__wrap_realloc(void *old, size_t n) {
  drop(old);
  void *p = __real_realloc(old, n);
  rd_memattr_add(p ? p : old, n, __builtin_return_address(0));
  return p;
}
void __wrap_free(void *p) { drop(p); __real_free(p); }

void rd_memattr_log(void) {
  if (!config.debug_mem) return;
  static Caller top[MEMATTR_TOP];
  memset(top, 0, sizeof top);
  uint64_t total = 0;
  mutexLock(&g_lock);
  for (unsigned i = 0; i < MEMATTR_CALLERS; i++) {
    const Caller c = g_callers[i];
    total += c.bytes;
    for (int k = 0; k < MEMATTR_TOP; k++) {
      if (c.bytes <= top[k].bytes) continue;
      memmove(&top[k + 1], &top[k], (size_t)(MEMATTR_TOP - 1 - k) * sizeof top[0]);
      top[k] = c;
      break;
    }
  }
  /* live block sizes of the largest caller, by power of two */
  static uint64_t hist_bytes[40]; static uint32_t hist_n[40];
  memset(hist_bytes, 0, sizeof hist_bytes); memset(hist_n, 0, sizeof hist_n);
  if (g_slots && top[0].addr)
    for (unsigned i = 0; i < MEMATTR_SLOTS; i++) {
      if (g_slots[i].ptr <= 1 || (g_slots[i].caller & SMALL_FLAG) || g_callers[g_slots[i].caller].addr != top[0].addr) continue;
      const int b = 63 - __builtin_clzll((uint64_t)g_slots[i].size | 1);
      hist_bytes[b] += g_slots[i].size; hist_n[b]++;
    }
  static Caller stop[12];
  memset(stop, 0, sizeof stop);
  uint64_t small_live = 0;
  for (unsigned i = 0; i < MEMATTR_CALLERS; i++) {
    const Caller c = g_small_callers[i];
    small_live += c.bytes;
    for (int k = 0; k < 12; k++) {
      if (c.bytes <= stop[k].bytes) continue;
      memmove(&stop[k + 1], &stop[k], (size_t)(11 - k) * sizeof stop[0]);
      stop[k] = c;
      break;
    }
  }
  const uint64_t small = g_small_bytes, lost = g_lost;
  mutexUnlock(&g_lock);
  debugPrintf("[memattr] small blocks live: about %llu MB (1 in %u followed)\n",
              (unsigned long long)(small_live * MEMATTR_SAMPLE >> 20), MEMATTR_SAMPLE);
  for (int k = 0; k < 12 && stop[k].bytes * MEMATTR_SAMPLE >= (2u << 20); k++)
    debugPrintf("[memattr] small %5llu MB in about %7llu blocks from %p\n",
                (unsigned long long)(stop[k].bytes * MEMATTR_SAMPLE >> 20),
                (unsigned long long)(stop[k].blocks * MEMATTR_SAMPLE), (void *)stop[k].addr);
  debugPrintf("[memattr] followed blocks %llu MB live; small blocks %llu MB allocated in all; %llu not followed\n",
              (unsigned long long)(total >> 20), (unsigned long long)(small >> 20), (unsigned long long)lost);
  for (int b = 0; b < 40; b++)
    if (hist_bytes[b] >= (1u << 20))
      debugPrintf("[memattr] largest caller: %u blocks of %u KB and up hold %llu MB\n", (unsigned)hist_n[b],
                  (unsigned)((1ull << b) >> 10), (unsigned long long)(hist_bytes[b] >> 20));
  for (int k = 0; k < MEMATTR_TOP && top[k].bytes >= (4u << 20); k++)
    debugPrintf("[memattr] %5llu MB in %7llu blocks from %p\n", (unsigned long long)(top[k].bytes >> 20),
                (unsigned long long)top[k].blocks, (void *)top[k].addr);
}
