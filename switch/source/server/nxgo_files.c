/* File operations used by the private Bunker server. Go sees an isolated
 * root. The single external asset tree is mounted read-only. */
#include "nxgo_internal.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { FS_MAX = 256, PATH_CAP = 1024, CWD = -100 };
typedef struct {
  uint64_t dev, ino;
  uint32_t mode, nlink, uid, gid;
  uint64_t rdev, pad1;
  int64_t size;
  int32_t blksize, pad2;
  int64_t blocks, atime_sec, atime_ns, mtime_sec, mtime_ns, ctime_sec, ctime_ns, unused;
} LinuxStat;
_Static_assert(sizeof(LinuxStat) == 128, "linux/arm64 stat");
typedef struct {
  char path[PATH_CAP];
  int fd, flags, database;
  DIR *directory;
  long offset;
} File;
static File files[FS_MAX];
static Mutex fs_lock;
static char home[PATH_CAP], bundles[PATH_CAP], pod_names[PATH_CAP];

int nxgo_errno(int e) {
  switch (e) {
    case EINPROGRESS: return 115; case EALREADY: return 114;
    case EISCONN: return 106; case ENOTCONN: return 107;
    case ECONNREFUSED: return 111; case ECONNRESET: return 104;
    case ETIMEDOUT: return 110; case EADDRINUSE: return 98;
    case ENETUNREACH: return 101; case EHOSTUNREACH: return 113;
    case ECONNABORTED: return 103; case EMSGSIZE: return 90;
    case ENOBUFS: return 105; case EAFNOSUPPORT: return 97;
    case ENOTSOCK: return 88; case EOPNOTSUPP: return 95;
    case EPROTONOSUPPORT: return 93; case EADDRNOTAVAIL: return 99;
    case ENETDOWN: return 100; case EDESTADDRREQ: return 89;
    case EPROTOTYPE: return 91; case ENOPROTOOPT: return 92;
    case ENETRESET: return 102;
    case ENOSYS: return 38; case ENAMETOOLONG: return 36;
    case ELOOP: return 40; case ENOTEMPTY: return 39;
    default: return e;
  }
}

static long error(void) { return errno ? -nxgo_errno(errno) : -5; }

static int path_copy(char *out, const char *prefix, const char *tail) {
  size_t a = strlen(prefix), b = strlen(tail);
  if (a + b >= PATH_CAP) return -36;
  memcpy(out, prefix, a);
  memcpy(out + a, tail, b + 1);
  return 0;
}

int nxgo_file_init(const char *root, const char *assets) {
  if (!root || !*root || !assets || !*assets) return 0;
  if (path_copy(home, root, "") || path_copy(bundles, assets, "")) return 0;
  char path[PATH_CAP];
  if (path_copy(pod_names, root, "/data/names")) return 0;
  if (path_copy(path, root, "/data")) return 0;
  if (mkdir(path, 0777) && errno != EEXIST) return 0;
  if (path_copy(path, root, "/data/tmp")) return 0;
  return !mkdir(path, 0777) || errno == EEXIST;
}

static File *file_at(int fd) {
  if (fd < 3 || fd >= FS_MAX || !files[fd].path[0]) return NULL;
  return &files[fd];
}

static int under(const char *path, const char *prefix) {
  size_t len = strlen(prefix);
  return strncmp(path, prefix, len) == 0 && (!path[len] || path[len] == '/');
}

/* Resolve absolute and openat-relative paths. Never pass a user-specified
 * devoptab prefix or parent traversal to the host filesystem. */
static int resolve(char *out, int dir, const char *path, int writing) {
  static const char asset_prefix[] = "/game/assets/revisions/0";
  if (!path || !*path) return -2;
  if (strpbrk(path, ":\\")) return -13;
  for (const char *p = path; *p;) {
    if (*p == '/') { ++p; continue; }
    if (p[0] == '.' && p[1] == '.' && (p[2] == 0 || p[2] == '/')) return -13;
    const char *slash = strchr(p, '/');
    if (!slash) break;
    p = slash + 1;
  }
  if (under(path, "/proc") || under(path, "/sys") || under(path, "/etc") ||
      under(path, "/dev") || under(path, "/usr")) return -2;
  if (under(path, asset_prefix))
    return writing ? -30 : path_copy(out, bundles, path + strlen(asset_prefix));
  /* The Switch builder fills this RomFS slot. Keep one copy and let a
   * replaced NRO take effect even if an older manual pack remains on SD. */
  if (!strcmp(path, "/game/notices/notices.zip"))
    return writing ? -30 : path_copy(out, "romfs:/notices.zip", "");
  /* The server looks for the desktop Pod Programs catalogs beside its
   * data folder. Switch extracts the same tables inside that folder. */
  static const char name_prefix[] = "/pods/names";
  if (under(path, name_prefix))
    return writing ? -30 : path_copy(out, pod_names, path + strlen(name_prefix));
  if (*path == '/') return path_copy(out, home, path);
  File *base = file_at(dir);
  if (dir != CWD && (!base || !base->directory)) return -9;
  if (base && writing && (under(base->path, bundles) || under(base->path, pod_names))) return -30;
  char prefix[PATH_CAP];
  if (path_copy(prefix, base ? base->path : home, "/")) return -36;
  return path_copy(out, prefix, path);
}

