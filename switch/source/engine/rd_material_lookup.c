/* Material property lookup during render submission on this Unity build.
 * The two hot calls search the same ranges many times per draw. Compare
 * sixteen keys at a time and resolve a matching group in original order.
 * Unknown builds, call sites and encoded property IDs use Unity's search. */
#include <arm_neon.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <zlib.h>
#include "rd_a64.h"
#include "rd_material_packets.h"
#include "rd_modimage.h"
#include "rd_unity_build.h"
#include "util.h"
extern so_module unity_mod;

typedef struct {
  const uint8_t *data;
  uint32_t offset;
  uint32_t count;
  uint32_t source;
} Value;
typedef Value (*Lookup)(const Props *, const Props *, uint32_t);
static Lookup engine[2];
static const uint8_t *volatile *missing;
static const uint8_t *zero;

static inline __attribute__((always_inline)) int index_for(const Props *p, const int k, uint32_t id,
                                                           int source) {
  if (!p->length) return -1;
  int i = p->ranges[k], end = p->ranges[k + 1];
  const uint32_t *q = p->keys;
#ifdef NIER_EMU
  /* Unity's material dictionaries have unique keys within a type.
   * Draws sharing a shader often put that key at the same index. The
   * hint may be stale or collide, so validate both bounds and the live
   * ID. Never retain the source, data pointer or value across draws. */
  /* Only the hint is shared. A concurrent writer may replace it at
   * any time. Every read still checks the caller's live property table. */
  static uint16_t last[4][1024];
  uint16_t *hint = &last[source * 2 + k - 4][id & 1023];
  int candidate = __atomic_load_n(hint, __ATOMIC_RELAXED);
  if (candidate >= i && candidate < end && q[candidate] == id) return candidate;
#else
  (void)source;
#endif
  uint32x4_t test = vdupq_n_u32(id);
  for (; i + 16 <= end; i += 16) {
    uint32x4_t a = vceqq_u32(test, vld1q_u32(q + i)), b = vceqq_u32(test, vld1q_u32(q + i + 4));
    uint32x4_t c = vceqq_u32(test, vld1q_u32(q + i + 8)), d = vceqq_u32(test, vld1q_u32(q + i + 12));
    uint64x2_t r = vreinterpretq_u64_u32(vorrq_u32(vorrq_u32(a, b), vorrq_u32(c, d)));
    if (vgetq_lane_u64(r, 0) | vgetq_lane_u64(r, 1)) break;
  }
#ifdef NIER_EMU
  /* Negative lookups often end twelve entries past a 16-key block.
   * Only fall through to the scalar walk if a possible match remains. */
  for (; i + 4 <= end; i += 4) {
    uint64x2_t r = vreinterpretq_u64_u32(vceqq_u32(test, vld1q_u32(q + i)));
    if (vgetq_lane_u64(r, 0) | vgetq_lane_u64(r, 1)) break;
  }
#endif
  for (; i < end; i++)
    if (q[i] == id) {
#ifdef NIER_EMU
      __atomic_store_n(hint, (uint16_t)i, __ATOMIC_RELAXED);
#endif
      return i;
    }
  return -1;
}
static inline __attribute__((always_inline)) Value query(const Props *a, const Props *b, uint32_t id,
                                                         int kind) {
  if (id >> 30) return engine[kind](a, b, id);
  int i = index_for(a, kind + 4, id, 0);
  unsigned from = 0;
  if (i < 0) {
    from = 1;
    i = index_for(b, kind + 4, id, 1);
  }
  Value val;
  if (i < 0)
    val = (Value){kind ? *missing : zero, 0xffffffff, 1, 4};
  else {
    const Props *p = from ? b : a;
    uint32_t e = p->entries[i], base = e & 0xfffff;
    val = (Value){p->bytes + base, base, (e >> 20) & 1023, from};
  }
  return val;
}
static Value query0(const Props *a, const Props *b, uint32_t id) { return query(a, b, id, 0); }
static Value query1(const Props *a, const Props *b, uint32_t id) { return query(a, b, id, 1); }

