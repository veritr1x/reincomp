/* Host regression test for fsdev's rapid, repeated calendar conversions.
 * gcc -pthread -Itools/tests/nx_host -Isource/loader tools/tests/test_filedate.c */
#include <switch.h>
#include <assert.h>
#include <stdio.h>

typedef int Result, s32;
typedef unsigned u32;
typedef int64_t s64;
typedef uint64_t u64;
typedef struct { uint16_t year; uint8_t month, day, hour, minute, second, pad; } TimeCalendarTime;
typedef void FsFileSystem, FsFile;
#define R_SUCCEEDED(rc) ((rc) == 0)
#define RD_PLATFORM_H
#define RD_STATCACHE_H
#define RD_PERFSTAT_H
volatile unsigned long long nx_stat_sd_open, nx_stat_sd_open_ns;
volatile unsigned long long nx_stat_sd_read, nx_stat_sd_read_bytes, nx_stat_sd_read_ns;
#define rd_statcache_opened(...) ((void)0)
static uint64_t tick;
#define rd_now_ns() tick
#include "../../source/platform/rd_sdstat.c"

Result __real_fsFsOpenFile(FsFileSystem *fs, const char *path, u32 mode, FsFile *out) {
  (void)fs; (void)path; (void)mode; (void)out;
  return -1;
}
Result __real_fsFileRead(FsFile *f, s64 off, void *buf, u64 read_size, u32 option, u64 *bytes) {
  (void)f; (void)off; (void)buf; (void)read_size; (void)option; (void)bytes;
  return -1;
}

static int calls, written = 1, result;
static u64 offset;
Result __real_timeToPosixTimeWithMyRule(const TimeCalendarTime *t, u64 *out, s32 n, s32 *count) {
  calls++;
  if (result) return result;
  assert(t && out && n >= 1);
  if (count) *count = written;
  *out = offset + t->second;
  return 0;
}

int main(void) {
  TimeCalendarTime t = {2026, 12, 23, 9, 44, 5, 0};
  u64 out[2];
  s32 count = -1;
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) && *out == 5);
  offset = 100;
  t.pad++;
  tick = 999999999;
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) && *out == 5 && calls == 1);
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, &count) && count == 1 && *out == 105);
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 2, NULL) && *out == 105 && calls == 3);
  tick++;
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) && *out == 105 && calls == 4);
  t.second++;
  result = 11;
  assert(__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) == 11);
  result = 0;
  written = 0;
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) && *out == 106 && calls == 6);
  written = 1;
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) && calls == 7);
  assert(!__wrap_timeToPosixTimeWithMyRule(&t, out, 1, NULL) && calls == 7);
  puts("file date cache passed");
}
