/* Isolated CPython. No PYTHONPATH, SD imports, subprocesses or extension
 * loading. The precompiled application and standard library live in RomFS. */
#include <Python.h>
#include <sqlite3.h>
#include <switch.h>
#include <errno.h>
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>
#include "nx_pods.h"
#include "rd_game.h"
#include "util.h"

/* CPython's Unix modules reference these even with fork disabled. */
int fdatasync(int fd) { return fsync(fd); }
int fchdir(int fd) { (void)fd; errno = ENOSYS; return -1; }
int chroot(const char *path) { (void)path; errno = ENOSYS; return -1; }
int setgroups(int count, const gid_t *list) { (void)count; (void)list; errno = ENOSYS; return -1; }
int fchown(int fd, uid_t id, gid_t g) { (void)fd; (void)id; (void)g; errno = ENOSYS; return -1; }
uid_t geteuid(void) { return 1000; }
uid_t getuid(void) { return 1000; }
gid_t getgid(void) { return 1000; }
gid_t getegid(void) { return 1000; }

int nxpy_getentropy(void *p, size_t n) {
  if (R_SUCCEEDED(csrngGetRandomBytes(p, n))) return 0;
  errno = EIO;
  return -1;
}

int posix_memalign(void **ptr, size_t alignment, size_t size) {
  if (alignment < sizeof(void *) || (alignment & (alignment - 1))) return EINVAL;
  void *p = memalign(alignment, size);
  if (!p) return ENOMEM;
  *ptr = p;
  return 0;
}

/* libnx may report an error on a short read past EOF. SQLite must see
 * EOF for the initial, empty header and the final page of a new journal. */
static ssize_t sqlite_read(int fd, void *p, size_t n) {
  ssize_t got = read(fd, p, n);
  if (got >= 0) return got;
  int saved = errno;
  struct stat info;
  off_t pos = lseek(fd, 0, SEEK_CUR);
  if (pos >= 0 && !fstat(fd, &info) && pos >= info.st_size) return 0;
  errno = saved;
  return got;
}

extern PyObject *PyInit__nxpods(void), *PyInit__block(void), *PyInit__cmsgpack(void);
static Thread interpreter;
static int launched;

static int initialize(void) {
  if (PyImport_AppendInittab("_nxpods", PyInit__nxpods) ||
      PyImport_AppendInittab("msgpack._cmsgpack", PyInit__cmsgpack) ||
      PyImport_AppendInittab("_block", PyInit__block)) return 0;
  PyPreConfig pre;
  PyPreConfig_InitIsolatedConfig(&pre);
  pre.utf8_mode = 1;
  pre.configure_locale = 0;
  if (PyStatus_Exception(Py_PreInitialize(&pre))) return 0;

  PyConfig cfg;
  PyConfig_InitIsolatedConfig(&cfg);
  cfg.install_signal_handlers = cfg.write_bytecode = cfg.site_import = cfg.use_environment = 0;
  cfg.user_site_directory = cfg.configure_c_stdio = 0;
  cfg.module_search_paths_set = 1;
  int ok = !PyStatus_Exception(PyConfig_SetString(&cfg, &cfg.home, L"/")) &&
           !PyStatus_Exception(PyConfig_SetString(&cfg, &cfg.program_name, L"/Bunker.nro")) &&
           !PyStatus_Exception(PyConfig_SetString(&cfg, &cfg.executable, L"/Bunker.nro")) &&
           !PyStatus_Exception(PyConfig_SetString(&cfg, &cfg.prefix, L"/")) &&
           !PyStatus_Exception(PyConfig_SetString(&cfg, &cfg.exec_prefix, L"/")) &&
           !PyStatus_Exception(PyWideStringList_Append(&cfg.module_search_paths, L"romfs:/stdlib.zip")) &&
           !PyStatus_Exception(Py_InitializeFromConfig(&cfg));
  PyConfig_Clear(&cfg);
  if (!ok) return 0;
  sqlite3_vfs *vf = sqlite3_vfs_find("unix-dotfile");
  return vf && sqlite3_vfs_register(vf, 1) == SQLITE_OK &&
         vf->xSetSystemCall(vf, "read", (sqlite3_syscall_ptr)sqlite_read) == SQLITE_OK;
}

static void serve(void *unused) {
  (void)unused;
  const char code[] =
      "exec(compile(open('romfs:/bootstrap.py','rb').read(),'bootstrap','exec'))\n"
      "import nx_runtime\n"
      "nx_runtime.main()\n";
  if (!initialize() || PyRun_SimpleString(code)) {
    nx_pods_preparing(-1);
    debugPrintf("[bunker] unable to start web app\n");
  }
}

int nx_pods_start(void) {
  if (R_FAILED(threadCreate(&interpreter, serve, NULL, NULL, 0x400000, 0x2c, -2))) return 0;
  if (R_SUCCEEDED(threadStart(&interpreter))) { launched = 1; return 1; }
  threadClose(&interpreter);
  return 0;
}
void nx_pods_close(void) {
  if (!launched) return;
  int index;
  if (R_SUCCEEDED(waitHandles(&index, &interpreter.handle, 1, 2500000000ull))) {
    threadClose(&interpreter);
    launched = 0;
  }
}
