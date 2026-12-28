/* main.c -- Real Drift (realdrift_nx) Nintendo Switch loader: entry point and render loop.
 *
 * Target: rd_game.h (Real Drift 5.0.8, Unity 2018.4.14f1 / IL2CPP, arm64-v8a). Loads libmain +
 * libunity + libil2cpp from the game folder, resolves their imports against Switch
 * implementations (imports.c, unity_imports.c, rd_imports.c), and drives the lifecycle the Java
 * UnityPlayer normally runs (JNI_OnLoad -> initJni -> surface -> resume/focus -> render loop).
 * The UnityPlayer natives are recovered BY NAME from libunity's RegisterNatives table
 * (jni_fake.c); engine patches find their sites by instruction pattern (rd_patches.c).
 * Game data is read straight from base.apk and the OBB (unity_jni.c, rd_zip.c).
 *
 * main() is a list of boot steps (boot_* below); the memory layout set up before it runs is in
 * mem_layout.c.
 *
 * Forked from badpiggies_nx by ChanseyIsTheBest (https://github.com/ChanseyIsTheBest/badpiggies_nx,
 * commit 7726be3), from the colorsheep_nx / laytonbmr_nx so-loader lineage. MIT (see LICENSE). */
#include <dirent.h>
#include <string.h>
#include <strings.h>

#include "nier_padnative.h"
#include "nier_server.h"
#include "nx_net.h"
#ifdef NIER_STANDALONE
#include "nx_package.h"
#include "nx_programs.h"
#endif
#include "nier_overrides.h"
#include "nier_symdump.h"
#include "nier_probe.h"
#include "config.h"
#include "rd_il2cpp.h"
#include "rd_platform.h"
#include "rd_statcache.h"
#include "rd_patches.h"
#include "nier_bunker_nx.h"
#include "rd_sleek.h"
#include "rd_menu.h"
#include "rd_offline.h"
#include "rd_render.h"
#include "rd_player.h"
#include "rd_fsdeny.h"
#include "libc_shim.h"
#include "nx_fonts.h"
#include "util.h"
#include "error.h"
#include "imports.h"
#include "jni_fake.h"
#include "android_native_unity.h"
#include "opensles.h"
#include "unity_entrypoints.h"
#include "unity_input_hook.h"
#include "rd_gpuwait.h"

volatile uint64_t g_rd_frame_start_ns = 0;   /* Read by rd_patches.c clock thread */
volatile int      g_rd_in_frame = 0;

#include "diag.h"
#include "nx_crash_handler.h"
#include "unity_jni.h"
#include "nier_webpage.h"
#include "rd_perfstat.h"
#include "rd_gcbridge.h"
#include "mem_layout.h"
#include "nx_shader_cache.h"
#include "rd_memwatch.h"
#include "rd_racemusic.h"
#include "rd_loadprof_hook.h"
#include "rd_thrstat_hook.h"
#include "unity_softinput.h"
#include <malloc.h>

#ifdef NIER_EMU
/* libnx stores tls_tp at TLS+0x1f8. Ryujinx 1.4 also looks there for a
 * Nintendo ThreadType and tries to follow its name pointer on scheduling.
 * Keep that probe on zero bytes even when library TLS or long file paths
 * change. This must be first in .tdata, before the libraries and .tbss. */
static __thread unsigned char nx_homebrew_tls[0x1b0]
    __attribute__((section(".tdata"), used)) = {0};
#endif

int g_nier_frame;   /* frame counter for the bring-up probes */
so_module main_mod, unity_mod, il2cpp_mod;
static so_module grpc_mod;      /* the game's gRPC library; absent = offline */
static int g_have_grpc;
static so_module fastaes_mod;   /* the asset system's AES library; absent = no downloaded assets */
static int g_have_fastaes;

/* Strong override of nx_crash_handler.c's weak stub: name addresses that fall inside
 * our loaded .so images (creport can't, since they aren't real modules). */
int crash_resolve_module(uintptr_t addr, char *name_out, size_t name_cap, uintptr_t *base_out) {
  const struct { const char *n; so_module *m; } mods[] = {
    { RD_LIB_MAIN, &main_mod }, { RD_LIB_UNITY, &unity_mod }, { RD_LIB_IL2CPP, &il2cpp_mod },
    { RD_LIB_GRPC, &grpc_mod }, { RD_LIB_FASTAES, &fastaes_mod },
  };
  for (unsigned i = 0; i < sizeof(mods)/sizeof(*mods); i++) {
    uintptr_t b = (uintptr_t)mods[i].m->load_virtbase;
    if (b && addr >= b && addr < b + mods[i].m->load_size) {
      snprintf(name_out, name_cap, "%s", mods[i].n);
      *base_out = b;
      return 1;
    }
  }
  return 0;
}


/* audio warmup gate for opensles.c (frames since boot) */
static volatile uint32_t g_frame_count = 0;
uint32_t port_frame_count(void) { return g_frame_count; }

