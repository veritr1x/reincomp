/* shim_mmap_oc.c -- the stack-region overcommit window: Unity's huge PROT_NONE reservations get
 * cheap address space there, and pages are backed from a small heap pool on mprotect(RW).
 *
 * Split out of libc_shim.c, forked from badpiggies_nx by ChanseyIsTheBest
 * (https://github.com/ChanseyIsTheBest/badpiggies_nx, commit 7726be3); changed for realdrift_nx.
 * MIT (see LICENSE). */
#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>

#include "config.h"
#include "util.h"
#include <stdlib.h>
#include <malloc.h>
#include "libc_shim.h"
#include "shim_mmap.h"
#include "so_util.h"
#include "rd_codeaddr.h"

// ===========================================================================
// Stack-region overcommit (OC) arena.
// Boot probe established: svcMapMemory can alias heap pages into the STACK
// region (the alias region is rejected, kernel err 0xdc01), and Unity reserves
// ~2.8GB of PROT_NONE blocks while committing only ~80MB via mprotect(RW) with
// ZERO decommits. So we satisfy the big PROT_NONE reservations from a cheap
// stack-region address window and alias a small bump-allocated heap commit-pool
// in on mprotect(RW). Tried BEFORE the heap-backed arena for big anon PROT_NONE
// maps; anything else (and overflow when the window fills) falls through to the
// heap-backed arena, so if OC setup fails the engine runs exactly as before.
// Because decommits are never observed, the pool is a no-reclaim bump allocator.
// ===========================================================================
static uint8_t *oc_base;        // stack-region window base (256MB-aligned)
size_t          oc_pages;       // window size in pages (0 => OC disabled)
static uint8_t *oc_used;        // 1/page: address space reserved by an mmap
static uint8_t *oc_committed;   // 1/page: physically backed via svcMapMemory
static uint8_t *oc_pool;        // commit-pool base (heap, page-aligned)
static size_t   oc_pool_pages;  // pool capacity in pages
static size_t   oc_pool_bump;   // next free pool page (bump; no reclaim)
static size_t   oc_live_pages;  // committed pages (diagnostic)
/* nier_nx: Unity 2019.4 reserves more 256 MB pools than the 2 GB stack region holds. With
 * oc_codemap set the window lives in the large ASLR region instead and pages are backed with
 * svcMapProcessCodeMemory + RW (as the loaded libraries are), and the commit pool grows in
 * OC_POOL_BYTES chunks taken from newlib as it runs out. */
int oc_codemap = 0;

static int oc_pool_grow(void) {
  void *p = memalign(MMAP_PAGE, OC_POOL_BYTES);
  if (!p) return 0;
  oc_pool = (uint8_t *)p; oc_pool_pages = OC_POOL_BYTES / MMAP_PAGE; oc_pool_bump = 0;
  return 1;
}

/* Handing memory back (nier_nx, growable pool only).
 *
 * The engine does release what it committed: it marks the pages unneeded (madvise DONTNEED)
 * and takes their access away (mprotect NONE), or unmaps the range. Left mapped, as this file
 * did at first, a session's committed memory only ever grew (320 MB to 670 MB over two quests).
 * A page released one of those ways is unmapped from the window, and the pool page behind it
 * goes on a list that later commits use before the pool grows. A page is only unmapped once
 * the engine may no longer touch it: after both DONTNEED and NONE, or after munmap. */
/* Tables of the debug_mem report (oc_log_holders, below). */
#define OC_RES_MAX  64
#define OC_WHO_MAX  4096
#define OC_WHO_DEEP 6
static struct { uint32_t first, pages; } oc_res[OC_RES_MAX];
static int oc_res_n;
static struct { uint64_t pc[OC_WHO_DEEP]; uint32_t live, total; } oc_who[OC_WHO_MAX];
static int oc_who_n;                 /* entry 0 = unknown or table full */
static uint16_t *oc_owner;           /* per window page: its oc_who entry */
#define OC_COMMITTED 1u        /* oc_committed[page] bits */
#define OC_NONE      2u        /* access taken away since the commit */
#define OC_DONTNEED  4u        /* contents declared unneeded since the commit */
#define OC_MIN_RELEASE 16u     /* pages: shorter runs stay mapped (kernel memory blocks are finite) */
#define OC_FREE_MAX  8192
static uint32_t *oc_src;                         /* per window page: its pool page's address >> 12 */
static struct { uint32_t page, count; } oc_free[OC_FREE_MAX];   /* pool pages handed back */
static int      oc_free_n;
static size_t   oc_free_pages;
static uint64_t oc_stat_none, oc_stat_dontneed, oc_stat_unmap, oc_stat_released, oc_stat_reused;

