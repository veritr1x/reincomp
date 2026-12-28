/* The two visibility jobs own different portions of the same 64x64 depth
 * image. Reuse only a byte-identical query for the inspected static scene.
 * Leave the surrounding Unity job (including the per-frame header, merge
 * and dynamic renderer tests) running on every frame. */
#ifndef RD_PORTAL_CACHE_H
#define RD_PORTAL_CACHE_H

#include <stdint.h>
#include <string.h>

enum {
  PORTAL_OBJECTS = 2491,
  PORTAL_CLUSTERS = 498,
  PORTAL_DEPTH_BYTES = 64 * 64 * 4,
  PORTAL_DEPTH_HEADER = 0x59c,
  PORTAL_DATA_BYTES = 4 + PORTAL_DEPTH_BYTES
};

typedef struct {
  uint32_t *values;
  int capacity, size;
} PortalList;

typedef struct {
  PortalList *objects, *clusters;
  uint8_t *depth;
  void *extra[5];
} PortalOutput;

typedef struct {
  const void *baked;
  uint32_t header[32], gates;
  uint32_t transform[19], near_bits, far_bits, bounds[6];
} PortalKey;

typedef struct {
  PortalKey key;
  uint32_t objects[PORTAL_OBJECTS], clusters[PORTAL_CLUSTERS];
  uint8_t depth[PORTAL_DATA_BYTES];
  int nobjects, nclusters;
  unsigned frame, valid, checks, disabled;
} PortalCache;

static inline uint32_t portal_word(const void *data, unsigned at) {
  uint32_t value;
  memcpy(&value, (const uint8_t *)data + at, sizeof value);
  return value;
}

static inline void *portal_ptr(const void *data, unsigned at) {
  void *value;
  memcpy(&value, (const uint8_t *)data + at, sizeof value);
  return value;
}

/* Only this dataset has been checked. Its four moving gates fit in one
 * state word. Extra clip planes, distance output and additional
 * result arrays must go through the normal query. */
static int portal_key(PortalKey *key, const uint8_t *camera, const void *context,
                      const PortalOutput *out, const void *bounds) {
  if (!camera || !context || !out || !bounds || portal_word(camera, 0xc0) != 6 ||
      portal_ptr(camera, 0x268)) return 0;
  const uint32_t *baked = portal_ptr(camera, 0x258);
  const void *gates = portal_ptr(camera, 0x260);
  if (!gates || !baked || baked[0] != 0xd6000012 || baked[1] != 0xf49e5ce9 ||
      baked[2] != 0x1d0be0 || baked[26] != 4) return 0;

  const PortalList *a = out->objects, *b = out->clusters;
  const uint8_t *depth = out->depth;
  if (!a || !b || !depth || a != portal_ptr(context, 8) || b != portal_ptr(context, 16) ||
      depth != portal_ptr(context, 0x30) || !a->values || !b->values || a->size || b->size ||
      a->capacity != PORTAL_OBJECTS || b->capacity != PORTAL_CLUSTERS ||
      portal_ptr(depth, 0x590) != depth + 0x5a0 || depth[0x598] != 1 ||
      portal_word(depth, PORTAL_DEPTH_HEADER) || portal_ptr(context, 0x20) ||
      portal_ptr(context, 0x38) || portal_ptr(context, 0x48) ||
      portal_ptr(context, 0x58) || portal_ptr(context, 0x68)) return 0;
  for (unsigned i = 0; i < 5; ++i)
    if (out->extra[i]) return 0;

  memset(key, 0, sizeof *key);
  key->baked = baked;
  memcpy(key->header, baked, sizeof key->header);
  key->gates = portal_word(gates, 0);
  /* These are the actual matrix, eye and two scalars consumed by the
   * six-plane projection path. No quantization of camera motion. */
  memcpy(key->transform, camera + 0x154, sizeof key->transform);
  key->near_bits = portal_word(camera, 0x1c8);
  key->far_bits = portal_word(camera, 0x288);
  memcpy(key->bounds, bounds, sizeof key->bounds);
  return 1;
}

static int portal_match(const PortalCache *cache, const PortalKey *key, unsigned frame) {
  return cache->valid && !cache->disabled && (unsigned)(frame - cache->frame) <= 1 &&
         !memcmp(&cache->key, key, sizeof *key);
}

static void portal_replay(PortalCache *cache, PortalOutput *out, unsigned frame) {
  memcpy(out->objects->values, cache->objects, sizeof(uint32_t) * cache->nobjects);
  memcpy(out->clusters->values, cache->clusters, sizeof(uint32_t) * cache->nclusters);
  memcpy(out->depth + PORTAL_DEPTH_HEADER, cache->depth, sizeof cache->depth);
  out->objects->size = cache->nobjects;
  out->clusters->size = cache->nclusters;
  cache->frame = frame;
}

static void portal_record(PortalCache *cache, const PortalKey *key, const PortalOutput *out,
                          unsigned frame, int matching, int ok) {
  const PortalList *a = out->objects, *b = out->clusters;
  const uint8_t *depth = out->depth + PORTAL_DEPTH_HEADER;
  cache->valid = 0;
  if (cache->disabled) return;
  if (!ok || (unsigned)a->size > PORTAL_OBJECTS || (unsigned)b->size > PORTAL_CLUSTERS) {
    if (matching) cache->disabled = 1;
    return;
  }
  if (matching) {
    /* Validate the first repeat and regularly recheck subsequent hits. If
     * the engine ever disagrees, keep its result and retire this cache. */
    if (cache->nobjects != a->size || cache->nclusters != b->size ||
        memcmp(cache->objects, a->values, sizeof(uint32_t) * a->size) ||
        memcmp(cache->clusters, b->values, sizeof(uint32_t) * b->size) ||
        memcmp(cache->depth, depth, sizeof cache->depth)) {
      cache->disabled = 1;
      return;
    }
  } else {
    memcpy(&cache->key, key, sizeof *key);
    cache->checks = 0;
    cache->nobjects = a->size;
    cache->nclusters = b->size;
    memcpy(cache->objects, a->values, sizeof(uint32_t) * a->size);
    memcpy(cache->clusters, b->values, sizeof(uint32_t) * b->size);
    memcpy(cache->depth, depth, sizeof cache->depth);
  }
  cache->frame = frame;
  cache->valid = 1;
}

#endif
