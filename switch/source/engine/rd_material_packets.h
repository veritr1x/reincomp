/* Fixed shader parameter layouts in the two supported Unity players.
 * Keep the engine's property IDs, element counts and property precedence.
 * A failed layout check leaves the caller's published packet size unchanged. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
  int32_t ranges[12];
  const uint32_t *keys;
  uint64_t reserved38;
  uint64_t length;
  uint64_t reserved48;
  const uint32_t *entries;
  uint64_t reserved58[3];
  const uint8_t *bytes;
} Props;

#ifdef NIER_EMU
typedef struct {
  uint32_t id, unused, count, reserved[2];
} Parameter;
typedef struct {
  uint8_t *data;
  size_t pad, size, capacity;
} Packet;
typedef struct {
  const Props *a, *b;
  void *track;
  size_t base;
} Sources;

_Static_assert(offsetof(Props, keys) == 0x30 && offsetof(Props, length) == 0x40 &&
               offsetof(Props, entries) == 0x50 && offsetof(Props, bytes) == 0x70,
               "Unexpected property table layout");

/* Load unaligned groups of IDs. GCC emits NEON comparisons on Switch. */
typedef uint32_t PropertyIDs __attribute__((vector_size(16)));

static inline PropertyIDs four_keys(const uint32_t *p) {
  PropertyIDs v;
  memcpy(&v, p, sizeof v);
  return v;
}

static inline int any_key(PropertyIDs v) {
  uint64_t bits[2];
  memcpy(bits, &v, sizeof bits);
  return (bits[0] | bits[1]) != 0;
}

/* The two common opaque materials use the same property order in both
 * regions. The live ID and length for every element must match. A different
 * layout, array or global value takes the normal lookup path. */
static inline __attribute__((always_inline)) int nx_opaque(const Parameter *key, const Props *p,
                                                          uint8_t *dst, unsigned extra) {
  static const uint8_t simple[] = {51, 27, 26, 19, 15, 12, 0, 101, 93, 92, 89};
  static const uint8_t extended[] = {51, 27, 26, 19, 16, 15, 12, 0, 101, 94, 93, 92, 89};
  if (!p->length || p->ranges[4] != 0 || p->ranges[5] <= 51 || p->ranges[5] > 89 ||
      p->ranges[6] <= 101) return 0;
  const uint8_t *positions = extra ? extended : simple;
  unsigned floats = 7 + extra, total = 11 + 2 * extra;
  unsigned mismatch = 0;
#pragma GCC unroll 13
  for (unsigned i = 0; i < total; ++i) {
    uint32_t id = key[i].id;
    mismatch |= (id >> 30) | key[i].count | (id ^ p->keys[positions[i]]);
    mismatch |= !(p->entries[positions[i]] & 0x3ff00000u);
  }
  if (mismatch) return 0;
#pragma GCC unroll 13
  for (unsigned i = 0; i < total; ++i) {
    const uint8_t *value = p->bytes + (p->entries[positions[i]] & 0xfffffu);
    uint32_t h = i | 0x10000;
    size_t at = i * 8 + (i > floats ? (i - floats) * 12 : 0);
    memcpy(dst + at, &h, 4);
    memcpy(dst + at + 4, value, i < floats ? 4 : 16);
  }
  uint32_t term = 0xffff;
  memcpy(dst + floats * 8 + (total - floats) * 20, &term, 4);
  return 1;
}

/* Four consecutive floats and a vector from the global property table.
 * A material override always wins. Check the four scalar IDs together,
 * then verify every candidate index and length before reading its value. */
static int nx_global_floats(const Parameter *key, const Sources *src, uint8_t *dst) {
  const Props *a = src->a, *b = src->b;
  if (!a->length || !b->length ||
      b->ranges[4] != 0 || b->ranges[5] != 7 || b->ranges[6] <= 62) return 0;
  const unsigned id = key[4].id;
  if (id > 0x3ffffffbu || key[4].count) return 0;
  unsigned changed = 0;
#pragma GCC unroll 4
  for (unsigned i = 0; i < 4; ++i) {
    changed |= (id + 4 - i) ^ key[i].id;
    changed |= (id + 4 - i) ^ b->keys[6 - i];
    changed |= key[i].count;
  }
  changed |= b->keys[62] ^ id;
  if (changed) return 0;
  /* If any of [id+1,id+4] is present, use the normal path. */
  int j = a->ranges[4], end = a->ranges[5];
  PropertyIDs match = {0};
  for (; j + 4 <= end; j += 4)
    match |= (PropertyIDs)((four_keys(a->keys + j) - (id + 1)) < 4u);
  for (; j < end; ++j) if (a->keys[j] - id - 1 < 4) return 0;
  end = a->ranges[6];
  for (; j + 4 <= end; j += 4)
    match |= (PropertyIDs)(four_keys(a->keys + j) == id);
  if (any_key(match)) return 0;
  for (; j < end; ++j) if (a->keys[j] == id) return 0;
#pragma GCC unroll 5
  for (unsigned i = 0; i < 5; ++i) {
    uint32_t entry = b->entries[i == 4 ? 62 : 6 - i];
    if (!(entry & 0x3ff00000u)) return 0;
    uint32_t header = i | 0x10000;
    memcpy(dst + 8 * i, &header, 4);
    memcpy(dst + 8 * i + 4, b->bytes + (entry & 0xfffff), i == 4 ? 16 : 4);
  }
  uint32_t term = 0xffff;
  memcpy(dst + 52, &term, 4);
  return 1;
}

