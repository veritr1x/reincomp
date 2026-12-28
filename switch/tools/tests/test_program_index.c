/* Verify both shipped plans, including odd offsets and truncated blocks. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>
#include "../../source/server/nx_program_index.h"

static void check_plan(const char *path) {
  const size_t max = NX_PLAN_LIMIT;
  FILE *fp = fopen(path, "rb");
  assert(fp);
  uint8_t *z = malloc(max);
  uint8_t *raw = malloc(max);
  assert(z && raw);
  size_t bytes = fread(z, 1, max, fp);
  assert(!ferror(fp) && bytes && bytes < max);
  fclose(fp);
  uLongf len = max;
  assert(uncompress(raw, &len, z, bytes) == Z_OK);
  free(z);
  NxProgramIndex it;
  assert(!nx_index_open(&it, raw, 15));
  assert(!nx_index_open(&it, NULL, len));
  assert(!nx_index_open(&it, raw, max + 1));
  assert(nx_index_open(&it, raw, len));
  const uint32_t count = it.programs;
  uint32_t total = 0, tier = 4, priority = 0;
  while (it.groups) {
    NxProgramIndex truncated = it;
    NxProgramBlock b;
    const uint8_t *request, *ranges;
    assert(nx_index_next(&it, &b, &request, &ranges));
    assert(request[0] == '{' && request[b.request - 1] == '}');
    assert(b.tier <= tier);
    tier = b.tier;
    if (tier == 4) priority += b.count;
    truncated.left -= it.left + 1;
    assert(!nx_index_next(&truncated, &b, &request, &ranges));
    for (size_t i = 0; i < b.count; ++i) {
      NxProgramRange r, out;
      assert(nx_program_range(ranges + i * sizeof r, &b, &r));
      r.attributes = 512;
      assert(!nx_program_range((const uint8_t *)&r, &b, &out));
      r.attributes = 0;
      r.first = UINT32_MAX;
      assert(!nx_program_range((const uint8_t *)&r, &b, &out));
      ++total;
    }
  }
  assert(total == count && !it.left && !it.programs && priority);
  printf("%s: %u programs, %u first\n", path, total, priority);
  free(raw);
}

int main(int argc, char **argv) {
  assert(argc > 1);
  for (int i = 1; i < argc; ++i) check_plan(argv[i]);
  return 0;
}
