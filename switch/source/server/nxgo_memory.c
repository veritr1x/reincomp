/* Anonymous mappings for the embedded Go server. libnx commits the
 * physical pages when we reserve a block. Fixed mappings must stay inside
 * a live reservation, including Go's sparse page summary tables. */
#include "nxgo_internal.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

/* SQLite's Go allocator overallocates, unmaps the ends to align the
 * buffer to 64 KiB, then unmaps only the aligned range. Keep the original
 * memalign pointer and size until the last live range is gone. */
typedef struct {
  uintptr_t start;
  size_t size;
  void *block;
  size_t reserved;
} Span;

#define SPAN_CAP 2048
static Span spans[SPAN_CAP];
static size_t count, allocated;
static Mutex span_lock;

static long unmap_range(Span *s, uintptr_t p, size_t bytes) {
  size_t left = p - s->start;
  size_t right = s->size - left - bytes;
  if (left && right) {
    if (count == SPAN_CAP) return -12;
    spans[count++] = (Span){p + bytes, right, s->block, s->reserved};
    s->size = left;
  } else if (left) {
    s->size = left;
  } else if (right) {
    s->start += bytes;
    s->size = right;
  } else {
    Span removed = *s;
    *s = spans[--count];
    for (size_t i = 0; i < count; ++i)
      if (spans[i].block == removed.block) return 0;
    free(removed.block);
    allocated -= removed.reserved;
  }
  return 0;
}

long nxgo_mapping(long addr, long length, int flags, int fd, long offset, int release) {
  if (length <= 0 || length > (1L << 30)) return -12;
  size_t bytes = ((size_t)length + 4095) & ~(size_t)4095;
  if (!release && !(flags & 0x20)) return nxgo_map_file(fd, bytes, offset, flags & 1);
  uintptr_t p = (uintptr_t)addr;
  long result = release ? -22 : -12;
  mutexLock(&span_lock);
  if (release || (flags & 0x10)) {
    for (size_t i = 0; i < count; ++i) {
      Span *s = &spans[i];
      if (p < s->start || bytes > s->size || p - s->start > s->size - bytes) continue;
      result = release ? unmap_range(s, p, bytes) : addr;
      break;
    }
  } else if (!p && count < SPAN_CAP) {
    /* Reject hints outside our allocator. Go retries with its normal
     * aligned allocation path. */
    size_t alignment = bytes >= (4u << 20) ? 4u << 20 : 4096;
    void *block = memalign(alignment, bytes);
    if (block) {
      memset(block, 0, bytes);
      spans[count++] = (Span){(uintptr_t)block, bytes, block, bytes};
      allocated += bytes;
      result = (long)block;
    }
  }
  size_t total = allocated, used = count;
  mutexUnlock(&span_lock);
  if (release && result == -22) return nxgo_unmap_file((void *)addr, bytes);
  if (!release && result < 0 && (!addr || flags & 16))
    nxgo_log("cannot allocate %zu KiB, flags=%x, mapped=%zu MiB in %zu spans", bytes >> 10, flags, total >> 20, used);
#ifdef NXGO_TRACE
  if ((!addr && bytes >= 4194304) || (result < 0 && (!addr || flags & 16)))
    nxgo_log("allocation %zu KiB flags=%x total=%zu MiB result=%ld", bytes >> 10, flags, total >> 20, result);
#endif
  return result;
}
