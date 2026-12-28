/* gcc -std=gnu11 -O2 -Wall -Wextra -Werror test_material_packets.c */
#define NIER_EMU 1
#include "../../source/engine/rd_material_packets.h"
#include <assert.h>
#include <stdio.h>

enum { N = 128 };
typedef struct {
  Props p;
  uint32_t ids[N], entries[N];
  uint8_t bytes[N * 256];
} Dictionary;

static Dictionary material, globals;
static Sources inputs = {.a = &material.p, .b = &globals.p};
static unsigned char builtins[0x2000], metadata[176], output[1536], reference[1536];
static const uint8_t *types = metadata;
static uint16_t vector_counts[N], matrix_counts[N];

static const uint8_t *get_values(void) { return builtins; }

static void init_table(Dictionary *d, int scalars, int end, unsigned first) {
  d->p = (Props){.keys = d->ids, .entries = d->entries, .bytes = d->bytes, .length = end};
  d->p.ranges[5] = scalars;
  d->p.ranges[6] = end;
  for (unsigned i = 0; i < N; ++i) {
    d->ids[i] = first + i;
    d->entries[i] = (1u << 20) | (256u * i);
    for (unsigned j = 0; j < 256; ++j)
      d->bytes[256 * i + j] = (uint8_t)(13 * i + j + (first >> 12));
  }
}

/* Independent reference for groups with a full set of values. */
static void compare(const Parameter *keys, unsigned scalars, unsigned vectors, unsigned matrices) {
  uint8_t *dst = reference;
  for (unsigned i = 0; i < scalars + vectors + matrices; ++i) {
    uint32_t id = keys[i].id, n = keys[i].count ? keys[i].count : 1;
    uint32_t head = i | (n << 16);
    size_t bytes = n * (i < scalars ? 4 : i < scalars + vectors ? 16 : 64);
    const uint8_t *v = NULL;
    if ((id >> 30) == 1) v = builtins + 0xd90 + (id & 255) * 16;
    else if ((id >> 30) == 2) v = builtins + 0x1520 + (id & 255) * 64;
    else {
      int type = i < scalars ? 4 : 5;
      for (int source = 0; source < 2 && !v; ++source) {
        const Props *p = source ? inputs.b : inputs.a;
        for (int j = p->ranges[type]; j < p->ranges[type+1]; ++j)
          if (p->keys[j] == id) {
            v = p->bytes + (p->entries[j] & 0xfffff);
            break;
          }
      }
    }
    assert(v != NULL);
    memcpy(dst, &head, 4);
    memcpy(dst + 4, v, bytes);
    dst += 4 + bytes;
  }
  uint32_t end = 65535;
  memcpy(dst, &end, 4);
  size_t used = (size_t)(dst - reference) + 4;
  assert(used < sizeof output && !memcmp(output, reference, used));
  for (size_t i = used; i < sizeof output; ++i) assert(output[i] == 0xcd);
}

static void test_opaque(unsigned extra) {
  static const int layout[][13] = {{51,27,26,19,15,12,0,101,93,92,89},
                                   {51,27,26,19,16,15,12,0,101,94,93,92,89}};
  init_table(&material, 60, 126, 0x1000);
  Parameter key[13] = {0};
  unsigned count = 11 + 2 * extra;
  for (unsigned i = 0; i < count; ++i) key[i].id = material.ids[layout[extra][i]];
  memset(output, 0xcd, sizeof output);
  assert(nx_opaque(key, &material.p, output, extra));
  compare(key, 7 + extra, 4 + extra, 0);
  for (unsigned i = 0; i < count; ++i) {
    unsigned slot = layout[extra][i];
    key[i].count = 2;
    assert(!nx_opaque(key, &material.p, output, extra));
    key[i].count = 0;
    material.ids[slot] ^= 1;
    assert(!nx_opaque(key, &material.p, output, extra));
    material.ids[slot] ^= 1;
    material.entries[slot] ^= 1u << 20;
    assert(!nx_opaque(key, &material.p, output, extra));
    material.entries[slot] ^= 1u << 20;
  }
  material.p.ranges[6] = 101;
  assert(!nx_opaque(key, &material.p, output, extra));
}

static void test_globals(void) {
  const uint32_t id = 0x292;
  Parameter key[5] = {0};
  init_table(&material, 60, 126, 0x1000);
  init_table(&globals, 7, 121, 0x2000);
  for (int i = 0; i < 5; ++i)
    key[i].id = globals.ids[i == 4 ? 62 : 6 - i] = id + 4 - i;
  memset(output, 0xcd, sizeof output);
  assert(nx_global_floats(key, &inputs, output));
  compare(key, 4, 1, 0);
  for (int i = 0; i < 126; ++i) {
    uint32_t old = material.ids[i];
    material.ids[i] = i < 60 ? id + 1 + i % 4 : id;
    assert(!nx_global_floats(key, &inputs, output));
    material.ids[i] = old;
  }
  globals.entries[62] = 0;
  assert(!nx_global_floats(key, &inputs, output));
}

static void test_lights(unsigned extra) {
  static const unsigned slots[4] = {36,75,38,89};
  Parameter key[15] = {0};
  init_table(&material, 60, 126, 0x1000);
  init_table(&globals, 7, 121, 0x2000);
  for (unsigned i = 0; i < 4; ++i) key[i].id = 0x40000000u | slots[i];
  if (extra) key[4].id = globals.ids[26] = 0x174;
  for (unsigned i = 0; i < 7; ++i) {
    key[i+4+extra].id = globals.ids[39+i] = 0x16b + i;
    if (i >= 3) {
      key[i+4+extra].count = 16;
      globals.entries[39+i] += 15u << 20;
    }
  }
  key[12].id = 0x40000058u;
  key[extra ? 13 : 11].id = globals.ids[extra ? 68 : 24] = extra ? 0xf3 : 0x177;
  key[13+extra].id = 0x80000003u;
  memset(output, 0xcd, sizeof output);
  assert(nx_light_lists(key, &inputs, extra, output, get_values, &types));
  compare(key, 0, 13 + extra, 1);
  for (int i = 60; i < 126; ++i) {
    uint32_t old = material.ids[i];
    material.ids[i] = 0x16b + i % 7;
    assert(!nx_light_lists(key, &inputs, extra, output, get_values, &types));
    material.ids[i] = extra ? 0x174 : 0x177;
    assert(!nx_light_lists(key, &inputs, extra, output, get_values, &types));
    material.ids[i] = old;
  }
  matrix_counts[3] = 0;
  assert(!nx_light_lists(key, &inputs, extra, output, get_values, &types));
  matrix_counts[3] = 1;
  vector_counts[88] = 0;
  assert(!nx_light_lists(key, &inputs, extra, output, get_values, &types));
  vector_counts[88] = 1;
  globals.entries[45] -= 1u << 20;
  assert(!nx_light_lists(key, &inputs, extra, output, get_values, &types));
}

int main(void) {
  const uint16_t *v = vector_counts, *m = matrix_counts;
  memcpy(metadata + 96, &v, sizeof v);
  memcpy(metadata + 160, &m, sizeof m);
  for (unsigned i = 0; i < N; ++i) vector_counts[i] = matrix_counts[i] = 1;
  for (size_t i = 0; i < sizeof builtins; ++i) builtins[i] = (uint8_t)(i * 3 + 7);
  test_globals();
  for (unsigned i = 0; i < 2; ++i) {
    test_opaque(i);
    test_lights(i);
  }
  puts("Material packet content, bounds and override checks passed.");
  return 0;
}