/* rd_il2cpp_load lookup: an export of libil2cpp (mod is its so_module), or NULL. */
static void *il2cpp_sym(void *mod, const char *name) {
  return (void *)so_try_find_addr_rx((so_module *)mod, name);
}
void *nier_il2cpp_symbol(const char *name) { return il2cpp_sym(&il2cpp_mod, name); }
/* Logs an il2cpp API function libil2cpp does not export (the hooks needing it stay off). */
static void il2cpp_sym_missing(const char *name) {
  debugPrintf("[boot] WARNING: %s not exported by " RD_LIB_IL2CPP "\n", name);
}

/* Fatal unless the process may map code memory and change its permissions (needs the right
 * launch mode / NPDM). */
static void check_syscalls(void) {
  if (!envIsSyscallHinted(0x77)) fatal_error("svcMapProcessCodeMemory is unavailable.");
  if (!envIsSyscallHinted(0x78)) fatal_error("svcUnmapProcessCodeMemory is unavailable.");
  if (!envIsSyscallHinted(0x73)) fatal_error("svcSetProcessMemoryPermission is unavailable.");
  if (envGetOwnProcessHandle() == INVALID_HANDLE)
    debugPrintf("[boot] no own-process handle from the loader env: using the current-process pseudo-handle\n");
}

/* ==========================================================================
 * Game data layout and module loading.
 * ========================================================================== */

/* The game data is read straight from the original files: Unity opens
 * base.apk (getPackageCodePath, rd_apkpath.h) and the OBB (getObbDir()/main.<versionCode>.
 * <package>.obb, getObbDir() == RD_GAME_HOME) as ZIPs, and the fake AssetManager serves
 * assets/ from base.apk (rd_zip.c). Nothing has to be extracted onto the SD card. */
static void check_data(void) {
  const char *files[] = {
    RD_LIB_MAIN, RD_LIB_UNITY, RD_LIB_IL2CPP,
    RD_BASE_APK_NAME,   /* NieR has no OBB */
  };
  char path[RD_PATH_MAX];
  struct stat st;
  for (unsigned i = 0; i < sizeof(files)/sizeof(*files); i++) {
    snprintf(path, sizeof path, "%s/%s", RD_GAME_HOME, files[i]);
    if (stat(path, &st) < 0)
      fatal_error("Missing data file:\n%s\nCheck your SD card layout (see README.md).\n"
                  "Run tools/stage_sd.py to assemble it from your own APK and OBB.", files[i]);
  }
}

/* Loads a game library from the game folder into the next part of the .so region and resolves
 * its imports; 0 or -1. */