#ifdef NIER_EMU
/* Unity packs scalar, vector and matrix arrays for the render thread.
 * The common path has a reserved buffer and no tracking side table.
 * Fuse lookup, header and payload into one pass. The published size
 * changes only on success. If the buffer must grow or tracking is active,
 * the engine writes the whole packet starting at the unchanged size. */
#include <stddef.h>
typedef void (*WritePacket)(Parameter **, unsigned, unsigned, unsigned, Packet *, const Sources *);
static WritePacket original;
static Lookup matrix;
/* The verified player queries the calling thread's built-ins twice per
 * encoded property. A single packet is written synchronously in the same
 * context. Resolve its base once, and read the current sizes and contents
 * every time. Do not retain any address across packets. */
static const uint8_t *(*builtin_base)(void);
static const uint8_t *const *builtin_types;

static inline __attribute__((always_inline)) Value builtin(const uint8_t *base, uint32_t id) {
  unsigned slot = id & 0x3fffffffu;
  unsigned kind = id >> 30;
  const uint8_t *data;
  if (kind == 3) {
    data = base + 0x1a60 + slot * 24u;
    return (Value){data, slot, 1, 2};
  }
  const uint16_t *sizes;
  memcpy(&sizes, *builtin_types + (kind == 1 ? 96 : 160), sizeof sizes);
  data = kind == 1 ? base + 0xd90 + slot * 16u : base + 0x1520 + slot * 64u;
  return (Value){data, slot, sizes[slot], 2};
}
_Static_assert(sizeof(Parameter) == 20 && offsetof(Packet, size) == 16 &&
                   offsetof(Packet, capacity) == 24 && offsetof(Sources, track) == 16,
               "Unexpected shader parameter layout");

/* Unity's per-draw vector packet. Validate all IDs, array lengths and the
 * current thread's available values before choosing the fixed layout. */
static int nx_light_vectors(const Parameter *key, uint8_t *dst) {
  static const _Alignas(16)
      uint8_t slots[15] = {74, 73, 72, 71, 70, 69, 68, 67, 66, 100, 47, 116, 115, 37, 64};
  unsigned changed = 0;
#pragma GCC unroll 15
  for (int i = 0; i < 15; ++i) {
    changed |= key[i].id ^ (UINT32_C(0x40000000) + slots[i]);
    changed |= key[i].count ^ (i == 11 ? 2u : 0u);
  }
  if (changed) return 0;
  const uint8_t *base = builtin_base();
  if (!base || !*builtin_types) return 0;
  const uint16_t *sizes;
  memcpy(&sizes, *builtin_types + 96, sizeof sizes);
  if (!sizes) return 0;
  unsigned short_value = 0;
#pragma GCC unroll 15
  for (int i = 0; i < 15; ++i) short_value |= sizes[slots[i]] < (1u + (i == 11));
  if (short_value) return 0;
  const uint8_t *vectors = base + 0xd90;
#pragma GCC unroll 15
  for (int i = 0; i < 15; ++i) {
    uint32_t header = i | ((1u + (i == 11)) << 16);
    size_t at = i * 20 + (i > 11 ? 16 : 0);
    memcpy(dst + at, &header, 4);
    memcpy(dst + at + 4, vectors + slots[i] * 16, i == 11 ? 32 : 16);
  }
  uint32_t term = 0xffff;
  memcpy(dst + 316, &term, 4);
  return 1;
}

