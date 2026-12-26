/* rd_imports.c -- Real Drift supplementary import table. MIT (see LICENSE).
 *
 * Symbols imported by Real Drift's arm64 libunity.so / libil2cpp.so (Unity 2018.4.14f1)
 * that the inherited badpiggies_nx tables do not provide. Diff produced by comparing
 * analysis/all.imports.txt against the inherited tables -- see
 * analysis/research/03-native-imports.md. Appended to the combined table in imports.c.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wchar.h>
#include <wctype.h>
#include <ctype.h>
#include <zlib.h>
#include "nx_net.h"
#include "so_util.h"
#include "libc_shim.h"
#include "rd_iov.h"

static long rd_stub0(void) { return 0; }

/* writev for the engine, one write_fake per buffer (so fake fds and the read-ahead bookkeeping
 * see every write). */
static long rd_writev(int fd, const rd_iovec *iov, int iovcnt) {
  return rd_writev_via((rd_write_fn)write_fake, fd, iov, iovcnt);
}

/* asprintf without _GNU_SOURCE declarations: vasprintf does the work. */
int vasprintf(char **out, const char *fmt, va_list ap);
static int rd_asprintf(char **out, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  const int n = vasprintf(out, fmt, ap);
  va_end(ap);
  return n;
}

DynLibFunction rd_dynlib_functions[] = {
  { "atof",      (uintptr_t)&atof },
  { "frexp",     (uintptr_t)&frexp },
  { "remainder", (uintptr_t)&remainder },
  { "strsep",    (uintptr_t)&strsep },
  { "writev",    (uintptr_t)&rd_writev },
  { "iswctype",  (uintptr_t)&iswctype },
  { "wctype",    (uintptr_t)&wctype },
  { "wcsftime",  (uintptr_t)&wcsftime },
  /* rwlocks are lazily heap-allocated by libc_shim.c; leaking one on destroy is harmless. */
  { "pthread_rwlock_destroy", (uintptr_t)&pthread_rwlock_destroy_fake },
  /* Android "potentially blocking region" markers: debug-only annotations, no-ops. */
  { "__google_potentially_blocking_region_begin", (uintptr_t)&rd_stub0 },
  { "__google_potentially_blocking_region_end",   (uintptr_t)&rd_stub0 },
  /* NieR Re[in]carnation 3.7.1 (Unity 2019.4.29f1): imports of libunity / libil2cpp that the
   * Real Drift tables lack. All plain newlib / zlib functions. */
  { "frexpf", (uintptr_t)&frexpf }, { "nearbyintf", (uintptr_t)&nearbyintf },
  { "strpbrk", (uintptr_t)&strpbrk }, { "toupper", (uintptr_t)&toupper },
  { "isgraph", (uintptr_t)&isgraph }, { "islower", (uintptr_t)&islower }, { "isprint", (uintptr_t)&isprint },
  { "iswalpha", (uintptr_t)&iswalpha }, { "iswblank", (uintptr_t)&iswblank }, { "iswcntrl", (uintptr_t)&iswcntrl },
  { "iswdigit", (uintptr_t)&iswdigit }, { "iswlower", (uintptr_t)&iswlower }, { "iswprint", (uintptr_t)&iswprint },
  { "iswpunct", (uintptr_t)&iswpunct }, { "iswspace", (uintptr_t)&iswspace }, { "iswupper", (uintptr_t)&iswupper },
  { "iswxdigit", (uintptr_t)&iswxdigit },
  { "inflateInit_", (uintptr_t)&inflateInit_ }, { "zlibVersion", (uintptr_t)&zlibVersion },
  /* nier_nx: imports of libgrpc_csharp_ext.so the tables lack (sockets: nx_net.c). */
  { "eventfd", (uintptr_t)&nx_net_eventfd }, { "eventfd_read", (uintptr_t)&nx_net_eventfd_read },
  { "eventfd_write", (uintptr_t)&nx_net_eventfd_write }, { "gai_strerror", (uintptr_t)&nx_net_gai_strerror },
  { "asprintf", (uintptr_t)&rd_asprintf }, { "perror", (uintptr_t)&perror }, { "strtok", (uintptr_t)&strtok },
};
int rd_dynlib_numfunctions = (int)(sizeof(rd_dynlib_functions) / sizeof(rd_dynlib_functions[0]));