static int load_module(so_module *mod, const char *name) {
  char path[RD_PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", RD_GAME_HOME, name);
  if (so_load(mod, path, heap_so_base, heap_so_limit) < 0)
    return -1;
  size_t used = ALIGN_MEM(mod->load_size, 0x1000);
  heap_so_base = (char *)heap_so_base + used;
  heap_so_limit -= used;
  nx_resolve_imports(mod);
  return 0;
}


/* engine entry points (resolved by name from RegisterNatives, post-JNI_OnLoad) */
static fn_initJni  Unity_initJni;
static fn_gfxstate Unity_nativeRecreateGfxState;
static fn_v        Unity_nativeSendSurfaceChanged;
static fn_z        Unity_nativeRender;
static fn_v        Unity_nativeResume;
static fn_vz       Unity_nativeFocusChanged;
static fn_v        Unity_nativeDone;           /* ()V in 2018.4 */

/* Save persistence: commit pending SD writes (prefs.kv) when the app loses focus or exits,
 * besides the periodic flush in the render loop. */
static AppletHookCookie g_applet_cookie;
static void nx_applet_hook(AppletHookType hook, void *param) {
  (void)param;
  if (hook == AppletHookType_OnFocusState || hook == AppletHookType_OnExitRequest)
    nx_sd_flush();
}

/* The engine-facing objects built by the fake JNI (jni_fake.c, unity_glue.c). */
extern void *fake_env, *fake_unityplayer_thiz, *fake_context_obj, *fake_surface_obj;
extern void *fake_vm;

/* The main thread runs the init arrays and the engine lifecycle with this bionic TLS block. */
static uint8_t main_tls[BIONIC_TLS_SIZE] __attribute__((aligned(16)));

/* ---- boot steps, in the order main() runs them ----------------------------------------- */

/* Title override leaves the cwd at the .nro folder or the SD root; Unity reads many files by
 * relative path, so chdir into RD_GAME_HOME. */
static void boot_enter_game_folder(void) {
  char cwd[256] = {0};
  getcwd(cwd, sizeof cwd);
  int rc = chdir(RD_GAME_HOME);
  struct stat st;
  int reach_apk = stat(RD_BASE_APK_NAME, &st) == 0;
  int reach_obb = stat(RD_GAME_OBB_NAME, &st) == 0;
  debugPrintf("[boot] cwd '%s' -> chdir(%s)=%d; reachable(rel): %s=%d %s=%d\n",
              cwd, RD_GAME_HOME, rc, RD_BASE_APK_NAME, reach_apk, RD_GAME_OBB_NAME, reach_obb);
}

/* config.txt: read it, or write it with defaults on first run / after a schema change. */
static void boot_read_config(void) {
  const char *cfg = RD_GAME_HOME "/" RD_CONFIG_FILE;
  if (read_config(cfg) != 0) write_config(cfg);
  rd_fsdeny_set_analytics(config.offline_ui);          /* no Unity Analytics queue on the SD */
}

/* Render resolution (config.txt render_resolution, rd_perf.h): auto = 720p handheld /
 * 1080p docked, chosen once at boot. Touch follows it (nx_pointer scales the panel). The same
 * mode picks the *_handheld / *_docked graphics keys (rd_settings_use_mode). */
static void boot_pick_resolution(void) {
  const int docked = appletGetOperationMode() == AppletOperationMode_Console;
  rd_pick_resolution(config.render_res, docked, &screen_width, &screen_height);
  /* nier_nx: the game sets 1280x720 itself (Screen.SetResolution) and takes touches in that
   * space, so the surface is that size in both modes; the console scales it when docked. */
  screen_width = 1280; screen_height = 720;
  rd_settings_use_mode(&config, docked);                 /* *_handheld / *_docked keys */
  debugPrintf("[gfx] graphics (%s keys): anisotropic %d, bloom %d, vignette %d, MSAA %d\n",
              docked ? "docked" : "handheld", config.anisotropic_filtering, config.ge_bloom,
              config.ge_vignette, config.ge_antialiasing);
  debugPrintf("[gfx] boot mode=%s render=%dx%d (render_resolution); touch x%.2f/%.2f\n",
              appletGetOperationMode() == AppletOperationMode_Console ? "DOCKED" : "HANDHELD",
              screen_width, screen_height,
              (double)screen_width / RD_TOUCH_PANEL_W, (double)screen_height / RD_TOUCH_PANEL_H);
}

/* Sweep Unity's case-sensitivity probe files: CASESENSITIVETEST<guid> strays from older
 * builds, plus the single hidden scratch the probe is now redirected to (shim_fs_path.c
 * casetest_redirect). Prevents junk accumulating on the SD card each launch. */
static void boot_sweep_case_probes(void) {
  DIR *dd = opendir(RD_GAME_HOME);
  int swept = 0;
  if (dd) {
    struct dirent *de;
    while ((de = readdir(dd))) {
      if (strncasecmp(de->d_name, RD_CASETEST_PREFIX, sizeof RD_CASETEST_PREFIX - 1) == 0 ||
          strcmp(de->d_name, RD_CASETEST_SCRATCH) == 0) {
        char pth[RD_PATH_MAX]; snprintf(pth, sizeof pth, RD_GAME_HOME "/%s", de->d_name);
        if (unlink(pth) == 0) swept++;
      }
    }
    closedir(dd);
  }
  if (swept) debugPrintf("[boot] swept %d case-sensitivity probe file(s)\n", swept);
}

/* Loads libmain, libunity and libil2cpp into the .so region, maps them as code, starts the GC
 * bridge and applies the engine patches. */
static void boot_load_modules(void) {
  debugPrintf("[boot] loading modules...\n");
  if (load_module(&main_mod,   RD_LIB_MAIN)   < 0) fatal_error("Could not load %s", RD_LIB_MAIN);
  if (load_module(&unity_mod,  RD_LIB_UNITY)  < 0) fatal_error("Could not load %s", RD_LIB_UNITY);
  if (load_module(&il2cpp_mod, RD_LIB_IL2CPP) < 0) fatal_error("Could not load %s", RD_LIB_IL2CPP);
  g_il2cpp_base = (uintptr_t)il2cpp_mod.load_virtbase;
  g_il2cpp_size = il2cpp_mod.load_size;
  debugPrintf("[boot] libmain=%p libunity=%p libil2cpp=%p\n",
              main_mod.load_virtbase, unity_mod.load_virtbase, il2cpp_mod.load_virtbase);

  so_finalize(&main_mod);   so_flush_caches(&main_mod);
  so_finalize(&unity_mod);  so_flush_caches(&unity_mod);
  so_finalize(&il2cpp_mod); so_flush_caches(&il2cpp_mod);
  /* nier_nx: the game's gRPC native library. P/Invokes reach it through dlsym, which searches
   * every loaded module. Without the file or the network service the game stays offline. */
  {
    FILE *have = fopen(RD_GAME_HOME "/" RD_LIB_GRPC, "rb");
    if (have) fclose(have);
    if (!have) debugPrintf("[boot] no " RD_LIB_GRPC ": offline\n");
    else if (!nx_net_init()) debugPrintf("[boot] network service unavailable: offline\n");
    else if (load_module(&grpc_mod, RD_LIB_GRPC) < 0) debugPrintf("[boot] could not load " RD_LIB_GRPC ": offline\n");
    else {
      so_finalize(&grpc_mod); so_flush_caches(&grpc_mod);
      g_have_grpc = 1;
      debugPrintf("[boot] " RD_LIB_GRPC "=%p (%zu bytes)\n", grpc_mod.load_virtbase, grpc_mod.load_size);
    }
  }
  /* nier_nx: Octo decrypts what it downloads with the P/Invokes of this small library. */
  {
    FILE *have = fopen(RD_GAME_HOME "/" RD_LIB_FASTAES, "rb");
    if (have) fclose(have);
    if (!have) debugPrintf("[boot] no " RD_LIB_FASTAES ": downloaded assets cannot be read\n");
    else if (load_module(&fastaes_mod, RD_LIB_FASTAES) < 0) debugPrintf("[boot] could not load " RD_LIB_FASTAES "\n");
    else {
      so_finalize(&fastaes_mod); so_flush_caches(&fastaes_mod);
      g_have_fastaes = 1;
      debugPrintf("[boot] " RD_LIB_FASTAES "=%p (%zu bytes)\n", fastaes_mod.load_virtbase, fastaes_mod.load_size);
    }
  }
#ifdef NIER_STAGE1
  /* nier_nx stage 1: the three libraries are loaded, relocated and mapped executable. Report
   * and stop before anything Real Drift / Unity 2018.4 specific (GC bridge, engine patches). */
  {
    extern int g_so_unresolved_total;
    fn_jnionload onload = (fn_jnionload)so_try_find_addr_rx(&unity_mod, "JNI_OnLoad");
    uint32_t first = onload ? *(const uint32_t *)(uintptr_t)onload : 0;
    debugPrintf("[stage1] sizes: libmain=%zu libunity=%zu libil2cpp=%zu bytes\n",
                main_mod.load_size, unity_mod.load_size, il2cpp_mod.load_size);
    debugPrintf("[stage1] libunity JNI_OnLoad=%p first insn=0x%08x\n", (void *)onload, first);
    debugPrintf("[stage1] RESULT unresolved imports total=%d\n", g_so_unresolved_total);
    debug_log_flush();
    extern void NX_NORETURN __libnx_exit(int rc);
    __libnx_exit(0);
  }
#endif
  /* Reads libil2cpp code, so only after so_finalize() mapped it at
   * load_virtbase (run 09 faulted calling this right after so_load). */
  rd_gc_bridge_init(&il2cpp_mod);
  debugPrintf("[boot] modules finalized + flushed\n");

  /* Engine patches (rd_patches.c), found by instruction pattern. */
  {
    int total = 0;
    int n = rd_install_engine_patches((uintptr_t)unity_mod.load_virtbase, &total);
    debugPrintf("[boot] engine patches applied: %d/%d\n", n, total);
  }
  {
    int total = 0;
    int n = nier_install_overrides((uintptr_t)il2cpp_mod.load_virtbase, &total);
    debugPrintf("[boot] game overrides applied: %d/%d\n", n, total);
  }
#ifdef NIER_EMU
  nier_probes_install((uintptr_t)il2cpp_mod.load_virtbase, il2cpp_mod.load_size);
#endif
}

/* Runs the libraries' constructors (with the main thread's bionic TLS installed). */
static void boot_run_init_arrays(void) {
  install_bionic_tls(main_tls);
  debugPrintf("[boot] running init arrays...\n");
  so_execute_init_array(&main_mod);
  so_execute_init_array(&unity_mod);
  so_execute_init_array(&il2cpp_mod);
#ifdef NIER_BUNKER_PATCHES
  /* Bunker's game patches (nier_bunker_nx.c): after the library's own initialisers, before the
   * engine starts it, as on Android. */
  nier_bunker_patches_apply();
#endif
  if (g_have_grpc) so_execute_init_array(&grpc_mod);
  if (g_have_fastaes) so_execute_init_array(&fastaes_mod);
  so_free_temp(&main_mod); so_free_temp(&unity_mod); so_free_temp(&il2cpp_mod);
  debugPrintf("[boot] init arrays done\n");
}

/* The fake JNI world, the engine-facing objects, the window size and HID input. */
static void boot_jni_and_input(void) {
  jni_init();
  unity_environment_init(RD_GAME_HOME);
  rd_player_boot();                                        /* name / country into the prefs */
  android_native_update_mode();
  android_native_input_init();
  debugPrintf("[boot] jni + env + hid ready\n");
}

/* JNI_OnLoad of libunity (registers the UnityPlayer natives) and of libil2cpp. */
static void boot_jni_onload(void) {
  /* Call libunity's real JNI_OnLoad(fake_vm) FIRST (exported symbol): runs
   * jni::Initialize() (caches the JavaVM) AND registers the UnityPlayer natives,
   * which our fake RegisterNatives captures for by-name resolution below. */
  {
    fn_jnionload Unity_JNI_OnLoad =
      (fn_jnionload)so_try_find_addr_rx(&unity_mod, "JNI_OnLoad");
    if (!Unity_JNI_OnLoad) fatal_error("libunity JNI_OnLoad not found");
    debugPrintf("[boot] calling libunity JNI_OnLoad(fake_vm)...\n");
    int jver = Unity_JNI_OnLoad(fake_vm, NULL);
    debugPrintf("[boot] JNI_OnLoad returned 0x%x\n", jver);
  }

  /* Register the JavaVM with the il2cpp runtime by calling libil2cpp's exported JNI_OnLoad by
   * name (version-proof, unlike hard-coding the RVAs of its two VM globals). */
  {
    fn_jnionload Il2cpp_JNI_OnLoad =
      (fn_jnionload)so_try_find_addr_rx(&il2cpp_mod, "JNI_OnLoad");
    if (Il2cpp_JNI_OnLoad) {
      debugPrintf("[boot] calling libil2cpp JNI_OnLoad(fake_vm)...\n");
      Il2cpp_JNI_OnLoad(fake_vm, NULL);
    } else {
      debugPrintf("[boot] WARNING: libil2cpp JNI_OnLoad not found (managed JNI may fail)\n");
    }
  }
}

/* The UnityPlayer natives the lifecycle needs, by name. */
static void boot_resolve_natives(void) {
  /* Resolve the UnityPlayer natives BY NAME from the captured RegisterNatives table. */
  #define RESOLVE_NATIVE(var, cast, name) do {                         \
      var = (cast)jni_lookup_unity_native(name);                       \
      if (!(var)) fatal_error("UnityPlayer native not captured: %s", name); \
    } while (0)
  RESOLVE_NATIVE(Unity_initJni,                  fn_initJni,  RD_NATIVE_initJni);
  RESOLVE_NATIVE(Unity_nativeRecreateGfxState,   fn_gfxstate, RD_NATIVE_nativeRecreateGfxState);
  RESOLVE_NATIVE(Unity_nativeSendSurfaceChanged, fn_v,        RD_NATIVE_nativeSendSurfaceChanged);
  RESOLVE_NATIVE(Unity_nativeRender,             fn_z,        RD_NATIVE_nativeRender);
  RESOLVE_NATIVE(Unity_nativeResume,             fn_v,        RD_NATIVE_nativeResume);
  RESOLVE_NATIVE(Unity_nativeFocusChanged,       fn_vz,       RD_NATIVE_nativeFocusChanged);
  RESOLVE_NATIVE(Unity_nativeDone,               fn_v,        RD_NATIVE_nativeDone);
  #undef RESOLVE_NATIVE
  debugPrintf("[boot] natives resolved (initJni=%p render=%p)\n",
              (void *)Unity_initJni, (void *)Unity_nativeRender);
}