static void oc_free_put(uint32_t page, uint32_t count) {
  for (int i = 0; i < oc_free_n; i++) {          /* joins a neighbour when it can */
    if (oc_free[i].page + oc_free[i].count == page) { oc_free[i].count += count; oc_free_pages += count; return; }
    if (page + count == oc_free[i].page) { oc_free[i].page = page; oc_free[i].count += count; oc_free_pages += count; return; }
  }
  oc_free[oc_free_n].page = page; oc_free[oc_free_n].count = count;
  oc_free_n++; oc_free_pages += count;
}

/* Unmaps the releasable pages of [first, first+cnt) and lists their pool pages as free.
 * unmapped: the range was munmap'ed, so every committed page goes. caller holds g_mmap_lock. */
static void oc_release_locked(size_t first, size_t cnt, int unmapped) {
  if (!oc_codemap || !oc_src) return;
  const uint8_t need = unmapped ? OC_COMMITTED : (OC_COMMITTED | OC_NONE | OC_DONTNEED);
  size_t i = 0;
  while (i < cnt) {
    if ((oc_committed[first + i] & need) != need) { i++; continue; }
    size_t run = 1;                              /* same state, and pool pages in a row */
    while (i + run < cnt && (oc_committed[first + i + run] & need) == need &&
           oc_src[first + i + run] == oc_src[first + i] + run) run++;
    if (run >= OC_MIN_RELEASE && oc_free_n < OC_FREE_MAX) {
      void *dst = oc_base + (first + i) * MMAP_PAGE;
      void *src = (void *)((uintptr_t)oc_src[first + i] << 12);
      Result rc = svcUnmapProcessCodeMemory(so_self_handle(), (u64)(uintptr_t)dst, (u64)(uintptr_t)src,
                                            (u64)run * MMAP_PAGE);
      if (R_SUCCEEDED(rc)) {
        oc_free_put(oc_src[first + i], (uint32_t)run);
        for (size_t k = 0; k < run; k++) {
          oc_committed[first + i + k] = 0; oc_src[first + i + k] = 0;
          if (oc_owner) oc_who[oc_owner[first + i + k]].live--;
        }
        oc_live_pages -= run;
        const uint64_t before = oc_stat_released;
        oc_stat_released += (uint64_t)run * MMAP_PAGE;
        if ((before >> 26) != (oc_stat_released >> 26))
          debugPrintf("[oc] handed back %llu MB so far (%llu MB reused, %zu MB waiting); asked: none %llu MB, dontneed %llu MB, unmap %llu MB; live %zu MB\n",
                      (unsigned long long)(oc_stat_released >> 20), (unsigned long long)(oc_stat_reused >> 20),
                      (oc_free_pages * MMAP_PAGE) >> 20, (unsigned long long)(oc_stat_none >> 20),
                      (unsigned long long)(oc_stat_dontneed >> 20), (unsigned long long)(oc_stat_unmap >> 20),
                      (oc_live_pages * MMAP_PAGE) >> 20);
      } else {
        static unsigned fails;
        if (++fails <= 5) debugPrintf("[oc] unmap FAIL dst=%p run=%zu rc=0x%x\n", dst, run, rc);
      }
    }
    i += run;
  }
}

/* The engine took access away from (how = OC_NONE) or declared unneeded (OC_DONTNEED) the
 * whole pages of [addr,len). caller holds g_mmap_lock. */
