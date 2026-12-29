/* The same save can have simultaneous connections for the service and
 * the Overview. Only one write handle is available per file on SD. */
#include <assert.h>
#include "../../source/server/nxgo_files.c"

static long io(int syscall_id, long fd, long arg, long size, long at) {
  return nxgo_files(syscall_id, fd, arg, size, at, 0, 0);
}

static void check_connections(const char *path) {
  const int rw = 0xa8042;
  int a = io(56, CWD, (long)path, rw, 0);
  int b = io(56, CWD, (long)path, rw, 0);
  assert(a >= 3 && b >= 3 && a != b && files[a].database);
  assert(files[a].fd == files[b].fd);
  assert(io(56, CWD, (long)path, rw | 128, 0) == -17);
  char buf[8] = "abcd";
  assert(io(64, a, (long)buf, 4, 0) == 4);
  assert(io(62, b, 0, SEEK_CUR, 0) == 0);
  assert(io(63, b, (long)buf, 2, 0) == 2 && !memcmp(buf, "ab", 2));
  assert(io(62, a, 0, SEEK_CUR, 0) == 4);
  assert(io(68, b, (long)"W", 1, 1) == 1);
  assert(io(62, b, 0, SEEK_CUR, 0) == 2);
  int reader = io(56, CWD, (long)path, 0xa8000, 0);
  assert(reader >= 3 && files[reader].fd != files[a].fd);
  assert(io(64, reader, (long)"x", 1, 0) == -9);
  assert(io(57, reader, 0, 0, 0) == 0);
  assert(io(57, a, 0, 0, 0) == 0);
  assert(io(64, b, (long)"q", 1, 0) == 1);
  assert(io(67, b, (long)buf, 4, 0) == 4 && !memcmp(buf, "aWqd", 4));
  assert(io(82, b, 0, 0, 0) == 0);
  int fd = files[b].fd;
  assert(io(57, b, 0, 0, 0) == 0);
  assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
  assert(io(35, CWD, (long)path, 0, 0) == 0);
}

static void check_pod_names(void) {
  /* A new game has the extracted names before the optional Archive exists. */
  const char *source = "/data/names/gacha_titles.json";
  const char *catalog = "/pods/names/gacha_titles.json";
  assert(io(34, CWD, (long)"/data/names", 0777, 0) == 0);
  int fd = io(56, CWD, (long)source, 0xa8042, 0);
  assert(fd >= 3 && io(64, fd, (long)"{}", 2, 0) == 2);
  assert(io(57, fd, 0, 0, 0) == 0);
  fd = io(56, CWD, (long)catalog, 0xa8000, 0);
  char buf[2];
  assert(fd >= 3 && io(63, fd, (long)buf, 2, 0) == 2 && !memcmp(buf, "{}", 2));
  assert(io(57, fd, 0, 0, 0) == 0);
  assert(io(56, CWD, (long)catalog, 0xa8042, 0) == -30);
  int dir = io(56, CWD, (long)"/pods/names", 0xb8000, 0);
  assert(dir >= 3);
  assert(io(56, dir, (long)"gacha_titles.json", 0xa8042, 0) == -30);
  assert(io(57, dir, 0, 0, 0) == 0);
  assert(io(56, CWD, (long)"/pods/names/../game.db", 0xa8000, 0) == -13);
  assert(io(56, CWD, (long)"/pods/namesake/gacha_titles.json", 0xa8000, 0) == -2);
  assert(io(35, CWD, (long)source, 0, 0) == 0);
  assert(io(35, CWD, (long)"/data/names", 0x200, 0) == 0);
}

int main(void) {
  char root[] = "/tmp/nx-save-XXXXXX";
  assert(mkdtemp(root));
  assert(nxgo_file_init(root, "/assets"));
  check_pod_names();
  check_connections("/data/game.db");
  check_connections("/data/game.db-wal");
  check_connections("/data/game.db-shm");
  check_connections("/data/auth.db");
  check_connections("/data/auth.db-wal");
  assert(io(56, CWD, (long)"/game/assets/revisions/0/data/game.db", 0xa8042, 0) == -30);
  assert(!database_writer("/tmp/data/game.db", 0xa8042));
  int a = io(56, CWD, (long)"/data/game.db.bak", 0xa8042, 0);
  assert(a >= 3 && !files[a].database);
  assert(io(57, a, 0, 0, 0) == 0);
  assert(io(35, CWD, (long)"/data/game.db.bak", 0, 0) == 0);
  assert(io(35, CWD, (long)"/data/tmp", 0x200, 0) == 0);
  assert(io(35, CWD, (long)"/data", 0x200, 0) == 0);
  assert(!rmdir(root));
  puts("Switch database writer tests passed");
  return 0;
}