/* What the Java UnityPlayer does on start: initJni, surface, resume, focus. */
static void boot_start_unity(void) {
  /* initJni is 3-ARG (env,thiz,Context) in 2018.4 (unity_entrypoints.h). */
  debugPrintf("[boot] initJni(ctx)...\n");
  Unity_initJni(fake_env, fake_unityplayer_thiz, fake_context_obj);
  debugPrintf("[boot] nativeRecreateGfxState...\n");
  Unity_nativeRecreateGfxState(fake_env, fake_unityplayer_thiz, 0, fake_surface_obj);
  Unity_nativeSendSurfaceChanged(fake_env, fake_unityplayer_thiz);
  debugPrintf("[boot] surface changed; resume + focus\n");

  Unity_nativeResume(fake_env, fake_unityplayer_thiz);
  Unity_nativeFocusChanged(fake_env, fake_unityplayer_thiz, 1 /* hasFocus */);
  debugPrintf("[boot] resumed + focus=true\n");
}

/* debug_mem: the managed (Boehm) heap for the "[mem]" line, through the il2cpp API. */
static void memwatch_gc(rd_memstat *s) {
  if (!g_il2cpp.gc_get_heap_size || !g_il2cpp.gc_get_used_size || !g_il2cpp.gc_is_disabled)
    return;
  s->gc_heap = (uint64_t)g_il2cpp.gc_get_heap_size();
  s->gc_used = (uint64_t)g_il2cpp.gc_get_used_size();
  s->gc_state = g_il2cpp.gc_is_disabled() ? RD_MEM_GC_OFF : RD_MEM_GC_ON;
}