void oc_note_locked(void *addr, size_t len, unsigned how) {
  if ((uint8_t *)addr < oc_base) return;
  const size_t first = ((uint8_t *)addr - oc_base + MMAP_PAGE - 1) / MMAP_PAGE;
  const size_t end = ((uint8_t *)addr - oc_base + len) / MMAP_PAGE;
  if (first >= oc_pages || end <= first) return;
  const size_t cnt = (end > oc_pages ? oc_pages : end) - first;
  uint64_t hit = 0;
  for (size_t i = 0; i < cnt; i++)
    if (oc_committed[first + i] & OC_COMMITTED) { oc_committed[first + i] |= (uint8_t)how; hit++; }
  if (how == OC_NONE) oc_stat_none += hit * MMAP_PAGE; else oc_stat_dontneed += hit * MMAP_PAGE;
  oc_release_locked(first, cnt, 0);
}

/* Who holds the window (config.txt debug_mem): every reservation with what is committed in it,
 * and the committed pages by the engine code that committed them (the first three return
 * addresses into game code on the committing thread's stack). */

static void oc_res_add(size_t first, size_t pages) {
  if (oc_res_n < OC_RES_MAX) { oc_res[oc_res_n].first = (uint32_t)first; oc_res[oc_res_n].pages = (uint32_t)pages; oc_res_n++; }
}

static int oc_game_code(uint64_t v) {
  so_module *m = so_find_module_by_addr((const void *)(uintptr_t)v);
  return m && rd_is_code_return_addr(v, (uint64_t)(uintptr_t)m->load_virtbase, m->phdr, m->phnum);
}

/* The oc_who entry of the engine code now committing: scans this thread's stack above sp. */
static uint16_t oc_who_now(const uint64_t *sp) {
  if (!config.debug_mem || !oc_owner) return 0;
  if (!oc_who_n) oc_who_n = 1;
  uint64_t pc[OC_WHO_DEEP] = {0};
  MemoryInfo mi; u32 pi;
  if (R_FAILED(svcQueryMemory(&mi, &pi, (u64)(uintptr_t)sp))) return 0;
  const uint64_t *end = (const uint64_t *)(uintptr_t)(mi.addr + mi.size);
  if ((uintptr_t)end > (uintptr_t)sp + 0x4000) end = sp + 0x4000 / sizeof *sp;
  int found = 0;
  for (const uint64_t *q = sp; q < end && found < OC_WHO_DEEP; q++)
    if (oc_game_code(*q)) pc[found++] = *q;
  if (!found) return 0;
  for (int i = 1; i < oc_who_n; i++)
    if (!memcmp(oc_who[i].pc, pc, sizeof pc)) return (uint16_t)i;
  if (oc_who_n >= OC_WHO_MAX) return 0;
  for (int k = 0; k < OC_WHO_DEEP; k++) oc_who[oc_who_n].pc[k] = pc[k];
  return (uint16_t)oc_who_n++;
}

