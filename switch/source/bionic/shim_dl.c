/* shim_dl.c -- dlopen/dlsym over the modules that are already loaded (there is no real
 * dynamic loading); also where il2cpp_add_internal_call is swapped for the icall override
 * wrapper and il2cpp_gc_collect for the one that runs with the GC on (rd_gcload.h).
 *
 * Split out of libc_shim.c, forked from badpiggies_nx by ChanseyIsTheBest
 * (https://github.com/ChanseyIsTheBest/badpiggies_nx, commit 7726be3); changed for realdrift_nx.
 * MIT (see LICENSE). */
#define _GNU_SOURCE

#include <string.h>
#ifdef NIER_EMU
#include <switch.h>
#endif

#include "nier_server.h"
#include "nier_field_cache.h"
#include "nier_firebase.h"
#include "nier_avpro.h"
#include "util.h"
#include "imports.h"
#include "libc_shim.h"
#include "unity_input_hook.h"   /* nx_input_icall_table */
#include "rd_smoke.h"          /* rd_smoke_icall_table */
#include "rd_menu.h"           /* rd_menu_icall_table */
#include "egl.h"
#include "rd_gcload.h"          /* rd_gcload_wrap */
#include "config.h"
#include "rd_platform.h"        /* rd_now_ns */


// ---------------------------------------------------------------------------
// dlopen/dlsym over the already-loaded modules (no real dynamic loading).
// dlsym lets the engine look up its own exports / our shims.
// ---------------------------------------------------------------------------

#ifdef NIER_EMU
/* The synchronous image size lookup at startup polls get_isDone in a
 * loop. On an emulated core this can starve the request thread forever.
 * Keep Unity's result and let the I/O thread run between retries. */
static int (*request_done)(void *);
static int boot_request_done(void *request) {
  int done = request_done(request);
  if (!done && port_frame_count() < 4) svcSleepThread(500000);
  return done;
}
static const rd_icall_override request_calls[] = {
  {"UnityEngine.Networking.UnityWebRequest::get_isDone", boot_request_done, (void **)&request_done},
  {"UnityEngine.Networking.UnityWebRequest::get_isDone()", boot_request_done, (void **)&request_done},
  {NULL, NULL, NULL}
};
#endif

void *dlopen_fake(const char *name, int flags) {
  (void)flags; debugPrintf("dlopen(%s)\n", name ? name : "(self)");
  return (void *)0x1;
}
int dlclose_fake(void *h) { (void)h; return 0; }
const char *dlerror_fake(void) { return NULL; }
/* config.txt debug_load: the liveness walks (UnloadUnusedAssets), timed. The walk from one
 * root runs once per root, so those are summed and logged with the next walk from statics. */
static void (*real_liveness_statics)(void *state);
static void (*real_liveness_root)(void *root, void *state);
static uint64_t g_root_ns; static unsigned g_root_calls;
static void timed_liveness_statics(void *state) {
  const uint64_t t0 = rd_now_ns();
  real_liveness_statics(state);
  const uint64_t ns = rd_now_ns() - t0;
  debugPrintf("[liveness] from statics %.2f ms; from roots %.2f ms in %u walks since the last\n",
              (double)ns / 1e6, (double)g_root_ns / 1e6, g_root_calls);
  g_root_ns = 0; g_root_calls = 0;
}
static void timed_liveness_root(void *root, void *state) {
  const uint64_t t0 = rd_now_ns();
  real_liveness_root(root, state);
  g_root_ns += rd_now_ns() - t0; g_root_calls++;
}

void *dlsym_fake(void *handle, const char *symbol) {
  (void)handle;
  if (!symbol) return NULL;
  /* 1) a real export from a loaded module (il2cpp/unity/main) */
  void *p = so_resolve_external(symbol);
  /* Libunity registers engine icalls through il2cpp_add_internal_call; hand it
   * our wrapper so UnityEngine.Input icalls are replaced and the particle Emit icall is
   * wrapped by name (rd_icall.h). */
  if (p && !strcmp(symbol, "il2cpp_add_internal_call")) {
    static const rd_icall_override *tables[5];
    tables[0] = nx_input_icall_table();
    tables[1] = rd_smoke_icall_table();
    tables[2] = rd_menu_icall_table();
    tables[3] = nier_field_cache_icalls();
#ifdef NIER_EMU
    tables[4] = request_calls;
#endif
    rd_icall_setup(tables, sizeof tables / sizeof tables[0], (rd_add_icall_fn)p);
    debugPrintf("[input] dlsym(il2cpp_add_internal_call) -> icall override wrapper\n");
    return (void *)rd_add_internal_call;
  }
  /* The engine's collections (UnloadUnusedAssets on scene loads) run although the loader
   * keeps the GC off in play (rd_gcload.h). */
  if (p && !strcmp(symbol, "il2cpp_gc_collect")) {
    debugPrintf("[gc] dlsym(il2cpp_gc_collect) -> collect with the GC on for it\n");
    return rd_gcload_wrap(p);
  }
  /* debug_load: how long the engine's "which assets are still used" walks take */
  if (p && config.debug_load && !strcmp(symbol, "il2cpp_unity_liveness_calculation_from_statics")) {
    real_liveness_statics = p; return (void *)timed_liveness_statics;
  }
  if (p && config.debug_load && !strcmp(symbol, "il2cpp_unity_liveness_calculation_from_root")) {
    real_liveness_root = p; return (void *)timed_liveness_root;
  }
  if (p) return nier_server_wrap_export(symbol, p);   /* nier_nx: gRPC channel targets */
  /* 2) one of our libc/GLES/EGL shims (the engine dlopen()s libGLESv2.so etc.
   *    and dlsym()s glGetString/glGetIntegerv, which are shims, not exports) */
  uintptr_t shim = dynlib_find_export(symbol);
  if (shim && !strncmp(symbol, "gl", 2)) shim = (uintptr_t)egl_wrap_gl(symbol, (void *)shim);
  if (shim) { debugPrintf("dlsym(%s) -> %p [shim]\n", symbol, (void *)shim); return (void *)shim; }
  /* 3) the full GLES/EGL API (~150 entry points) lives in mesa, beyond our
   *    static table -- resolve any gl or egl symbol via eglGetProcAddress. */
  if (!strncmp(symbol, "gl", 2) || !strncmp(symbol, "egl", 3)) {
    p = egl_GetProcAddress_timed(symbol);
    if (p) { debugPrintf("dlsym(%s) -> %p [egl]\n", symbol, p); return p; }
  }
  { void *fb = nier_firebase_lookup(symbol); if (fb) return fb; }   /* nier_nx */
  { void *av = nier_avpro_lookup(symbol); if (av) return av; }      /* nier_nx: libAVProLocal.so */
  debugPrintf("dlsym(%s) -> NULL\n", symbol);
  return NULL;
}
