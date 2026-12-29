/* nier_bunker_nx.c -- what Bunker's game patches need from Android, on the Switch.
 *
 * Built with BUNKER=<the pinned Bunker checkout> (Makefile): its Android library's patch code
 * (display_patch.c and what it starts) is compiled into the loader, since the same 3.7.1 game
 * code runs here. This file answers for the system under it: finding the game's libraries,
 * writing game code, and the second-screen output that needs Android surfaces. */
#ifdef NIER_BUNKER_PATCHES
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <switch.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include "config.h"
#include "libc_shim.h"
#include "nier_bunker_nx.h"
#include "rd_perf.h"
#include "rd_pacing.h"
#include "rd_il2cpp.h"
#include "so_util.h"
#include "util.h"

/* Bunker's dlfcn.h stand-in (bunker_compat/dlfcn.h). */
typedef struct { const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr; } nx_dl_info;
void *bunker_nx_dlopen(const char *name, int flags);
void *bunker_nx_dlsym(void *handle, const char *name);
int   bunker_nx_dladdr(const void *addr, nx_dl_info *info);
int   bunker_nx_poke(void *at, const void *words, size_t bytes);

extern so_module main_mod, unity_mod, il2cpp_mod;   /* main.c */

/* A game library by name is its module, so a symbol is looked up in that library only (both
 * libmain and libunity export JNI_OnLoad). Anything else is the loader's own lookup. */
void *bunker_nx_dlopen(const char *name, int flags) {
  if (name && strstr(name, "libil2cpp")) return &il2cpp_mod;
  if (name && strstr(name, "libunity")) return &unity_mod;
  if (name && strstr(name, "libmain")) return &main_mod;
  return dlopen_fake(name, flags);
}
void *bunker_nx_dlsym(void *handle, const char *name) {
  if (handle == &il2cpp_mod || handle == &unity_mod || handle == &main_mod)
    return (void *)so_try_find_addr_rx((so_module *)handle, name);
  return dlsym_fake(handle, name);
}

int bunker_nx_dladdr(const void *addr, nx_dl_info *info) {
  so_module *m = so_find_module_by_addr(addr);
  if (!m) return 0;
  info->dli_fname = m->name;
  info->dli_fbase = m->load_virtbase;
  info->dli_sname = NULL;
  info->dli_saddr = NULL;
  return 1;
}

/* Writes game code through the loader's patcher: code pages are never writable in place. */
int bunker_nx_poke(void *at, const void *words, size_t bytes) {
  return so_patch_code(at, words, bytes) ? -1 : 0;
}

/* rename() for Bunker's code (bunker_compat/bunker_nx_compat.h): onto an existing file. */
int bunker_nx_rename(const char *from, const char *to);
int bunker_nx_rename(const char *from, const char *to) {
  if (rename(from, to) == 0) return 0;
  remove(to);
  return rename(from, to);
}

/* newlib has no sysconf: Bunker only asks for the page size. */
long sysconf(int name) { (void)name; return 0x1000; }

/* The second screen (scene_output.c) draws to Android surfaces: there is none here. */
int  scene_output_needed(void);
int  scene_output_hdr(void);
void scene_output_before_screen(GLuint previous);
void scene_output_capture(GLuint framebuffer, int width, int height);
void scene_output_present(EGLDisplay display, EGLSurface surface, GLuint unscaled);
int  scene_output_needed(void) { return 0; }
int  scene_output_hdr(void) { return 0; }
void scene_output_before_screen(GLuint previous) { (void)previous; }
void scene_output_capture(GLuint framebuffer, int width, int height) { (void)framebuffer; (void)width; (void)height; }
void scene_output_present(EGLDisplay display, EGLSurface surface, GLuint unscaled) { (void)display; (void)surface; (void)unscaled; }

#include "nier_bunker_settings.h"
static NierDisplay display;
const char *bunker_nx_apply(const char *folder, const NierDisplay *settings);

int nier_bunker_read_display(void) {
  FILE *file = fopen(NIER_BUNKER_FOLDER "/display.conf", "r");
  display = nier_read_display(file, config.high_frame_rate);
  if (file) fclose(file);
  config.high_frame_rate = display.fps > 30;
  return display.size == 6 ? RD_RES_1080 : RD_RES_720;
}

void nier_bunker_patches_apply(void) {
  debug_log_flush();
  const char *result = bunker_nx_apply(NIER_BUNKER_FOLDER, &display);
  if (result && result[0]) {
    debugPrintf("[bunker] game patches: %s\n", result);
    return;
  }
  if (display.fps == NIER_FPS_UNLIMITED) {
    nx_present_clock = RD_PACE_UNLIMITED;
    debugPrintf("[bunker] game patches: applied (Unlimited)\n");
  } else {
    /* Only replace the clock if the emulator handed pacing to EGL. */
    if (display.fps == 45 && nx_present_clock == RD_PACE_60) nx_present_clock = RD_PACE_45;
    debugPrintf("[bunker] game patches: applied (%d frames a second)\n", display.fps ? display.fps : 30);
  }
}