/* Before the first nativeRender: GC off (its stop-the-world needs signals Horizon lacks). It
 * stays off in play; the collections the engine asks for still run (rd_gcload.h). */
static void boot_disable_gc(void) {
  /* nier_nx: the collector stays on. The stop-the-world bridge stops threads without signals
   * (rd_gcbridge_hook.c), and with collection off the game's garbage filled the heap: 2.4 GB
   * in use by the second story scene, then allocations failed in whatever asked next. */
  if (rd_gc_bridge_ok()) { debugPrintf("[boot] GC left on (stop-the-world bridge armed)\n"); return; }
  /* CRITICAL ORDER: disable the Boehm GC + install the clock BEFORE the first
   * nativeRender. First-frame managed allocs can trigger a GC whose stop-the-world
   * uses POSIX signals Switch never delivers -> nativeRender would never return. */
  {
    typedef void (*fn_set_mode)(int);
    typedef void (*fn_void)(void);
    fn_set_mode il2cpp_gc_set_mode = (fn_set_mode)so_try_find_addr_rx(&il2cpp_mod, "il2cpp_gc_set_mode");
    fn_void     il2cpp_gc_disable  = (fn_void)    so_try_find_addr_rx(&il2cpp_mod, "il2cpp_gc_disable");
    if (il2cpp_gc_set_mode) { il2cpp_gc_set_mode(1); debugPrintf("[boot] il2cpp_gc_set_mode(DISABLED)\n"); }
    else debugPrintf("[boot] WARNING: il2cpp_gc_set_mode not found\n");
    if (il2cpp_gc_disable)  { il2cpp_gc_disable();   debugPrintf("[boot] il2cpp_gc_disable() -> GC OFF\n"); }
    else debugPrintf("[boot] WARNING: il2cpp_gc_disable not found\n");
  }
}