static void write_packet(Parameter **params, unsigned scalars, unsigned vectors, unsigned matrices,
                         Packet *dest, const Sources *src) {
  if (src->track || scalars > 64 || vectors > 64 || matrices > 16 || !dest->data) goto fallback;
  const size_t count = scalars + vectors + matrices;
  const Parameter *key = *params;
  const size_t room = dest->capacity >> 1, start = dest->size;
  if (start > room || room - start < 4) goto fallback;
  uint8_t *data = dest->data + start;
  size_t budget = room - start;
  if (!scalars && vectors == 15 && !matrices && budget >= 320 && nx_light_vectors(key, data)) {
    dest->size = start + 320;
    return;
  }
  if (!count) {
    uint32_t term = 0xffff;
    memcpy(data, &term, sizeof term);
    dest->size = start + 4;
    return;
  }
  if (!scalars && !vectors && matrices == 1 && budget >= 72 &&
      key->id == 0x80000003u && !key->count) {
    const uint8_t *base = builtin_base();
    if (base && *builtin_types) {
      Value v = builtin(base, key->id);
      if (v.count) {
        uint32_t h = 0x10000, term = 0xffff;
        memcpy(data, &h, 4);
        memcpy(data + 4, v.data, 64);
        memcpy(data + 68, &term, 4);
        dest->size = start + 72;
        return;
      }
    }
  }
  if (!matrices && ((scalars == 7 && vectors == 4) || (scalars == 8 && vectors == 5))) {
    unsigned total = 8 * scalars + 20 * vectors + 4;
    if (budget >= total && (scalars == 7 ? nx_opaque(key, src->a, data, 0) : nx_opaque(key, src->a, data, 1))) {
      dest->size = start + total;
      return;
    }
  }
  if (!matrices && scalars == 4 && vectors == 1 && budget >= 56 && nx_global_floats(key, src, data)) {
    dest->size = start + 56;
    return;
  }
  if (!scalars && matrices == 1 && (vectors == 13 || vectors == 14)) {
    /* Four light arrays each have 15 more elements than a single vector. */
    size_t total = 20 * vectors + 4 * 15 * 16 + 72;
    if (budget >= total && nx_light_lists(key, src, vectors == 14, data, builtin_base, builtin_types)) {
      dest->size = start + total;
      return;
    }
  }
  uint8_t *dst = data;
  const uint8_t *builtins = NULL;
  for (size_t i = 0; i < count; i++) {
    unsigned elements = key[i].count ? key[i].count : 1;
    if (elements > 65535) goto fallback;
    unsigned shift = i < scalars ? 2 : i < scalars + vectors ? 4 : 6;
    size_t length = elements << shift;
    if (budget < 8 + length) goto fallback;
    budget -= 4 + length;
    uint32_t id = key[i].id, header = (uint32_t)i | (elements << 16);
    Value v;
    if ((id >> 30) && (id & 0x3fffffffu) < 256u) {
      if (!builtins) {
        builtins = builtin_base();
        if (!builtins || !*builtin_types) goto fallback;
      }
      v = builtin(builtins, id);
    } else if (i < scalars)
      v = query(src->a, src->b, id, 0);
    else if (i < scalars + vectors)
      v = query(src->a, src->b, id, 1);
    else
      v = matrix(src->a, src->b, id);
    memcpy(dst, &header, 4);
    dst += 4;
    unsigned avail = (uint16_t)v.count;
    unsigned n = (avail < elements ? avail : elements) << shift;
    if (n == 4)
      memcpy(dst, v.data, 4);
    else if (n == 16)
      memcpy(dst, v.data, 16);
    else if (n == 64)
      memcpy(dst, v.data, 64);
    else if (n)
      memcpy(dst, v.data, n);
    if (n < length) memset(dst + n, 0, length - n);
    dst += length;
  }
  uint32_t term = 0xffff;
  memcpy(dst, &term, 4);
  dest->size = start + (size_t)(dst - data) + 4;
  return;
fallback:
  original(params, scalars, vectors, matrices, dest, src);
}
static void nx_pack_setup(uintptr_t ub) {
  const uint64_t pad = 0x11e7ce0, site[] = {RD_UNITY_VALUE(0x5f1394, 0x5f2458), RD_UNITY_VALUE(0x5f13c4, 0x5f2488)};
  uint32_t code[4], branch[2];
  original = (WritePacket)(ub + RD_UNITY_VALUE(0x5f1798, 0x5f285c));
  matrix = (Lookup)(ub + RD_UNITY_VALUE(0x35cd88, 0x35ee4c));
  builtin_base = (const uint8_t *(*)(void))(ub + RD_UNITY_VALUE(0x5e9dc8, 0x5eae8c));
  builtin_types = (const uint8_t *const *)(ub + 0x12cd2b0);
  if (unity_mod.load_size <= 0x12d1844 ||
      crc32(0, (void *)builtin_base, 24) != RD_UNITY_VALUE(0x6b9b759a, 0x384c6c90) ||
      crc32(0, (void *)(ub + RD_UNITY_VALUE(0x5d07b8, 0x5d187c)), 40) != RD_UNITY_VALUE(0xf01270d0, 0x1ac9fb50) ||
      crc32(0, (void *)(ub + RD_UNITY_VALUE(0x5f1798, 0x5f285c)), 0x40c) != RD_UNITY_VALUE(0x78bf16a3, 0x62c9d491) ||
      crc32(0, (void *)(ub + RD_UNITY_VALUE(0x5f44b8, 0x5f557c)), 0x33c) != RD_UNITY_VALUE(0x7691ba0f, 0xc8cb36c0) ||
      crc32(0, (void *)(ub + RD_UNITY_VALUE(0x35cd88, 0x35ee4c)), 476) != RD_UNITY_VALUE(0xa14b9f2f, 0x35ec817b) ||
      crc32(0, (void *)(ub + RD_UNITY_VALUE(0x5f1310, 0x5f23d4)), 0xb8) != RD_UNITY_VALUE(0xf64058da, 0x2335c11b))
    return;
  for (int i = 0; i < 4; i++)
    if (((uint32_t *)(ub + pad))[i]) return;
  rd_a64_abs_jump(code, (uintptr_t)write_packet);
  for (int i = 0; i < 2; i++) {
    branch[i] = rd_a64_bl(site[i], pad);
    if (!branch[i] || *(uint32_t *)(ub + site[i]) != rd_a64_bl(site[i], RD_UNITY_VALUE(0x5f1798, 0x5f285c))) return;
  }
  if (so_patch_code((void *)(ub + pad), code, 16)) return;
  for (int i = 0; i < 2; i++)
    if (so_patch_code((void *)(ub + site[i]), branch + i, 4)) return;
  debugPrintf("[gfx] shader parameter packing active\n");
}
#endif

