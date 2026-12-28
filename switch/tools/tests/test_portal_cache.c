/* cc -std=c11 -O2 -Wall -Wextra -Werror test_portal_cache.c */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "../../source/engine/rd_portal_cache.h"

static void pointer(uint8_t *bytes, size_t offset, const void *p) {
  memcpy(bytes + offset, &p, sizeof p);
}

int main(void) {
  uint32_t baked[32] = {0xd6000012, 0xf49e5ce9, 0x1d0be0, [26] = 4};
  uint32_t gates = 0xfffffff4u, bounds[6] = {0};
  uint8_t camera[0x28c] = {[0xc0] = 6}, context[0x70] = {0};
  uint8_t image[0x5a0 + PORTAL_DEPTH_BYTES] = {[0x598] = 1};
  uint32_t objects[PORTAL_OBJECTS] = {12, 42}, clusters[PORTAL_CLUSTERS] = {7};
  PortalList a = {objects, PORTAL_OBJECTS, 0}, b = {clusters, PORTAL_CLUSTERS, 0};
  PortalOutput out = {&a, &b, image, {NULL}};
  pointer(camera, 0x258, baked);
  pointer(camera, 0x260, &gates);
  pointer(context, 8, &a);
  pointer(context, 16, &b);
  pointer(context, 0x30, image);
  pointer(image, 0x590, image + 0x5a0);

  PortalCache cache = {0};
  PortalKey first, next;
  assert(portal_key(&first, camera, context, &out, bounds));
  assert(!portal_match(&cache, &first, 7));
#define REQUIRE_REJECTION(change, restore) do { \
    change; assert(!portal_key(&next, camera, context, &out, bounds)); restore; \
    assert(portal_key(&next, camera, context, &out, bounds)); \
  } while (0)
  REQUIRE_REJECTION(baked[0]++, baked[0]--);
  REQUIRE_REJECTION(baked[1]++, baked[1]--);
  REQUIRE_REJECTION(baked[26] = 33, baked[26] = 4);
  REQUIRE_REJECTION(a.capacity--, a.capacity++);
  REQUIRE_REJECTION(b.capacity--, b.capacity++);
  REQUIRE_REJECTION(a.size = 1, a.size = 0);
  REQUIRE_REJECTION(b.size = -1, b.size = 0);
  REQUIRE_REJECTION(b.values = NULL, b.values = clusters);
  REQUIRE_REJECTION(camera[0xc0]++, camera[0xc0]--);
  REQUIRE_REJECTION(pointer(camera, 0x268, &gates), pointer(camera, 0x268, NULL));
  REQUIRE_REJECTION(pointer(camera, 0x260, NULL), pointer(camera, 0x260, &gates));
  REQUIRE_REJECTION(pointer(context, 8, &b), pointer(context, 8, &a));
  REQUIRE_REJECTION(pointer(context, 0x38, &a), pointer(context, 0x38, NULL));
  REQUIRE_REJECTION(out.extra[3] = &a, out.extra[3] = NULL);
  REQUIRE_REJECTION(image[0x598] = 0, image[0x598] = 1);
  REQUIRE_REJECTION(image[0x59c] = 1, image[0x59c] = 0);
  REQUIRE_REJECTION(pointer(image, 0x590, image), pointer(image, 0x590, image + 0x5a0));
#undef REQUIRE_REJECTION

  /* Simulate a successful engine pass, including the last depth pixel. */
  a.size = 2;
  b.size = 1;
  image[0x59c] = 0x23;
  image[sizeof image - 1] = 0x7a;
  portal_record(&cache, &first, &out, 7, 0, 1);
  assert(portal_match(&cache, &first, 8));
  assert(!portal_match(&cache, &first, 9));
  portal_record(&cache, &first, &out, 8, 1, 1);
  assert(portal_match(&cache, &first, 9));

  /* Never replace the depth image's live header, even when it changes. */
  a.size = b.size = 0;
  objects[1] = clusters[0] = 0;
  image[1] = 0x8d;
  memset(image + PORTAL_DEPTH_HEADER, 0, PORTAL_DATA_BYTES);
  portal_replay(&cache, &out, 9);
  assert(a.size == 2 && b.size == 1 && objects[1] == 42 && clusters[0] == 7);
  assert(image[1] == 0x8d && image[0x59c] == 0x23 && image[sizeof image - 1] == 0x7a);
  assert(portal_ptr(image, 0x590) == image + 0x5a0);
  a.size = b.size = 0;
  image[0x59c] = 0;
#define REQUIRE_MISS(word) do { \
    (word) ^= 1; assert(portal_key(&next, camera, context, &out, bounds)); \
    assert(!portal_match(&cache, &next, 10)); (word) ^= 1; \
  } while (0)
  REQUIRE_MISS(gates);
  REQUIRE_MISS(bounds[5]);
  REQUIRE_MISS(camera[0x154]);
  REQUIRE_MISS(camera[0x19f]);
  REQUIRE_MISS(camera[0x1c8]);
  REQUIRE_MISS(camera[0x288]);
  REQUIRE_MISS(baked[5]);
#undef REQUIRE_MISS
  assert(portal_key(&next, camera, context, &out, bounds));
  assert(portal_match(&cache, &next, 10));
  cache.frame = UINT_MAX;
  assert(portal_match(&cache, &first, 0));

  a.size = -1;
  portal_record(&cache, &first, &out, 0, 0, 1);
  assert(!cache.valid);
  a.size = 0;
  b.size = PORTAL_CLUSTERS + 1;
  portal_record(&cache, &first, &out, 0, 0, 1);
  assert(!cache.valid);
  b.size = 0;
  portal_record(&cache, &first, &out, 0, 0, 0);
  assert(!cache.valid);
  portal_record(&cache, &first, &out, 0, 0, 1);
  assert(portal_match(&cache, &first, 1));
  image[sizeof image - 1] ^= 1;
  portal_record(&cache, &first, &out, 1, 1, 1);
  assert(!cache.valid && cache.disabled);
  portal_record(&cache, &first, &out, 1, 0, 1);
  assert(!portal_match(&cache, &first, 2));
  puts("portal cache tests passed");
}