/* The engine's light lists contain four arrays of sixteen vectors.
 * Fetch the current global values in blocks only when no material
 * overrides any of these uniforms, and all advertised lengths fit. */
static int nx_light_lists(
    const Parameter *key, const Sources *src, unsigned extra, uint8_t *dst,
    const uint8_t *(*builtin_base)(void), const uint8_t *const *builtin_types) {
  const Props *a = src->a, *b = src->b;
  if (!a->length || !b->length || b->ranges[5] > 24 || b->ranges[6] <= 68) return 0;
  static const unsigned slots[4] = {36, 75, 38, 89};
  unsigned changed = 0;
#pragma GCC unroll 4
  for (unsigned i = 0; i < 4; ++i) {
    changed |= key[i].id ^ (0x40000000u | slots[i]);
    changed |= key[i].count;
  }
  if (extra) changed |= (key[4].id ^ 0x174u) | (b->keys[26] ^ 0x174u) | key[4].count;
#pragma GCC unroll 7
  for (unsigned i = 0; i < 7; ++i) {
    changed |= key[4 + extra + i].id ^ (0x16bu + i);
    changed |= key[4 + extra + i].count ^ (i >= 3 ? 16u : 0u);
    changed |= b->keys[39 + i] ^ (0x16bu + i);
  }
  unsigned tail = extra ? 13 : 11, vector = 12;
  unsigned tail_id = extra ? 0xf3u : 0x177u, index = extra ? 68 : 24;
  changed |= (key[tail].id ^ tail_id) | key[tail].count | (b->keys[index] ^ tail_id);
  changed |= (key[vector].id ^ 0x40000058u) | key[vector].count;
  changed |= (key[13 + extra].id ^ 0x80000003u) | key[13 + extra].count;
  if (changed) return 0;

  int j = a->ranges[5], end = a->ranges[6];
  PropertyIDs match = {0};
  for (; j + 4 <= end; j += 4) {
    PropertyIDs ids = four_keys(a->keys + j);
    match |= (PropertyIDs)((ids - 0x16bu) < 7u);
    match |= (PropertyIDs)(ids == tail_id);
    if (extra) match |= (PropertyIDs)(ids == 0x174u);
  }
  if (any_key(match)) return 0;
  for (; j < end; ++j) {
    unsigned id = a->keys[j];
    if (id - 0x16bu < 7 || id == tail_id || (extra && id == 0x174u)) return 0;
  }
  const uint8_t *base = builtin_base();
  if (!base || !*builtin_types) return 0;
  const uint16_t *lengths, *matrices;
  memcpy(&lengths, *builtin_types + 96, sizeof lengths);
  memcpy(&matrices, *builtin_types + 160, sizeof matrices);
  if (!lengths || !matrices || !matrices[3] || !lengths[88]) return 0;
  const uint8_t *values = base + 0xd90;
#pragma GCC unroll 4
  for (unsigned i = 0; i < 4; ++i) {
    if (!lengths[slots[i]]) return 0;
    uint32_t header = i | 0x10000;
    memcpy(dst + 20 * i, &header, 4);
    memcpy(dst + 20 * i + 4, values + slots[i] * 16, 16);
  }
  dst += 80;
#pragma GCC unroll 10
  for (unsigned i = 4; i < 13 + extra; ++i) {
    const uint8_t *data;
    unsigned n = 1;
    if (i == 12) {
      data = values + 88 * 16;
    } else {
      unsigned pos = i == tail ? index : i == 4 && extra ? 26 : i + 35 - extra;
      if (i >= 7 + extra && i < 11 + extra) n = 16;
      uint32_t entry = b->entries[pos];
      if (((entry >> 20) & 1023) < n) return 0;
      data = b->bytes + (entry & 0xfffff);
    }
    uint32_t header = i | (n << 16);
    memcpy(dst, &header, 4);
    memcpy(dst + 4, data, n * 16);
    dst += 4 + n * 16;
  }
  uint32_t mat = (13u + extra) | 0x10000u, term = 0xffff;
  memcpy(dst, &mat, 4);
  memcpy(dst + 4, base + 0x1520 + 3 * 64, 64);
  memcpy(dst + 68, &term, 4);
  return 1;
}

#endif