/* Logs the window's holders (debug_mem). Takes g_mmap_lock itself. */
void oc_log_holders(void) {
  static struct { char line[240]; } out[OC_RES_MAX + 16];
  int n = 0;
  if (!config.debug_mem || !oc_pages) return;
  mutexLock(&g_mmap_lock);
  for (int r = 0; r < oc_res_n; r++) {
    size_t c = 0, wait = 0;
    for (size_t i = 0; i < oc_res[r].pages; i++) {
      const uint8_t f = oc_committed[oc_res[r].first + i];
      if (f) c++;
      if (f & (OC_NONE | OC_DONTNEED)) wait++;
    }
    if (c < 256) continue;                                     /* under 1 MB */
    snprintf(out[n++].line, sizeof out[0].line, "[ocattr] region %p (%u MB reserved): %zu MB committed, %zu MB of it given up but still mapped",
             oc_base + (size_t)oc_res[r].first * MMAP_PAGE, (unsigned)(oc_res[r].pages >> 8), c >> 8, wait >> 8);
  }
  static uint8_t shown[OC_WHO_MAX];
  memset(shown, 0, sizeof shown);
  for (int k = 0; k < 14; k++) {                               /* the largest holders; U = libunity, I = libil2cpp */
    int best = -1;
    for (int i = 0; i < oc_who_n; i++) if (!shown[i] && oc_who[i].live >= 256 && (best < 0 || oc_who[i].live > oc_who[best].live)) best = i;
    if (best < 0) break;
    shown[best] = 1;
    int len = snprintf(out[n].line, sizeof out[0].line, "[ocattr]  %4u MB live (%u MB ever) by",
                       (unsigned)(oc_who[best].live >> 8), (unsigned)(oc_who[best].total >> 8));
    for (int f = 0; f < OC_WHO_DEEP && oc_who[best].pc[f] && len > 0 && (size_t)len < sizeof out[0].line - 24; f++) {
      so_module *m = so_find_module_by_addr((const void *)(uintptr_t)oc_who[best].pc[f]);
      if (!m) break;
      const char *base = m->name;
      for (const char *c = m->name; *c; c++) if (*c == '/') base = c + 1;
      len += snprintf(out[n].line + len, sizeof out[0].line - (size_t)len, " %c+%llx", base[3] == 'u' ? 'U' : base[3] == 'i' ? 'I' : 'M',
                      (unsigned long long)(oc_who[best].pc[f] - (uint64_t)(uintptr_t)m->load_virtbase));
    }
    n++;
  }
  mutexUnlock(&g_mmap_lock);
  for (int i = 0; i < n; i++) debugPrintf("%s\n", out[i].line);
}

// Called once from main() after the newlib heap exists. window = a reserved
// stack-region range; pool = a heap buffer. Returns 1 if OC is armed.
int oc_arena_init(void *window, size_t window_bytes, void *pool, size_t pool_bytes) {
  if (!window || !pool || !window_bytes || !pool_bytes) return 0;
  size_t wp = window_bytes / MMAP_PAGE;
  uint8_t *u = (uint8_t *)calloc(wp, 1);
  uint8_t *c = (uint8_t *)calloc(wp, 1);
  if (!u || !c) { free(u); free(c); return 0; }
  oc_src = (uint32_t *)calloc(wp, sizeof *oc_src);   /* NULL: nothing is handed back */
  if (config.debug_mem) oc_owner = (uint16_t *)calloc(wp, sizeof *oc_owner);
  mutexLock(&g_mmap_lock);
  oc_base = (uint8_t *)window; oc_pages = wp; oc_used = u; oc_committed = c;
  oc_pool = (uint8_t *)pool; oc_pool_pages = pool_bytes / MMAP_PAGE;
  oc_pool_bump = 0; oc_live_pages = 0;
  mutexUnlock(&g_mmap_lock);
  return 1;
}

int oc_contains(void *addr) {
  return oc_pages && (uint8_t *)addr >= oc_base &&
         (uint8_t *)addr < oc_base + oc_pages * MMAP_PAGE;
}

// A thread stack (e.g. an audio worker's) can get mapped by libnx INSIDE the OC
// window after arm time -- the boot hole-scan can't see stacks created later, and
// the virtmem reservation on the window doesn't reliably deflect them. Reserving
// such a range and later svcMapMemory'ing over it fails (0xd401 InvalidCurrentMemory)
// and leaves Unity's allocation unbacked -> the engine faults. So before handing out
// a candidate, confirm every page is still Unmapped; if a mapped span is found, mark
// its OC pages used so the scan permanently routes around it. caller holds g_mmap_lock.
static int oc_range_occupied(size_t i, size_t need) {
  uint64_t a   = (uint64_t)(uintptr_t)(oc_base + i * MMAP_PAGE);
  uint64_t end = a + (uint64_t)need * MMAP_PAGE;
  int occ = 0;
  while (a < end) {
    MemoryInfo mi; u32 pi;
    if (R_FAILED(svcQueryMemory(&mi, &pi, a))) { occ = 1; break; }
    uint64_t span_end = mi.addr + mi.size;
    if (span_end <= a) { occ = 1; break; }
    if (mi.type != MemType_Unmapped) {
      occ = 1;
      uint64_t s = mi.addr > (uint64_t)(uintptr_t)oc_base ? mi.addr
                                                          : (uint64_t)(uintptr_t)oc_base;
      size_t p0 = (size_t)((s - (uint64_t)(uintptr_t)oc_base) / MMAP_PAGE);
      size_t p1 = (size_t)((span_end - (uint64_t)(uintptr_t)oc_base + MMAP_PAGE - 1) / MMAP_PAGE);
      for (size_t k = p0; k < p1 && k < oc_pages; k++) oc_used[k] = 1;
      debugPrintf("[oc] window range 0x%llx has mapped span 0x%llx..0x%llx (type=0x%x) -> routing around\n",
                  (unsigned long long)s, (unsigned long long)mi.addr,
                  (unsigned long long)span_end, mi.type);
    }
    a = span_end;
  }
  return occ;
}

