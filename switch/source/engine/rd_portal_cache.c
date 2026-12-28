/* Preserve Unity's camera setup, per-slice work buffers, dynamic objects
 * and job completion. Cache only the output of the inner, static raster
 * query on the verified emulator builds. */
#ifdef NIER_EMU
#include <zlib.h>
#include "rd_a64.h"
#include "rd_modimage.h"
#include "rd_perfstat.h"
#include "util.h"
#include "rd_portal_cache.h"
#include "rd_unity_build.h"
#include "so_util.h"

extern so_module unity_mod;
int rd_install_portal_cache(uintptr_t ub);

typedef int (*QueryFn)(void *, void *, const void *, unsigned, unsigned, unsigned);
typedef int (*RasterFn)(void *, void *, unsigned, unsigned, const void *, int);
static QueryFn query;
static RasterFn raster;

typedef struct {
  const uint8_t *camera;
  PortalOutput *out;
  unsigned slice;
} PortalJob;

typedef struct {
  PortalCache cache;
  unsigned busy;
#ifdef NIER_PORTAL_PROFILE
  unsigned calls, accepted, hits, validations;
#endif
} PortalSlot;

static __thread PortalJob *current_job;
static PortalSlot slots[2];

static int query_view(void *self, void *output, const void *camera,
                      unsigned flags, unsigned slice, unsigned count) {
  PortalJob job = {camera, output, slice}, *previous = current_job;
  current_job = count == 2 && slice < 2 && !flags ? &job : NULL;
  int result = query(self, output, camera, flags, slice, count);
  current_job = previous;
  return result;
}

static int raster_view(void *self, void *context, unsigned a, unsigned b,
                       const void *bounds, int mode) {
  PortalJob *job = current_job;
  if (!job || !self || a != 1 || b != 1 || mode != -1)
    return raster(self, context, a, b, bounds, mode);

  /* A job can move between the main and worker threads from one frame to
   * the next. Never stall another view, or touch its live buffers. */
  PortalSlot *slot = &slots[job->slice];
  if (__atomic_exchange_n(&slot->busy, 1, __ATOMIC_ACQUIRE))
    return raster(self, context, a, b, bounds, mode);
  PortalCache *cache = &slot->cache;
  PortalKey key;
  PortalOutput *out = job->out;
  int result = 0;
  if (cache->disabled || !portal_key(&key, job->camera, context, out, bounds)) {
    cache->valid = 0;
    result = raster(self, context, a, b, bounds, mode);
  } else {
    unsigned frame = __atomic_load_n(&nx_stat_presents, __ATOMIC_RELAXED);
    int matching = portal_match(cache, &key, frame);
#ifdef NIER_PORTAL_PROFILE
    slot->accepted++;
#endif
    if (matching && cache->checks++ % 61 != 0) {
      portal_replay(cache, out, frame);
#ifdef NIER_PORTAL_PROFILE
      slot->hits++;
#endif
    } else {
      uint8_t header[PORTAL_DEPTH_HEADER];
      memcpy(header, out->depth, sizeof header);
      result = raster(self, context, a, b, bounds, mode);
      int ok = !result && !memcmp(header, out->depth, sizeof header);
      portal_record(cache, &key, out, frame, matching, ok);
      if (cache->disabled) debugPrintf("[visibility] inputs changed, using engine results\n");
#ifdef NIER_PORTAL_PROFILE
      slot->validations += matching;
#endif
    }
  }
#ifdef NIER_PORTAL_PROFILE
  if (!(slot->calls++ % 600))
    debugPrintf("[visibility] slice=%u calls=%u accepted=%u hits=%u checks=%u disabled=%u\n",
                job->slice, slot->calls, slot->accepted, slot->hits, slot->validations, cache->disabled);
#endif
  __atomic_store_n(&slot->busy, 0, __ATOMIC_RELEASE);
  return result;
}

int rd_install_portal_cache(uintptr_t ub) {
  rd_image image;
  if (rd_image_from_module(&unity_mod, &image) || image.vaddr ||
      image.nwords * 4 != RD_UNITY_TEXT_SIZE || unity_mod.load_size <= 0x123db38)
    return 0;
  uintptr_t entry = ub + RD_UNITY_VALUE(0x7dfc7c, 0x7e1b88);
  uintptr_t caller = ub + RD_UNITY_VALUE(0xa2ac48, 0xa2b1b4);
  uintptr_t target = ub + RD_UNITY_VALUE(0xa26ff8, 0xa27564);
  uintptr_t call = caller + 0x2fc;
  uintptr_t stub = ub + 0x11e7d20;
  uint32_t redirect = rd_a64_bl(call, stub + 32);
  if (crc32(0, (const void *)entry, 0xc0) != RD_UNITY_VALUE(0xb3e13940, 0x1827c470) ||
      crc32(0, (const void *)(ub + RD_UNITY_VALUE(0x7dee08, 0x7e0d14)), 0x4c) !=
          RD_UNITY_VALUE(0xb8fc1223, 0x545a439b) ||
      crc32(0, (const void *)(ub + RD_UNITY_VALUE(0x7dffc4, 0x7e1ed0)), 0x80) !=
          RD_UNITY_VALUE(0xbba5d523, 0x90ec959b) ||
      crc32(0, (const void *)caller, 0x3f8) != RD_UNITY_VALUE(0xe9ee5238, 0x354a0519) ||
      crc32(0, (const void *)target, 0xc4) != RD_UNITY_VALUE(0x31d17b8b, 0xfb066dd6) ||
      !redirect || *(const uint32_t *)call != rd_a64_bl(call, target)) return 0;

  /* Both region builds begin with four stack saves, safe to relocate.
   * Install the inner call first. It forwards unconditionally until a
   * verified outer call has published the thread's view. */
  uint32_t code[4], trampolines[12];
  for (int i = 0; i < 12; ++i)
    if (((const uint32_t *)stub)[i]) return 0;
  memcpy(trampolines, (const void *)entry, 16);
  rd_a64_abs_jump(trampolines + 4, entry + 16);
  rd_a64_abs_jump(trampolines + 8, (uintptr_t)raster_view);
  rd_a64_abs_jump(code, (uintptr_t)query_view);
  query = (QueryFn)stub;
  raster = (RasterFn)target;
  if (so_patch_code((void *)stub, trampolines, sizeof trampolines) ||
      so_patch_code((void *)call, &redirect, sizeof redirect)) return 0;
  return !so_patch_code((void *)entry, code, sizeof code);
}
#endif