/* On this Unity build an IL2CPP static field can read as zero until the
 * class constructor runs. Bunker's first high frame rate update needs the
 * initialized movement thresholds for both follower strategies. */
void nier_bunker_init_followers(void) {
  if (!config.high_frame_rate) return;
  void (*init)(void *) = bunker_nx_dlsym(&il2cpp_mod, "il2cpp_runtime_class_init");
  if (!init) return;
  const char *names[] = {"MovementStrategyFollowingActorByAgent", "MovementStrategyAttachingActorByAgent"};
  for (unsigned i = 0; i < 2; i++) {
    void *klass = rd_il2cpp_class(&g_il2cpp, "Assembly-CSharp", "Dark.Animation.Actor.Strategy", names[i]);
    if (klass) init(klass);
  }
}

/* The first wave save builds two type-to-formatter tables. Ask the VM to
 * initialize them on Unity's main thread while the game is still starting.
 * The class names are the same in both editions. No battle, resolver
 * options, snapshot or save objects are needed to build these tables. */
void nier_bunker_init_formatters(void) {
  static const struct { const char *assembly, *ns, *name; } tables[] = {
    { "MessagePack", "MessagePack.Unity", "UnityResolveryResolverGetFormatterHelper" },
    { "Assembly-CSharp", "Dark.Game.TurnBattle.Resolvers", "BattleProgressBinaryResolverGetFormatterHelper" },
  };
  void (*init)(void *) = bunker_nx_dlsym(&il2cpp_mod, "il2cpp_runtime_class_init");
  if (!init || !g_il2cpp.class_get_method_from_name) return;
  for (unsigned i = 0; i < sizeof tables / sizeof tables[0]; ++i) {
    uint64_t start = rd_now_ns();
    void *klass = rd_il2cpp_class(&g_il2cpp, tables[i].assembly, tables[i].ns, tables[i].name);
    if (!klass || !g_il2cpp.class_get_method_from_name(klass, ".cctor", 0)) continue;
    init(klass);
    debugPrintf("[battle] prepared %s in %llu ms\n", tables[i].name,
                (unsigned long long)((rd_now_ns() - start) / RD_NS_PER_MS));
  }
}

/* A global FindObjectsOfType for a script walks thousands of unrelated
 * behaviours. Unity already groups the live pages below window_system,
 * including Mama's notices. Look there at the original poll rate so taps
 * and transitions work even if the controller hasn't moved. Never retain a
 * managed object across frames. Return 0 to use the upstream search. */
static int scoped_components(const char *path, void *type, void **result) {
  static void *(*find)(void *);
  static void *(*components)(void *, void *, uint8_t, uint8_t, uint8_t, uint8_t, void *);
  if (!type || !g_il2cpp.resolve_icall) return 0;
  if (!find) find = g_il2cpp.resolve_icall("UnityEngine.GameObject::Find");
  if (!components) components = g_il2cpp.resolve_icall("UnityEngine.GameObject::GetComponentsInternal");
  if (!find || !components) return 0;
  void *name = g_il2cpp.string_new(path);
  void *root = name ? find(name) : NULL;
  if (!root) return 0;
  *result = components(root, type, 1, 1, 0, 0, NULL);
  return *result != NULL;
}

#define NX_WINDOWS "/containers/window_system"

int bunker_nx_page(void *klass, void *summons, void *quests, void **result) {
  if (!klass || (klass != summons && klass != quests)) return 0; /* dialogs use another root */
  void *type = g_il2cpp.type_get_object(g_il2cpp.class_get_type(klass));
  void *pages;
  if (!scoped_components(NX_WINDOWS, type, &pages)) return 0;
  uint32_t n = g_il2cpp.array_length(pages);
  if (n > 1) return 0; /* preserve Unity's choice if multiple copies are open */
  *result = n ? rd_il2cpp_array_at(pages, 0) : NULL;
  return 1;
}

int bunker_nx_indicators(void *type, void **result) {
  return scoped_components(NX_WINDOWS, type, result);
}

/* Background controller scans only. A real button press still performs
 * the original ordered search when deciding which object to act on. */
int bunker_nx_controls(const char *name, void *type, void **result) {
  if (!strcmp(name, "FooterAction") || !strcmp(name, "AccessIconAction"))
    return scoped_components("/containers/headupdisplay", type, result);
  if (!strcmp(name, "BattleSystemMenuPresenter") || !strcmp(name, "VariableChoicesParameter") ||
      !strcmp(name, "PopoverAction") || !strcmp(name, "AttributePopoverAction"))
    return scoped_components("/containers", type, result);
  return 0;
}
#else
typedef int nier_bunker_nx_unused;
#endif