// Reserve address space in the OC window. Mirrors mmap_arena_alloc_locked's
// 256MB-aligned tail-overflow so Unity's 511MB over-map nets one 256MB slot.
// caller holds g_mmap_lock.
void *oc_alloc_locked(size_t len, size_t *got) {
  *got = 0;
  if (!oc_pages) return NULL;
  size_t need = (len + MMAP_PAGE - 1) / MMAP_PAGE; if (!need) need = 1;
  const size_t step = MMAP_BIG_ALIGN / MMAP_PAGE;
  size_t kept = need > step ? need - step : need;
  for (size_t i = 0; i + need <= oc_pages; i += step) {        // pass 1: full over-map fits
    size_t run = 0; while (run < need && !oc_used[i + run]) run++;
    if (run == need) {
      if (oc_range_occupied(i, need)) continue;   // a thread stack landed here -> skip
      for (size_t k = 0; k < need; k++) oc_used[i + k] = 1;
      oc_res_add(i, need);
      *got = need * MMAP_PAGE; return oc_base + i * MMAP_PAGE;
    }
  }
  for (size_t i = 0; i < oc_pages; i += step) {                // pass 2: tail slot
    if (i + need <= oc_pages) continue;
    size_t avail = oc_pages - i; if (avail < kept) continue;
    size_t run = 0; while (run < avail && !oc_used[i + run]) run++;
    if (run == avail) {
      if (oc_range_occupied(i, avail)) continue;  // a thread stack landed here -> skip
      for (size_t k = 0; k < avail; k++) oc_used[i + k] = 1;
      oc_res_add(i, avail);
      *got = avail * MMAP_PAGE; return oc_base + i * MMAP_PAGE;
    }
  }
  return NULL;
}