static uint64_t inode(const char *path) {
  /* The SD service does not expose inode numbers. SQLite needs a stable
   * identity for all opens of the same database in this process. */
  uint64_t id = 14695981039346656037ull;
  for (; *path; ++path) id = (id ^ tolower((unsigned char)*path)) * 1099511628211ull;
  return id;
}

static long fill_stat(const char *path, LinuxStat *out, int fd) {
  struct stat st;
  if (fd >= 0 ? fstat(fd, &st) : stat(path, &st)) return error();
  int isdir = S_ISDIR(st.st_mode);
  *out = (LinuxStat){
    .dev = 1, .ino = inode(path), .mode = isdir ? 0040755 : 0100644, .nlink = 1, .uid = 1, .gid = 1,
    .size = st.st_size, .blksize = 4096, .blocks = (st.st_size + 511) / 512,
    .atime_sec = st.st_atime, .mtime_sec = st.st_mtime, .ctime_sec = st.st_ctime,
  };
  return 0;
}

/* The SD service allows a single writer per file. SQLite can open a
 * second connection to its database or WAL, including while taking a
 * read-only snapshot. A failed second write-open makes SQLite silently
 * fall back to a read-only connection. Share only compatible, writable
 * opens of these private files. fs_lock serializes every operation and
 * the logical descriptors retain independent seek positions. */
static int database_writer(const char *path, int flags) {
  if ((flags & (3 | 128 | 512 | 1024 | 65536)) != 2 || !under(path, home)) return 0;
  const char *name = path + strlen(home);
  const char *suffix;
  if (!strncmp(name, "/data/game.db", sizeof("/data/game.db") - 1))
    suffix = name + sizeof("/data/game.db") - 1;
  else if (!strncmp(name, "/data/auth.db", sizeof("/data/auth.db") - 1))
    suffix = name + sizeof("/data/auth.db") - 1;
  else return 0;
  return !*suffix || !strcmp(suffix, "-wal") || !strcmp(suffix, "-shm");
}

static int close_file(File *file) {
  if (file->directory) return closedir(file->directory);
  if (file->database) {
    for (unsigned j = 3; j < FS_MAX; ++j)
      if (files + j != file && files[j].database && files[j].fd == file->fd) return 0;
  }
  return close(file->fd);
}

static long open_file(int dir, const char *name, int flags) {
  int id = 3;
  while (id < FS_MAX && files[id].path[0]) id++;
  if (id == FS_MAX) return -24;
  File *file = &files[id];
  char path[PATH_CAP];
  int result = resolve(path, dir, name, flags & (3 | 64 | 512 | 1024));
  if (result) return result;
  int oflags = (flags & 3) | (flags & 64 ? O_CREAT : 0) | (flags & 128 ? O_EXCL : 0) |
               (flags & 512 ? O_TRUNC : 0) | (flags & 1024 ? O_APPEND : 0);
  int fd = -1;
  int database = database_writer(path, flags);
  if (database) {
    for (int j = 3; j < FS_MAX; ++j)
      if (files[j].database && !strcmp(path, files[j].path)) {
        *file = (File){ .fd = files[j].fd, .flags = flags, .database = 1 };
        strcpy(file->path, path);
        return id;
      }
  }
  DIR *directory = NULL;
  struct stat st;
  if (flags & 65536 || (!(flags & 3) && stat(path, &st) == 0 && S_ISDIR(st.st_mode))) {
    directory = opendir(path);
    if (!directory) return error();
  } else {
    fd = open(path, oflags, 0666);
    if (fd < 0) return error();
  }
  *file = (File){ .fd = fd, .flags = flags, .directory = directory, .database = database };
  strcpy(file->path, path);
  return id;
}