#ifdef NIER_EMU
/* Count successful game swaps, independently of the number of engine ticks. Include input,
 * pacing, and late frames in the denominator. The old [perf] timer missed all three. */
static void log_cadence(int frame, uint64_t start, uint64_t render, uint64_t done, uint64_t before_sleep) {
  static uint64_t last, input_ns, engine_ns, sleep_ns, worst_ns;
  static unsigned prev, over;
  uint64_t now = rd_now_ns();
  if (!last) last = start;
  input_ns += render - start;
  engine_ns += done - render;
  sleep_ns += now - before_sleep;
  if (now - start > worst_ns) worst_ns = now - start;
  if (now - start >= 20 * RD_NS_PER_MS) over++;
  if (frame % RD_LOG_FRAME_EVERY) return;
  unsigned count = __atomic_load_n(&nx_stat_presents, __ATOMIC_RELAXED);
  double ms = (double)(now - last) / RD_NS_PER_MS;
  double scale = 1.0 / (RD_LOG_FRAME_EVERY * RD_NS_PER_MS);
  debugPrintf("[cadence] frame=%d swaps=%u ms=%.2f fps=%.2f input=%.2f engine=%.2f sleep=%.2f max=%.2f over20=%u\n",
              frame, count - prev, ms, ms > 0 ? (count - prev) * 1000.0 / ms : 0.0,
              input_ns * scale, engine_ns * scale, sleep_ns * scale, (double)worst_ns / RD_NS_PER_MS, over);
  last = now;
  prev = count;
  input_ns = engine_ns = sleep_ns = worst_ns = over = 0;
}
#endif

/* One nativeRender per frame, paced to RD_TARGET_HZ, until the engine or the applet quits.
 * Slow frames log a [perf] line with what happened during them. */