// Commit [addr,len): alias contiguous bump-pool runs into the reserved OC range
// via svcMapMemory (which remaps the pool source away -- we only access via the
// OC address). Already-committed pages are skipped. caller holds g_mmap_lock.
void oc_commit_locked(void *addr, size_t len) {
  const uint16_t who = oc_who_now((const uint64_t *)__builtin_frame_address(0));
  if ((uint8_t *)addr < oc_base) return;
  size_t first = ((uint8_t *)addr - oc_base) / MMAP_PAGE;
  size_t cnt   = (len + MMAP_PAGE - 1) / MMAP_PAGE;
  if (first >= oc_pages) return;
  if (first + cnt > oc_pages) cnt = oc_pages - first;
  size_t i = 0;
  while (i < cnt) {
    if (oc_committed[first + i]) {          /* in use again; unneeded contents read as zero, as on Linux */
      if (oc_committed[first + i] & OC_DONTNEED) memset(oc_base + (first + i) * MMAP_PAGE, 0, MMAP_PAGE);
      oc_committed[first + i] = OC_COMMITTED; i++; continue;
    }
    size_t run = 0;
    while (i + run < cnt && !oc_committed[first + i + run]) run++;
    uint8_t *reuse = NULL;                  /* pool pages the engine handed back come first */
    if (oc_codemap && oc_free_n) {
      const int f = oc_free_n - 1;
      if (run > oc_free[f].count) run = oc_free[f].count;
      reuse = (uint8_t *)((uintptr_t)oc_free[f].page << 12);
    } else
    if (oc_codemap) {                       /* growable pool: a run never spans two chunks */
      if (oc_pool_bump >= oc_pool_pages && !oc_pool_grow()) {
        debugPrintf("[oc] commit-pool cannot grow: newlib exhausted (live %zu MB)\n",
                    (oc_live_pages * MMAP_PAGE) >> 20);
        return;
      }
      if (run > oc_pool_pages - oc_pool_bump) run = oc_pool_pages - oc_pool_bump;
    }
    if (!reuse && oc_pool_bump + run > oc_pool_pages) {
      debugPrintf("[oc] commit-pool EXHAUSTED: need %zu pages, %zu left (live %zu MB)\n",
                  run, oc_pool_pages - oc_pool_bump, (oc_live_pages * MMAP_PAGE) >> 20);
      return;   // can't back; touching it would fault (shouldn't happen at pool size)
    }
    void *dst = oc_base + (first + i) * MMAP_PAGE;
    void *src = reuse ? (void *)reuse : (void *)(oc_pool + oc_pool_bump * MMAP_PAGE);
    Result rc;
    if (oc_codemap) {
      rc = svcMapProcessCodeMemory(so_self_handle(), (u64)(uintptr_t)dst, (u64)(uintptr_t)src, (u64)run * MMAP_PAGE);
      if (R_SUCCEEDED(rc))
        rc = svcSetProcessMemoryPermission(so_self_handle(), (u64)(uintptr_t)dst, (u64)run * MMAP_PAGE, Perm_Rw);
    } else {
      rc = svcMapMemory(dst, src, (u64)run * MMAP_PAGE);
    }
    if (R_FAILED(rc)) {
      debugPrintf("[oc] map FAIL dst=%p run=%zu rc=0x%x codemap=%d\n", dst, run, rc, oc_codemap);
      return;
    }
    memset(dst, 0, run * MMAP_PAGE);   // freshly committed anon must read as zero
    for (size_t k = 0; k < run; k++) {
      oc_committed[first + i + k] = OC_COMMITTED;
      if (oc_src) oc_src[first + i + k] = (uint32_t)(((uintptr_t)src >> 12) + k);
      if (oc_owner) oc_owner[first + i + k] = who;
    }
    oc_who[who].live += (uint32_t)run; oc_who[who].total += (uint32_t)run;
    if (reuse) {
      const int f = oc_free_n - 1;
      oc_free[f].page += (uint32_t)run; oc_free[f].count -= (uint32_t)run;
      if (!oc_free[f].count) oc_free_n--;
      oc_free_pages -= run; oc_stat_reused += (uint64_t)run * MMAP_PAGE;
    } else oc_pool_bump += run;
    oc_live_pages += run;
    if (((oc_live_pages * MMAP_PAGE) >> 24) != (((oc_live_pages - run) * MMAP_PAGE) >> 24))
      debugPrintf("[oc] committed %zu MB (pool %zu/%zu MB)\n",
                  (oc_live_pages * MMAP_PAGE) >> 20,
                  (oc_pool_bump * MMAP_PAGE) >> 20, (oc_pool_pages * MMAP_PAGE) >> 20);
    i += run;
  }
}

// munmap of an OC range: its committed pages are handed back (oc_release_locked) and the
// address space is free again. A committed run too short to hand back stays reserved and
// mapped, so a later reservation cannot collide with a live alias.
void oc_free_locked(void *addr, size_t len) {
  if ((uint8_t *)addr < oc_base) return;
  size_t first = ((uint8_t *)addr - oc_base) / MMAP_PAGE;
  size_t cnt   = (len + MMAP_PAGE - 1) / MMAP_PAGE;
  if (first >= oc_pages) return;
  if (first + cnt > oc_pages) cnt = oc_pages - first;
  for (size_t i = 0; i < cnt; i++) if (oc_committed[first + i]) oc_stat_unmap += MMAP_PAGE;
  oc_release_locked(first, cnt, 1);
  for (size_t i = 0; i < cnt; i++)
    if (!oc_committed[first + i]) oc_used[first + i] = 0;
}

size_t oc_committed_locked(size_t *pool) {
  *pool = oc_pool_pages * MMAP_PAGE;
  return oc_live_pages * MMAP_PAGE;
}
