/* Host regression tests for the mmap/munmap sequence used by the Go
 * SQLite allocator, and for the fixed commits made by Go's runtime. */
#include <assert.h>
#include "../../source/server/nxgo_memory.c"

void nxgo_log(const char *fmt, ...) { (void)fmt; }

long nxgo_map_file(int fd, size_t length, long offset, int shared) {
  assert(fd == 7 && length == 4096 && offset == 4096 && shared);
  return 1234;
}

long nxgo_unmap_file(void *p, size_t length) {
  return p == (void *)1234 && length == 4096 ? 0 : -22;
}

static long reserve(long bytes) {
  return nxgo_mapping(0, bytes, 0x22, -1, 0, 0);
}

static long commit(long at, long bytes) {
  return nxgo_mapping(at, bytes, 0x32, -1, 0, 0);
}

static long release(long at, long bytes) {
  return nxgo_mapping(at, bytes, 0, 0, 0, 1);
}

int main(void) {
  /* Reusing a single database page used to fill all 2048 slots. */
  for (int i = 0; i < 10000; ++i) {
    long size = 4096 * (1 + i % 16);
    long base = reserve(size + 65536);
    assert(base > 0);
    long skip = (-base) & 65535;
    long aligned = base + skip;
    if (skip) assert(!release(base, skip));
    assert(!release(aligned + size, 65536 - skip));
    assert(commit(aligned, size) == aligned);
    assert(commit(aligned + size, 1) < 0);
    assert(!release(aligned, size));
    assert(count == 0 && allocated == 0);
  }
  /* Release a middle range, then the outer ranges, in either order. */
  for (int reverse = 0; reverse < 2; ++reverse) {
    long base = reserve(5 * 4096);
    assert(base > 0);
    assert(!release(base + 4096, 3 * 4096));
    assert(count == 2 && allocated == 5 * 4096);
    assert(commit(base + 4096, 1) < 0 && commit(base, 4097) < 0);
    long first = base + reverse * 16384, last = base + (1 - reverse) * 16384;
    *(char *)last = 42;
    assert(!release(first, 1));
    assert(count == 1 && *(char *)last == 42 && commit(last, 4096) == last);
    assert(release(first, 4096) < 0);
    assert(!release(last, 4096));
    assert(count == 0 && allocated == 0);
  }
  /* No split slot available. Keep the original mapping intact on error
   * and make sure a later allocation can reuse a released slot. */
  long pages[SPAN_CAP];
  for (int i = 0; i < SPAN_CAP; ++i) {
    pages[i] = reserve(3 * 4096);
    assert(pages[i] > 0);
  }
  assert(reserve(4096) == -12);
  assert(release(pages[0] + 4096, 4096) == -12);
  assert(commit(pages[0], 3 * 4096) == pages[0]);
  for (int i = 0; i < SPAN_CAP; ++i) assert(!release(pages[i], 3 * 4096));
  assert(count == 0 && allocated == 0);
  long base = reserve(4 * 4096);
  assert(base > 0 && !release(base, 4096) && !release(base + 3 * 4096, 4096));
  assert(commit(base, 4096) < 0 && commit(base + 3 * 4096, 4096) < 0);
  assert(!release(base + 4096, 2 * 4096) && !count && !allocated);
  assert(nxgo_mapping(0, 1, 1, 7, 4096, 0) == 1234);
  assert(!release(1234, 1));
  assert(reserve(0) < 0 && reserve((1L << 30) + 1) < 0);
  return 0;
}
