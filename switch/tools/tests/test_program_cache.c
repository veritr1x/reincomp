/* Exercise file recovery without a graphics driver. Run with a host compiler and -lz. */
#include <assert.h>
#include <unistd.h>
#include "../../source/server/nx_program_cache.h"

int main(void) {
  char path[] = "/tmp/nx-programs-XXXXXX";
  int fd = mkstemp(path);
  assert(fd != -1);
  close(fd);
  static const uint8_t data[] = {1, 2, 3, 4, 5};
  uint8_t out[sizeof data];
  NxProgramCache c = {0};
  NxCacheVersion version = {.magic = "NXGLBIN1", .driver = "test", .count = 3};
  NxProgramRecord a = {.key = {0x55}, .length = sizeof data}, b = a;
  b.key[31] = 9;  /* Same initial slot as a. */
  NxProgramRecord rejected = {.key = {2}, .length = NX_REJECTED};
  assert(nx_cache_open(&c, path, &version));
  assert(!c.ready && !c.refused && !*nx_cache_slot(&c, a.key));
  assert(!nx_cache_save(&c, 3, &a, data));
  assert(!nx_cache_save(&c, 0, &a, NULL));
  assert(nx_cache_save(&c, 0, &a, data));
  assert(!nx_cache_save(&c, 0, &b, data));
  assert(nx_cache_save(&c, 1, &rejected, NULL));
  assert(nx_cache_save(&c, 2, &b, data));
  assert(!nx_cache_read(&c, &rejected, out));
  assert(nx_cache_read(&c, &b, out) && !memcmp(data, out, sizeof data));
  nx_cache_close(&c);

  assert(nx_cache_open(&c, path, &version));
  assert(c.ready == 2 && c.refused == 1);
  assert(*nx_cache_slot(&c, a.key) == 1 && *nx_cache_slot(&c, b.key) == 3);
  /* Retry a bad binary next time. Readers already in flight keep their directory. */
  assert(!fseek(c.file, a.offset, SEEK_SET));
  assert(fputc(0, c.file) != EOF && !fflush(c.file));
  assert(!nx_cache_read(&c, c.records, out));
  nx_cache_invalidate(&c, 0);
  assert(c.records[0].length == sizeof data);
  nx_cache_close(&c);

  assert(nx_cache_open(&c, path, &version));
  assert(c.ready == 1 && c.refused == 1 && !*nx_cache_slot(&c, a.key));
  assert(nx_cache_read(&c, c.records + 2, out));
  assert(nx_cache_save(&c, 0, &a, data));
  long end = c.bytes;
  nx_cache_close(&c);
  /* A torn last payload must not discard any of the earlier programs. */
  assert(!truncate(path, end - 1));
  assert(nx_cache_open(&c, path, &version));
  assert(c.ready == 1 && c.refused == 1 && !c.records[0].length);
  assert(nx_cache_read(&c, c.records + 2, out));
  assert(nx_cache_save(&c, 0, &a, data));
  nx_cache_close(&c);

  version.driver[0] = 'X';
  assert(nx_cache_open(&c, path, &version) && !c.ready && !c.refused);
  assert(nx_cache_save(&c, 0, &a, data));
  nx_cache_close(&c);
  version.index[31] = 1;
  assert(nx_cache_open(&c, path, &version) && !c.ready);
  nx_cache_close(&c);
  version.count = NX_PROGRAM_LIMIT + 1;
  assert(!nx_cache_open(&c, path, &version));
  assert(!unlink(path));
  puts("GLES cache recovery passed");
  return 0;
}
