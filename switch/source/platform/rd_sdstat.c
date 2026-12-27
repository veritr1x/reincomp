/* rd_sdstat.c -- what reaches the SD card, for debug_load (rd_loadprof.h): newlib's stdio and
 * read() end in libnx's fsdev, which opens and reads files with fsFsOpenFile / fsFileRead.
 * The Makefile links them through -Wl,--wrap; each call is counted with its bytes and time
 * (always: an atomic add and two clock reads against an IPC round trip).
 * MIT (see LICENSE). */
#include <stddef.h>
#include <string.h>
#include <switch.h>
#include "rd_platform.h"
#include "rd_perfstat.h"
#include "rd_statcache.h"

Result __real_fsFsOpenFile(FsFileSystem *fs, const char *path, u32 mode, FsFile *out);
Result __wrap_fsFsOpenFile(FsFileSystem *fs, const char *path, u32 mode, FsFile *out);
Result __real_fsFileRead(FsFile *f, s64 off, void *buf, u64 read_size, u32 option, u64 *bytes_read);
Result __wrap_fsFileRead(FsFile *f, s64 off, void *buf, u64 read_size, u32 option, u64 *bytes_read);

Result __wrap_fsFsOpenFile(FsFileSystem *fs, const char *path, u32 mode, FsFile *out) {
  const uint64_t t0 = rd_now_ns();
  const Result rc = __real_fsFsOpenFile(fs, path, mode, out);
  __atomic_add_fetch(&nx_stat_sd_open_ns, rd_now_ns() - t0, __ATOMIC_RELAXED);
  __atomic_add_fetch(&nx_stat_sd_open, 1, __ATOMIC_RELAXED);
  if (R_SUCCEEDED(rc)) rd_statcache_opened(path, mode, out);
  return rc;
}

Result __wrap_fsFileRead(FsFile *f, s64 off, void *buf, u64 read_size, u32 option, u64 *bytes_read) {
  const uint64_t t0 = rd_now_ns();
  const Result rc = __real_fsFileRead(f, off, buf, read_size, option, bytes_read);
  __atomic_add_fetch(&nx_stat_sd_read_ns, rd_now_ns() - t0, __ATOMIC_RELAXED);
  __atomic_add_fetch(&nx_stat_sd_read, 1, __ATOMIC_RELAXED);
  if (R_SUCCEEDED(rc) && bytes_read)
    __atomic_add_fetch(&nx_stat_sd_read_bytes, *bytes_read, __ATOMIC_RELAXED);
  return rc;
}

/* fsdev converts three calendar timestamps for a single stat. The same
 * few dates recur in bursts while Unity opens scene and shader files.
 * Only reuse a complete, unambiguous conversion for fsdev's single-result
 * request. The short lifetime also bounds reuse if the time zone changes.
 * Clock reads, game dates, failures and multi-result requests are untouched. */
typedef struct {
  uint64_t key;
  uint64_t valid_until;
  u64 value;
} NxFileDate;

static NxFileDate file_dates[256];
static Mutex file_dates_lock;

Result __real_timeToPosixTimeWithMyRule(const TimeCalendarTime *, u64 *, s32, s32 *);
Result __wrap_timeToPosixTimeWithMyRule(const TimeCalendarTime *, u64 *, s32, s32 *);
Result __wrap_timeToPosixTimeWithMyRule(const TimeCalendarTime *calendar, u64 *out, s32 n, s32 *count) {
  if (!calendar || !out || n != 1 || count)
    return __real_timeToPosixTimeWithMyRule(calendar, out, n, count);

  _Static_assert(offsetof(TimeCalendarTime, second) == 6, "calendar fields");
  uint64_t key = 0;
  memcpy(&key, calendar, 7); /* skip the padding byte */
  NxFileDate *entry = &file_dates[(key * UINT64_C(11400714819323198485)) >> 56];
  uint64_t now = rd_now_ns();
  mutexLock(&file_dates_lock);
  NxFileDate cached = *entry;
  mutexUnlock(&file_dates_lock);
  if (cached.key == key && now < cached.valid_until) {
    *out = cached.value;
    return 0;
  }

  s32 written = 0;
  Result result = __real_timeToPosixTimeWithMyRule(calendar, out, n, &written);
  if (R_SUCCEEDED(result) && written == 1) {
    mutexLock(&file_dates_lock);
    *entry = (NxFileDate){ key, now + UINT64_C(1000000000), *out };
    mutexUnlock(&file_dates_lock);
  }
  return result;
}
