/* cc -std=c11 -Wall -Wextra -Werror switch/tools/tests/test_skinning.c */
#include "../../source/android/nx_skinning.h"
#include <assert.h>

static uint64_t memory_op(int store, int size, int cache, int32_t offset) {
  return (store ? 0xbc10000000000000ULL : 0x9c10000000000000ULL) |
         ((uint64_t)size << 53) | ((uint64_t)cache << 56) |
         ((uint64_t)(uint32_t)offset << 20) | 0x94312;
}

static void check_memory(void) {
  int32_t offsets[] = {-0x800000, -4, 0, 0x7fffff};
  for (int store = 0; store <= 1; store++) {
    for (int size = 0; size < 7; size++) {
      for (int cache = 0; cache < 4; cache++) {
        for (unsigned i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
          uint64_t original = memory_op(store, size, cache, offsets[i]);
          uint64_t op = nx_gm_global(original);
          assert((op >> 51) == (uint64_t)(store ? 0x1ddb : 0x1dda));
          assert(((op >> 48) & 7) == (unsigned)size);
          assert(((op >> 46) & 3) == (unsigned)cache);
          assert(((op >> 45) & 1) == 1);
          assert(((op >> 20) & 0xffffff) == (offsets[i] & 0xffffffu));
          assert((op & 0xfffff) == 0x94312);
        }
      }
    }
  }
  assert(!nx_gm_global(memory_op(0, 4, 3, -0x800001)));
  assert(!nx_gm_global(memory_op(1, 4, 3, 0x800000)));
  assert(!nx_gm_global(memory_op(0, 7, 3, 0)));
  assert(!nx_gm_global(memory_op(1, 4, 3, 0) & ~(1ULL << 52)));
  assert(!nx_gm_global(memory_op(0, 4, 3, 0) & ~(1ULL << 58)));
  assert(!nx_gm_global(0));
}

static void check_kernel(void) {
  uint32_t code[24] = {0};
  uint64_t control = memory_op(0, 5, 0, 0);
  uint64_t reference = 0x4c10000000000000ULL | (7ULL << 34) | (0xa8ULL << 20);
  nx_gm_write(code, 1, 0xe270000000000000ULL | ((sizeof code - 24ULL) << 20));
  nx_gm_write(code, 2, 0xf0c8000002570000ULL);
  nx_gm_write(code, 3, 0xf0c8000002170001ULL);
  nx_gm_write(code, 4, control);
  nx_gm_write(code, 5, reference);
  nx_gm_write(code, 7, 0xe32000000000000fULL);
  nx_gm_write(code, 9, memory_op(0, 5, 1, 32));
  nx_gm_write(code, 10, memory_op(1, 5, 1, 0x800000));
  nx_gm_write(code, 11, 0xe30000000007000fULL);

  uint32_t before[24];
  memcpy(before, code, sizeof code);
  assert(!nx_gm_skinning(code, sizeof code)); /* unsupported displacement */
  assert(!memcmp(before, code, sizeof code));
  assert(!nx_gm_skinning(code, 48));
  nx_gm_write(code, 10, memory_op(1, 5, 1, 64));
  assert(nx_gm_skinning(code, sizeof code));
  assert(nx_gm_op(code, 4) == control);
  assert(nx_gm_op(code, 5) == (reference & ~(7ULL << 34)));
  assert(nx_gm_op(code, 7) == 0xe30000000000000fULL);
  assert(nx_gm_op(code, 10) == nx_gm_global(memory_op(1, 5, 1, 64)));
  assert(!nx_gm_skinning(code, sizeof code)); /* already converted */
}

static void check_launch(void) {
  uint32_t d[64] = {0};
  d[7] = 0xbc000000;
  d[11] = 0x04014000;
  d[20] = 0x20000083;
  d[43] = 0x10020000;
  d[44] = 0x04000001;
  assert(!nx_gm_bind_aux(d)); /* slot 0 occupied */
  assert(d[29] == 0 && d[30] == 0);
  d[20] = 0x20000082;
  assert(nx_gm_bind_aux(d));
  assert(d[29] == d[43] && d[30] == d[44]);
  assert(d[20] == 0x20000083);
}

int main(void) {
  check_memory();
  check_kernel();
  check_launch();
  return 0;
}
