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

const char *bunker_nx_apply(const char *folder, int fps, int size, int effects_off);   /* display_patch.c's tail */

void nier_bunker_patches_apply(void) {
  debug_log_flush();
  const char *result = bunker_nx_apply(NIER_BUNKER_FOLDER, config.high_frame_rate ? 60 : 0, 0, 0);
  debugPrintf("[bunker] game patches: %s (%s frames a second)\n", result && result[0] ? result : "applied",
              config.high_frame_rate ? "60" : "30");
}
#else
typedef int nier_bunker_nx_unused;
#endif