static long directory_entries(File *file, unsigned char *out, size_t length) {
  if (!file->directory) return -20;
  size_t pos = 0;
  while (length - pos >= 280) {
    struct dirent *dent = readdir(file->directory);
    if (!dent) break;
    size_t name_size = strlen(dent->d_name) + 1;
    size_t record = (19 + name_size + 7) & ~(size_t)7;
    if (record > length - pos) return -36;
    uint64_t number = inode(dent->d_name);
    uint64_t offset = ++file->offset;
    uint16_t size = record;
    memcpy(out + pos, &number, 8);
    memcpy(out + pos + 8, &offset, 8);
    memcpy(out + pos + 16, &size, 2);
    out[pos + 18] = 0; /* DT_UNKNOWN: let os.ReadDir stat when needed */
    memcpy(out + pos + 19, dent->d_name, name_size);
    pos += record;
  }
  return (long)pos;
}

static long data_io(File *file, void *buf, size_t size, long offset, int writing) {
  if (file->directory) return -21;
  int fd = file->fd;
  int sequential = file->database && offset < 0;
  if (sequential) offset = file->offset;
  off_t last = 0;
#ifdef NXGO_TRACE
  static int io_count;
  int trace_io = io_count++ < 24;
  if (trace_io) nxgo_log("I/O fd=%d at=%ld bytes=%zu write=%d flags=%x", fd, offset, size, writing, file->flags);
#endif
  if (offset >= 0) {
    last = lseek(fd, 0, SEEK_CUR);
    if (last < 0 || lseek(fd, offset, SEEK_SET) < 0) {
      int err = error();
      struct stat st;
      if (!writing && !fstat(fd, &st) && offset >= st.st_size) return 0;
      return err;
    }
  }
  long r = writing ? write(fd, buf, size) : read(fd, buf, size);
  if (r < 0) {
    r = error();
    struct stat st;
    if (!writing && offset >= 0 && !fstat(fd, &st) && offset >= st.st_size) r = 0;
  }
#ifdef NXGO_TRACE
  if (trace_io) nxgo_log("I/O done fd=%d last=%ld result=%ld", fd, (long)last, r);
#endif
  if (sequential && r > 0) file->offset += r;
  if (offset >= 0 && lseek(fd, last, SEEK_SET) < 0) return error();
  return r;
}

/* WAL byte-range locks in SQLite rely on one POSIX lock owner per
 * process. This instance owns the whole save directory, and SQLite's Unix
 * VFS coordinates connections within the process. Its shared index is
 * reconstructed from the durable WAL on open. */
typedef struct { int fd; long offset; void *p; size_t bytes; unsigned refs; uint64_t ino; } Shared;
static Shared shared_files[48];

long nxgo_map_file(int fd, size_t length, long offset, int shared) {
  if (!shared || length > (4u << 20)) return -19;
  long result = -12;
  mutexLock(&fs_lock);
  File *file = file_at(fd);
  if (file && !file->directory) {
    uint64_t id = inode(file->path);
    Shared *slot = NULL;
    for (unsigned i = 0; i < sizeof shared_files / sizeof shared_files[0]; ++i) {
      Shared *m = &shared_files[i];
      if (!m->refs) slot = m;
      else if (m->ino == id && m->offset == offset && m->bytes == length) {
        ++m->refs;
        result = (long)m->p;
        slot = NULL;
        break;
      }
    }
    if (slot) {
      void *p = memalign(4096, length);
      if (p) {
        memset(p, 0, length);
        long n = data_io(file, p, length, offset, 0);
        if (n < 0) { free(p); result = n; }
        else {
          *slot = (Shared){ fd, offset, p, length, 1, id };
          result = (long)p;
        }
      }
    }
  } else result = -9;
  mutexUnlock(&fs_lock);
  return result;
}

long nxgo_unmap_file(void *p, size_t length) {
  long result = -22;
  mutexLock(&fs_lock);
  for (unsigned i = 0; i < sizeof shared_files / sizeof shared_files[0]; ++i) {
    Shared *m = &shared_files[i];
    if (!m->refs || m->p != p || m->bytes != length) continue;
    if (!--m->refs) { free(p); *m = (Shared){0}; }
    result = 0;
    break;
  }
  mutexUnlock(&fs_lock);
  return result;
}

static long rename_file(const char *from, const char *to) {
  if (!strcmp(from, to)) return 0;
  if (!rename(from, to)) return 0;
  int rc = error();
  struct stat st;
  if (stat(to, &st) || !S_ISREG(st.st_mode) || stat(from, &st) || !S_ISREG(st.st_mode)) return rc;
  /* FatFs will not replace an existing file. Keep the previous copy until
   * the new file has its final name. */
  char backup[PATH_CAP];
  if (path_copy(backup, to, ".nx-old") || !stat(backup, &st) || rename(to, backup)) return rc;
  if (!rename(from, to)) { unlink(backup); return 0; }
  rc = error();
  rename(backup, to);
  return rc;
}

