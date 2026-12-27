/* Run with a host C compiler and -lz. */
#include <assert.h>
#include <stdlib.h>
#include "../../source/loader/nx_shader_map.h"

static const char version[NX_SHADER_ID_BYTES] = "first";
static const char next_version[NX_SHADER_ID_BYTES] = "second";

int main(void) {
  NxShaderMap map = {0};
  map.bytes = malloc(NX_SHADER_LIMIT);
  assert(map.bytes);
  nx_shader_index(&map, 0, version);
  assert(map.count == 0 && map.used == NX_SHADER_ID_BYTES);
  uint8_t a[20] = {1}, b[20] = {1};
  b[16] = 3; /* same initial slot */
  uint32_t payload[] = {17, 61, 131, 1009};
  assert(nx_shader_add(&map, a, payload, sizeof(payload)));
  assert(!nx_shader_add(&map, a, payload, sizeof(payload)));
  uint32_t first = map.used;
  assert(nx_shader_add(&map, b, payload, 4));
  uint32_t both = map.used;
  assert(map.count == 2 && nx_shader_slot(&map, a) != nx_shader_slot(&map, b));
  assert(!nx_shader_add(&map, a, payload, 1));
  assert(!nx_shader_add(&map, a, payload, SIZE_MAX));
  nx_shader_index(&map, both, version);
  assert(map.count == 2 && map.used == both);
  NxShaderEntry *p = (NxShaderEntry *)(map.bytes + map.slot[nx_shader_slot(&map, a)]);
  assert(!memcmp(p + 1, payload, sizeof(payload)));
  for (uint32_t n = 0; n < both; n++) {
    nx_shader_index(&map, n, version);
    assert(map.count == (unsigned)(n >= first));
    assert(map.used == (n < first ? NX_SHADER_ID_BYTES : first));
  }
  map.bytes[both - 1] ^= 1;
  nx_shader_index(&map, both, version);
  assert(map.count == 1);
  map.bytes[both - 1] ^= 1;
  ((NxShaderEntry *)(map.bytes + first))->size = UINT32_MAX;
  nx_shader_index(&map, both, version);
  assert(map.count == 1);
  p->key[7] ^= 2;
  nx_shader_index(&map, both, version);
  assert(map.count == 0);
  p->key[7] ^= 2;
  nx_shader_index(&map, both, next_version);
  assert(map.count == 0 && !memcmp(map.bytes, next_version, NX_SHADER_ID_BYTES));
  nx_shader_index(&map, SIZE_MAX, version);
  assert(map.count == 0);
  for (uint32_t i = 0; i < NX_SHADER_SLOTS / 2; i++) {
    memcpy(a, &i, sizeof(i));
    assert(nx_shader_add(&map, a, payload, sizeof(payload)));
  }
  assert(!nx_shader_add(&map, b, payload, 4));
  nx_shader_index(&map, map.used, version);
  assert(map.count == NX_SHADER_SLOTS / 2);
  free(map.bytes);
  return 0;
}