static void run_main_loop(void) {
  int frame = 0;
  uint64_t next_frame_ns = 0;
  next_frame_ns = rd_now_ns();
  while (appletMainLoop() && !jni_quit_requested) {
#ifdef NIER_EMU
    const uint64_t frame_start = rd_now_ns();
#endif
    diag_frame(frame);
#ifdef NIER_BUNKER_PATCHES
    if (frame == 90) nier_bunker_init_followers();
#endif
    g_frame_count++;
    android_native_update_mode();
    android_native_feed_hid();
    /* Time the engine's frame. When one blows the budget, print what happened DURING it --
     * the per-frame delta of the shim counters -- plus whether a finger was down. A tap that
     * hitches will show its own cause here (sd=1 -> an SD commit, mmap=N -> heap growth or a
     * file map, gc=N -> a stop-the-world, open=N -> a burst of file opens). Costs one
     * clock_gettime pair per frame and prints nothing on a healthy frame. */
    if (config.debug_load) rd_loadprof_begin();            /* [load] lines */
    const uint64_t t0 = rd_now_ns();
    unsigned _o0 = nx_stat_open, _c0 = nx_stat_commit, _m0 = nx_stat_mmap, _g0 = nx_stat_gcstop;

    g_rd_frame_start_ns = t0;
    g_rd_in_frame = 1;                                     /* Boost_loading */
    unsigned long long _rb0 = nx_stat_read_bytes, _rn0 = nx_stat_read_ns, _sw0 = nx_stat_swap_ns,
                       _gw0 = nx_stat_glwait_ns, _dq0 = nx_stat_dequeue_ns, _fn0 = nx_stat_fence_ns;
    unity_softinput_frame(fake_env, fake_unityplayer_thiz);   /* a keyboard the game asked for */
    int _alive = Unity_nativeRender(fake_env, fake_unityplayer_thiz);
#ifdef NIER_EMU
    const uint64_t render_end = rd_now_ns();
#endif
    g_rd_in_frame = 0;
    if (!_alive) break;
#ifdef NIER_STANDALONE
    nier_page_frame();
#endif
    rd_menu_frame();                                       /* controller menu navigation */
    rd_offline_frame();                                    /* online features hidden */
    rd_render_frame();                                     /* min_draw_distance, ge_antialiasing */
    rd_sleek_frame();                                      /* ge_bloom, ge_vignette */
    rd_statcache_tick(0);                                  /* the download cache's stat index */

    {
      const uint64_t _ns = rd_now_ns() - t0;
      long _ms = (long)(_ns / RD_NS_PER_MS);
      if (config.debug_mem) rd_memwatch_frame((uint32_t)frame, _ns);   /* [mem] lines */
      if (config.debug_load) rd_loadprof_end(_ns);
      if (config.debug_threads) rd_thrstat_frame(_ns);                 /* [thr] lines */
      if (_ms >= RD_SLOW_FRAME_MS) {
        debugPrintf("[perf] frame %d took %ldms  open=%u sd=%u mmap=%u gc=%u  touch=%d  "
                    "read=%lluKB/%llums swap=%llums gl=%llums deq=%llums fence=%llums\n",
                    frame, _ms,
                    nx_stat_open - _o0, nx_stat_commit - _c0,
                    nx_stat_mmap - _m0, nx_stat_gcstop - _g0,
                    nx_hook_touch_count(),
                    (nx_stat_read_bytes - _rb0) >> 10, (nx_stat_read_ns - _rn0) / RD_NS_PER_MS,
                    (nx_stat_swap_ns - _sw0) / RD_NS_PER_MS,
                    (nx_stat_glwait_ns - _gw0) / RD_NS_PER_MS,
                    (nx_stat_dequeue_ns - _dq0) / RD_NS_PER_MS,
                    (nx_stat_fence_ns - _fn0) / RD_NS_PER_MS);
      }
    }
    if (frame < RD_LOG_FIRST_FRAMES || (frame % RD_LOG_FRAME_EVERY) == 0) {
      /* mallinfo walks the free lists with the allocator locked. */
      if (config.debug_mem || frame < RD_LOG_FIRST_FRAMES) {
        const struct mallinfo mi = mallinfo();
        debugPrintf("[boot] frame %d rendered (heap %u MB in use, %u MB free)\n", frame,
                    (unsigned)((size_t)mi.uordblks >> 20), (unsigned)((size_t)mi.fordblks >> 20));
      } else {
        debugPrintf("[boot] frame %d rendered\n", frame);
      }
    }
    if (frame == 1) debugPrintf("[input] UnityEngine.Input icalls replaced: %d\n", rd_icall_applied());
#ifdef NIER_EMU
    g_nier_frame = frame;
    if (frame % 120 == 0) nx_shader_cache_report();
#ifdef NIER_STANDALONE
    if (frame % 120 == 0) nx_programs_report();
#endif
    nier_probes_frame();
    if (frame == 300) nier_symdump((uintptr_t)il2cpp_mod.load_virtbase, il2cpp_mod.load_size, il2cpp_sym, &il2cpp_mod);
#endif
    if (frame == 1 || (frame > 0 && (frame % RD_CLOCK_LOG_FRAMES) == 0)) rd_log_clocks(frame == 1 ? "start" : "running");
    if ((frame % RD_DRIVE_RETRY_FRAMES) == 0) {
      rd_drive_try_install();
      rd_sleek_try_install();
      rd_menu_try_install();
      rd_racemusic_try_install();
    }
    if (config.debug_audio && (frame % RD_AUDIO_WATCH_FRAMES) == 0) opensles_audio_watch();
    frame++;
    if ((frame % RD_SD_FLUSH_FRAMES) == 0) nx_sd_flush();   /* commit pending saves */
    /* FRAME LIMITER (~60fps). No real display vsync -> pace to 16.6ms so we don't
     * flood the compositor (an unthrottled present flood crashes vi). */
    next_frame_ns += RD_FRAME_NS;
    uint64_t now = rd_now_ns();
#ifdef NIER_EMU
    /* Leave pacing to EGL while frames are arriving. If the renderer
     * stops swapping, retain the cap on nativeRender calls. */
    uint64_t stamp = __atomic_load_n(&nx_pace_present, __ATOMIC_RELAXED);
    if (nx_present_clock && stamp && (stamp >= now || now - stamp < 3 * RD_FRAME_NS))
      next_frame_ns = now;
#endif
    if (now < next_frame_ns) svcSleepThread(next_frame_ns - now);
    /* Keep the original cadence through small scheduling delays. After a
     * load or sustained overrun, never try to present a backlog of frames. */
    else if (now - next_frame_ns > RD_FRAME_NS / 4) next_frame_ns = now;
#ifdef NIER_EMU
    if (config.debug_log) log_cadence(frame, frame_start, t0, render_end, now);
#endif
  }
}