int rd_install_material_lookup(uintptr_t ub);
int rd_install_material_lookup(uintptr_t ub) {
  rd_image image;
  if (rd_image_from_module(&unity_mod, &image) || image.vaddr || image.nwords * 4 != RD_UNITY_TEXT_SIZE ||
      unity_mod.load_size <= 0x123db38)
    return 0;
  uint64_t dest[2] = {RD_UNITY_VALUE(0x35c9d0, 0x35ea94), RD_UNITY_VALUE(0x35cbac, 0x35ec70)}, calls[2] = {RD_UNITY_VALUE(0x5f44f4, 0x5f55b8), RD_UNITY_VALUE(0x5f4608, 0x5f56cc)};
  uint32_t sig[2] = {RD_UNITY_VALUE(0xdea6a25f, 0x0f2447a4), RD_UNITY_VALUE(0x524c384c, 0x692119e8)};
  uint64_t pad = 0x11e7cc0;
  uint32_t code[8], bl[2];
  missing = (const uint8_t **)(ub + 0x123db30);
  zero = (const uint8_t *)(ub + RD_UNITY_VALUE(0xecbdb0, 0xecc330));
  for (int i = 0; i < 8; i++)
    if (((uint32_t *)(ub + pad))[i]) return 0;
  for (int i = 0; i < 2; i++) {
    engine[i] = (Lookup)(ub + dest[i]);
    if (crc32(0, (void *)engine[i], 476) != sig[i] ||
        *(uint32_t *)(ub + calls[i]) != rd_a64_bl(calls[i], dest[i]))
      return 0;
    bl[i] = rd_a64_bl(calls[i], pad + i * 16);
    rd_a64_abs_jump(code + i * 4, (uintptr_t)(i ? query1 : query0));
    if (!bl[i]) return 0;
  }
#ifdef NIER_EMU
  /* Fingerprint the original property calls before patching them below. */
  nx_pack_setup(ub);
#endif
  if (so_patch_code((void *)(ub + pad), code, sizeof code)) return 0;
  for (int i = 0; i < 2; i++)
    if (so_patch_code((void *)(ub + calls[i]), bl + i, 4)) return 0;
  return 1;
}
