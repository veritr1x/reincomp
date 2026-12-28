/* Host checks for simultaneous FILE readers on the same read-only APK. */
#include <assert.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#include "rd_game.h"

struct _reent { int error; };
#define _REENT_ERRNO(r) ((r)->error)
typedef int FsFile, FsFileSystem;
typedef uint64_t u64;
enum { FsOpenMode_Read = 1, FsReadOption_None = 0 };
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
typedef struct {
  const char *name;
  size_t structSize;
  int (*open_r)(struct _reent *, void *, const char *, int, int);
  int (*close_r)(struct _reent *, void *);
  ssize_t (*read_r)(struct _reent *, void *, char *, size_t);
  off_t (*seek_r)(struct _reent *, void *, off_t, int);
  int (*fstat_r)(struct _reent *, void *, struct stat *);
} devoptab_t;

static FsFileSystem sd;
static const devoptab_t *ops;
static unsigned opens, closes;
static int no_slot, read_failure;
static const char data[] = "abcdefghi";
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name) {
  assert(!strcmp(name, "sdmc"));
  return &sd;
}
static int apk_stat(const char *path, struct stat *st) {
  assert(!strcmp(path, RD_GAME_HOME "/base.apk"));
  *st = (struct stat){ .st_mode = S_IFREG | 0400, .st_size = sizeof(data) - 1 };
  return 0;
}
static int fsFsOpenFile(FsFileSystem *fs, const char *path, int mode, FsFile *f) {
  assert(fs == &sd && mode == FsOpenMode_Read && !strcmp(path, RD_GAME_HOME_DIR "/base.apk"));
  *f = 17;
  opens++;
  return 0;
}
static void fsFileClose(FsFile *f) {
  assert(*f == 17);
  *f = -1;
  closes++;
}
static int fsFileRead(FsFile *f, off_t pos, char *dst, size_t count, int mode, u64 *n) {
  assert(*f == 17 && mode == FsReadOption_None && pos >= 0 && (size_t)pos + count < sizeof(data));
  if (read_failure) return 1;
  memcpy(dst, data + pos, count);
  *n = count;
  return 0;
}
static int AddDevice(const devoptab_t *dev) {
  if (no_slot) return -1;
  assert(!ops && !strcmp(dev->name, "nxapk"));
  ops = dev;
  return 5;
}
static FILE *test_open(const char *path, const char *mode) {
  assert(!strcmp(path, "nxapk:/base.apk") && (!strcmp(mode, "rb") || !strcmp(mode, "r")));
  return stdin;
}
#define stat(path, st) apk_stat(path, st)
#define fopen test_open
#include "../../source/bionic/rd_apk_view.c"
#undef fopen
#undef stat

static void *readers(void *arg) {
  struct _reent r = {0};
  off_t offset = (intptr_t)arg;
  for (int i = 0; i < 1000; i++) {
    off_t pos = -1;
    char bytes[16];
    assert(ops->open_r(&r, &pos, VIEW_PATH, O_RDONLY, 0) == 0 && pos == 0);
    assert(ops->seek_r(&r, &pos, offset, SEEK_SET) == offset);
    assert(ops->read_r(&r, &pos, bytes, 1) == 1 && bytes[0] == data[offset]);
    assert(ops->read_r(&r, &pos, bytes, sizeof(bytes)) == 8 - offset);
    assert(!memcmp(bytes, data + offset + 1, 8 - offset));
    assert(ops->read_r(&r, &pos, bytes, 1) == 0);
    assert(ops->close_r(&r, &pos) == 0);
  }
  return NULL;
}

int main(void) {
  const char *apk = RD_GAME_HOME_DIR "/base.apk";
  struct _reent r = {0};
  struct stat st;
  assert(!rd_apk_view_open(apk, "rb"));
  no_slot = 1;
  assert(!rd_apk_view_start() && opens == 1 && closes == 1);
  assert(!rd_apk_view_open(apk, "rb"));
  no_slot = 0;
  assert(rd_apk_view_start() && opens == 2 && ops && ops->structSize == sizeof(off_t));
  assert(rd_apk_view_open(apk, "rb") && rd_apk_view_open(RD_GAME_HOME "/base.apk", "r"));
  assert(!rd_apk_view_open(apk, "rb+") && !rd_apk_view_open(apk, "w"));
  assert(!rd_apk_view_open(RD_GAME_HOME "/data/game.db", "rb"));
  assert(!rd_apk_view_open(RD_GAME_HOME "/other/base.apk", "rb"));
  off_t pos = 0;
  assert(ops->open_r(&r, &pos, "nxapk:/data/game.db", O_RDONLY, 0) == -1 && r.error == ENOENT);
  assert(ops->open_r(&r, &pos, VIEW_PATH, O_RDWR, 0) == -1 && r.error == EROFS);
  assert(ops->open_r(&r, &pos, VIEW_PATH, O_TRUNC, 0) == -1 && r.error == EROFS);
  assert(!ops->open_r(&r, &pos, VIEW_PATH, O_RDONLY, 0));
  assert(!ops->fstat_r(&r, &pos, &st) && st.st_size == 9);
  assert(ops->seek_r(&r, &pos, -3, SEEK_END) == 6);
  assert(ops->seek_r(&r, &pos, -7, SEEK_CUR) == -1 && pos == 6);
  assert(ops->seek_r(&r, &pos, INT64_MAX, SEEK_CUR) == -1 && pos == 6);
  char ch;
  read_failure = 1;
  assert(ops->read_r(&r, &pos, &ch, 1) == -1 && r.error == EIO && pos == 6);
  read_failure = 0;
  pthread_t threads[8];
  for (intptr_t i = 0; i < 8; i++) assert(!pthread_create(&threads[i], NULL, readers, (void *)i));
  for (int i = 0; i < 8; i++) assert(!pthread_join(threads[i], NULL));
  assert(ops->read_r(&r, &pos, &ch, 1) == 1 && ch == 'g' && opens == 2);
  rd_apk_view_stop();
  rd_apk_view_stop();
  assert(closes == 2 && !rd_apk_view_open(apk, "r"));
  assert(ops->read_r(&r, &pos, &ch, 1) == -1 && pos == 7);
  assert(!ops->close_r(&r, &pos));
}
