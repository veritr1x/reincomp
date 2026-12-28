/* Unity reopens base.apk hundreds of times in a single scene transition.
 * Keep the immutable SD file open and give each reader an ordinary newlib
 * descriptor with its own cursor. A shared FILE or fd would mix positions.
 * Memory streams would break callers using read(fileno(stream)). */
#include "rd_apk_view.h"
#include "rd_game.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#ifdef __SWITCH__
#include <sys/iosupport.h>
#endif

#define APK_PATH RD_GAME_HOME_DIR "/" RD_BASE_APK_NAME
#define VIEW_PATH "nxapk:/" RD_BASE_APK_NAME

static FsFile archive;
static struct stat info;
static Mutex lock;
static int active;

static int view_open(struct _reent *r, void *file, const char *name, int flags, int mode) {
  (void)mode;
  if ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC | O_APPEND))) {
    _REENT_ERRNO(r) = EROFS;
    return -1;
  }
  if (strcmp(name, VIEW_PATH) != 0 || !__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
    _REENT_ERRNO(r) = ENOENT;
    return -1;
  }
  *(off_t *)file = 0;
  return 0;
}

static int view_close(struct _reent *r, void *file) {
  (void)r;
  (void)file;
  return 0;
}

static int view_stat(struct _reent *r, void *file, struct stat *out) {
  (void)r;
  (void)file;
  *out = info;
  return 0;
}

static off_t view_seek(struct _reent *r, void *file, off_t offset, int origin) {
  off_t *pos = file;
  off_t base, next;
  switch (origin) {
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = *pos; break;
    case SEEK_END: base = info.st_size; break;
    default: _REENT_ERRNO(r) = EINVAL; return -1;
  }
  if (__builtin_add_overflow(base, offset, &next) || next < 0) {
    _REENT_ERRNO(r) = EINVAL;
    return -1;
  }
  return *pos = next;
}

static ssize_t view_read(struct _reent *r, void *file, char *buffer, size_t count) {
  off_t *pos = file;
  if (*pos >= info.st_size || !count) return 0;
  size_t left = (size_t)(info.st_size - *pos);
  if (count > left) count = left;
  u64 got = 0;
  mutexLock(&lock);
  int ok = __atomic_load_n(&active, __ATOMIC_RELAXED) &&
           R_SUCCEEDED(fsFileRead(&archive, *pos, buffer, count, FsReadOption_None, &got));
  mutexUnlock(&lock);
  if (!ok || got > count) {
    _REENT_ERRNO(r) = EIO;
    return -1;
  }
  *pos += (off_t)got;
  return (ssize_t)got;
}

static const devoptab_t views = {
  .name = "nxapk", .structSize = sizeof(off_t), .open_r = view_open, .close_r = view_close,
  .read_r = view_read, .seek_r = view_seek, .fstat_r = view_stat,
};

int rd_apk_view_start(void) {
  FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
  if (!sd || stat("sdmc:" APK_PATH, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0)
    return 0;
  if (R_FAILED(fsFsOpenFile(sd, APK_PATH, FsOpenMode_Read, &archive))) return 0;
  if (AddDevice(&views) < 0) {
    fsFileClose(&archive);
    return 0;
  }
  __atomic_store_n(&active, 1, __ATOMIC_RELEASE);
  return 1;
}

FILE *rd_apk_view_open(const char *path, const char *mode) {
  if (!__atomic_load_n(&active, __ATOMIC_ACQUIRE) ||
      (strcmp(path, APK_PATH) && strcmp(path, "sdmc:" APK_PATH)) ||
      (strcmp(mode, "rb") && strcmp(mode, "r"))) return NULL;
  return fopen(VIEW_PATH, mode);
}

void rd_apk_view_stop(void) {
  if (!__atomic_exchange_n(&active, 0, __ATOMIC_ACQ_REL)) return;
  mutexLock(&lock);
  fsFileClose(&archive);
  mutexUnlock(&lock);
  /* Keep the device table entry until process exit. newlib can still
   * close streams during teardown, after Unity has returned. */
}