static long handle(int number, long a, long b, long c, long d, long e, long f) {
  (void)f;
  char path[PATH_CAP], second[PATH_CAP];
  File *file = file_at(a);
  int rc;
  switch (number) {
    case 17: /* getcwd */
      if (b < 2) return -34;
      strcpy((char *)a, "/");
      return 2;
    case 25: /* fcntl */
      if (a >= 0 && a < 3) return 0;
      if (!file) return -9;
      switch (b) {
        case 1: case 2: case 4: case 6: case 7: return 0;
        case 3: return file->flags;
        case 5: *(short *)c = 2; return 0; /* F_UNLCK */
        default: return -22;
      }
    case 29: return -25; /* ioctl on a regular file */
    case 34: /* mkdirat */
      if ((rc = resolve(path, a, (const char *)b, 1))) return rc;
      return mkdir(path, 0777) ? error() : 0;
    case 35: /* unlinkat */
      if ((rc = resolve(path, a, (const char *)b, 1))) return rc;
      return (c & 0x200 ? rmdir(path) : unlink(path)) ? error() : 0;
    case 38: case 276: /* renameat, renameat2 */
      if (number == 276 && e) return -38;
      if ((rc = resolve(path, a, (const char *)b, 1))) return rc;
      if ((rc = resolve(second, c, (const char *)d, 1))) return rc;
      return rename_file(path, second);
    case 46: /* ftruncate */
      if (!file || file->directory) return -9;
      return ftruncate(file->fd, b) ? error() : 0;
    case 48: case 439: /* faccessat */
      if ((rc = resolve(path, a, (const char *)b, c & 2))) return rc;
      { struct stat st; return stat(path, &st) ? error() : 0; }
    case 53: case 54: {
      if ((rc = resolve(path, a, (const char *)b, 1))) return rc;
      struct stat st;
      return stat(path, &st) ? error() : 0;
    }
    case 52: case 55: return file ? 0 : -9; /* no Unix modes on SD */
    case 56: return open_file(a, (const char *)b, c);
    case 57: /* close */
      if (!file) return -9;
      rc = close_file(file);
      *file = (File){0};
      return rc ? error() : 0;
    case 61:
      return file ? directory_entries(file, (unsigned char *)b, c) : -9;
    case 62: {
      if (!file || file->directory) return -9;
      if (file->database && c == SEEK_CUR && lseek(file->fd, file->offset, SEEK_SET) < 0) return error();
      off_t at = lseek(file->fd, b, c);
      if (file->database && at >= 0) file->offset = at;
      return at < 0 ? error() : at;
    }
    case 63: case 64: case 67: case 68: /* read/write and positioned I/O */
      if (!file) return -9;
      return data_io(file, (void *)b, c, number >= 67 ? d : -1, !(number & 1));
    case 78: { /* No symlinks. Distinguish missing paths from regular files. */
      if ((rc = resolve(path, a, (const char *)b, 0))) return rc;
      struct stat st;
      return stat(path, &st) ? error() : -22;
    }
    case 79:
      if (!*(const char *)b && (d & 0x1000) && file) return fill_stat(file->path, (LinuxStat *)c, file->fd);
      if ((rc = resolve(path, a, (const char *)b, 0))) return rc;
      return fill_stat(path, (LinuxStat *)c, -1);
    case 80:
      if (a >= 0 && a < 3) {
        *(LinuxStat *)b = (LinuxStat){ .dev=2, .ino=1, .mode=0020600, .nlink=1, .blksize=4096 };
        return 0;
      }
      return file ? fill_stat(file->path, (LinuxStat *)b, file->fd) : -9;
    case 82: case 83: /* fsync, fdatasync */
      if (!file) return -9;
      return file->directory || !fsync(file->fd) ? 0 : error();
    case 261: { /* prlimit64 for the soft file limit */
      if (b != 7 || c || !d) return -38;
      ((uint64_t *)d)[0] = ((uint64_t *)d)[1] = 2048;
      return 0;
    }
    default: return -38;
  }
}

long nxgo_files(int number, long a, long b, long c, long d, long e, long f) {
  mutexLock(&fs_lock);
  long result = handle(number, a, b, c, d, e, f);
  mutexUnlock(&fs_lock);
#ifdef NXGO_TRACE
  if (result < 0 && result != -2 && result != -17 && result != -25 && result != -38)
    nxgo_log("fs %d arg=%ld result=%ld", number, a, result);
#endif
  return result;
}