int main(int argc, char *argv[]) {
#ifdef NIER_EMU
  /* Keep the compatibility padding when linking with --gc-sections. */
  __asm__ volatile("" : : "r"(nx_homebrew_tls));
#endif
  (void)argc; (void)argv;
  nx_stat_start_ns = rd_now_ns();                          /* [load] "at" times */
#ifdef NIER_STANDALONE
  mkdir(RD_GAME_HOME, 0777);
#endif
  debugPrintf(RD_LOG_TAG_BANNER " nier_nx start (" RD_GAME_REGION " " RD_GAME_VERSION_NAME ", Unity " RD_UNITY_VERSION ") ===\n");

  boot_enter_game_folder();
  boot_read_config();
#ifdef NIER_BUNKER_PATCHES
  nier_bunker_read_display();
#endif
#ifdef NIER_STANDALONE
  if (!nx_package_start(argc > 0 ? argv[0] : NULL)) return 0;
#endif
  nier_server_init();
  nier_server_patch_metadata(NULL);
  if (config.boost_loading) {                          /* modules, init, JNI: CPU bound */
    cpu_boost(1);
    debugPrintf("[perf] CPU boost ON (boot)\n");
  }
  check_syscalls();
  debugPrintf("[boot] syscalls ok\n");
  mem_log_boot();
  mem_arm_overcommit();
  boot_pick_resolution();

  check_data();
  nx_shader_cache_init(RD_GAME_HOME "/maxwell.cache");
  boot_sweep_case_probes();

  debugPrintf(RD_LOG_TAG_BANNER "== realdrift_nx build %s %s =====\n", __DATE__, __TIME__);
  debugPrintf("[boot] fixes: ftt-stub gc-offsets asset-redirect touch-hooks 1080p rename-posix "
              "map-dedup fd-cache(.so-only) synth-proc-cache cjk-fonts+opendir\n");
  /* Extract the console's shared fonts and expose them where Unity's dynamic font fallback
   * looks (/system/fonts + fonts.xml). MUST run before the modules load: libunity reads the
   * font config while building its fallback list, and an empty list is exactly why the
   * Simplified Chinese banner text rendered blank while the Latin UI was fine. */
#ifndef NIER_EMU      /* the shared fonts need console firmware; stage 1 runs in an emulator without it */
  nx_fonts_init(RD_GAME_HOME);
#endif

  boot_load_modules();
  boot_run_init_arrays();
  boot_jni_and_input();
  install_bionic_tls(main_tls);
  boot_jni_onload();
  boot_resolve_natives();
  install_bionic_tls(main_tls);
  boot_start_unity();

  appletHook(&g_applet_cookie, nx_applet_hook, NULL);
  boot_disable_gc();

  /* The exported il2cpp API used by the input/driving/race hooks, resolved once. */
  int il2cpp_missing = rd_il2cpp_load(&g_il2cpp, il2cpp_sym, &il2cpp_mod, il2cpp_sym_missing);
  debugPrintf("[boot] il2cpp API: %d function(s) missing\n", il2cpp_missing);
  rd_memwatch_set_gc(memwatch_gc);

  /* Controller driving + race UI (rd_drive_hook.c) are installed lazily in the loop. */
  rd_start_clock_thread(config.boost_loading);
  debugPrintf("[boot] clock thread started; entering render loop\n");

  diag_thread_register(NULL, 0);
  diag_set_name(NULL, "NX_UIMain");
  diag_watchdog_start();

  run_main_loop();
  jni_quit_requested = 1;
  diag_watchdog_stop();
  nx_shader_cache_close();

#ifdef NIER_STANDALONE
  Unity_nativeFocusChanged(fake_env, fake_unityplayer_thiz, 0);
  Unity_nativeDone(fake_env, fake_unityplayer_thiz);
  unity_prefs_flush();
  nx_sd_flush();
  nx_package_stop();
  nx_sd_flush();
#else
  Unity_nativeDone(fake_env, fake_unityplayer_thiz);
#endif

  debugPrintf("[exit] closing audio\n");
  debug_log_flush();
  opensles_shutdown();
  debugPrintf("[exit] closing runtime\n");
  debug_log_close();
#if defined(NIER_STANDALONE) && defined(NIER_EMU)
  /* A directly booted NRO has no homebrew loader to return control to.
   * Save data and the embedded server have already been closed above. */
  svcExitProcess();
#else
  extern void NX_NORETURN __libnx_exit(int rc);
  __libnx_exit(0);
#endif
  return 0;
}
