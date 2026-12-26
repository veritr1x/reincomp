/* egl.c -- EGL/GLES glue between the engine and switch-mesa: the window surface kept alive and
 * sized, the eglSwapBuffers wrapper (FPS counter and cursor overlay, swap timing), and timed
 * wrappers for the GL calls that can wait for the GPU (counted for the [perf] log).
 * Split out of imports.c, forked from badpiggies_nx by ChanseyIsTheBest
 * (https://github.com/ChanseyIsTheBest/badpiggies_nx, commit 7726be3); extended for realdrift_nx.
 * MIT (see LICENSE). */
#define _GNU_SOURCE

#include <string.h>
#include <switch.h>
#include <stdlib.h>
#include <stdio.h>
#include "nier_bunker_nx.h"
#include "nx_pointer.h"
#include "rd_fps.h"
#include "rd_platform.h"

#include "config.h"
#include "rd_menu.h"
#include "egl.h"
#include "android_native_unity.h"
#include "rd_perfstat.h"
#include "rd_gldebug_gl.h"
#include "rd_gltrace_gl.h"
#include "rd_memwatch.h"
#include "rd_etc2bc_gl.h"
#include "rd_eglcfg.h"
#include "rd_aniso_gl.h"
#include "util.h"

// ---------------------------------------------------------------------------
// EGL surface-size fixup
// ---------------------------------------------------------------------------

// switch-mesa returns 0 for EGL_WIDTH/EGL_HEIGHT on the window surface even
// though it renders full-screen; the engine trusts that and sets a 0x0 viewport
// (nothing draws). Hand back the real panel size instead.
EGLBoolean egl_QuerySurface_log(EGLDisplay d, EGLSurface s, EGLint attr, EGLint *val) {
  EGLBoolean r = eglQuerySurface(d, s, attr, val);
  if (val) {
    if (attr == 0x3057 /*EGL_WIDTH*/  && *val <= 0) { *val = screen_width;  r = EGL_TRUE; }
    if (attr == 0x3056 /*EGL_HEIGHT*/ && *val <= 0) { *val = screen_height; r = EGL_TRUE; }
  }
  return r;
}

// ---------------------------------------------------------------------------
// config.txt ge_antialiasing: a multisampled window
// ---------------------------------------------------------------------------

/* Logs the sample count of up to RD_EGL_LOG_CONFIGS of the configs mesa returned. */
#define RD_EGL_LOG_CONFIGS 4
static void log_configs(EGLDisplay d, const EGLConfig *cfg, EGLint n) {
  for (EGLint i = 0; cfg && i < n && i < RD_EGL_LOG_CONFIGS; i++) {
    EGLint samples = -1, buffers = -1;
    eglGetConfigAttrib(d, cfg[i], RD_EGL_SAMPLES, &samples);
    eglGetConfigAttrib(d, cfg[i], RD_EGL_SAMPLE_BUFFERS, &buffers);
    debugPrintf("[egl]   config %d: samples %d, sample buffers %d\n", (int)i, (int)samples,
                (int)buffers);
  }
}

EGLBoolean egl_ChooseConfig_msaa(EGLDisplay d, const EGLint *al, EGLConfig *cfg, EGLint size,
                                 EGLint *num) {
  const int asked = (int)rd_egl_attrib(al, RD_EGL_SAMPLES, 0);
  if (config.ge_antialiasing > 0) {
    EGLint ms[RD_EGL_ATTRIBS_MAX];
    if (rd_egl_attribs_samples(al, ms, RD_EGL_ATTRIBS_MAX, config.ge_antialiasing)) {
      EGLint n = 0;
      const EGLBoolean r = eglChooseConfig(d, ms, cfg, size, &n);
      debugPrintf("[egl] eglChooseConfig: engine asked samples %d, port asks %d -> %d configs\n",
                  asked, config.ge_antialiasing, r ? (int)n : -1);
      if (r && n > 0) {
        log_configs(d, cfg, n);
        if (num) *num = n;
        return r;
      }
      debugPrintf("[egl] no multisampled window config: MSAA only with Graphics Enhancements\n");
    }
  }
  const EGLBoolean r = eglChooseConfig(d, al, cfg, size, num);
  debugPrintf("[egl] eglChooseConfig: samples %d -> %d configs\n", asked,
              r && num ? (int)*num : -1);
  if (r && num) log_configs(d, cfg, *num);
  return r;
}

// SINGLETON window surface. libnx's one NWindow hosts exactly one swapchain, but Unity
// creates the window surface then re-creates it on gfx-state recreation; a 2nd
// eglCreateWindowSurface on the same NWindow corrupts the buffer queue and the present
// faults the vi compositor. So create it once and hand the same EGLSurface back; no-op destroy.
static EGLSurface g_win_surface = NULL;
static void      *g_win_native  = NULL;
extern EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, void *, const EGLint *);
EGLSurface egl_CreateWindowSurface_log(EGLDisplay d, EGLConfig cfg, void *win, const EGLint *al) {
  if (g_win_surface && g_win_native == win) return g_win_surface;
  EGLSurface sfc = eglCreateWindowSurface(d, cfg, win, al);
  EGLint samples = -1;
  eglGetConfigAttrib(d, cfg, RD_EGL_SAMPLES, &samples);
  debugPrintf("[egl] window surface: config samples %d\n", (int)samples);
  if (sfc && sfc != (EGLSurface)0) { g_win_surface = sfc; g_win_native = win; }
  nx_window_reassert();   /* mesa may reset the nwindow crop/transform when it builds its swapchain */
  return sfc;
}
extern EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface);
EGLBoolean egl_DestroySurface_keep(EGLDisplay d, EGLSurface s) {
  if (s && s == g_win_surface) return EGL_TRUE;   /* keep the one swapchain alive */
  return eglDestroySurface(d, s);
}


/* config.txt debug_fps_counter: frame rate of the presented frames, top-left. The text is
 * laid out again only when rd_fps publishes a new value (twice a second). */
static void fps_overlay_draw(void) {
  static rd_fps fps = RD_FPS_INIT;
  static rd_rect glyphs[RD_OVERLAY_MAX_RECTS], panel;
  static int nglyphs = -1;
  if (rd_fps_frame(&fps, rd_now_ns(), RD_FPS_WINDOW_NS) || nglyphs < 0) {
    char text[32];
    rd_fps_format(&fps, text, sizeof text);
    const float px = 3.0f * (float)screen_height / 720.0f;   /* 3 px at 720p, 4.5 at 1080p */
    const float pad = px, margin = 2.0f * px;
    panel = (rd_rect){ margin, margin, rd_fps_text_width(text, px) + 2.0f * pad,
                       RD_FPS_GLYPH_H * px + 2.0f * pad };
    nglyphs = rd_fps_layout(text, margin + pad, margin + pad, px, glyphs,
                            (int)(sizeof glyphs / sizeof glyphs[0]));
  }
  if (!rd_overlay_begin(screen_width, screen_height)) return;
  rd_overlay_rects(&panel, 1, 0.0f, 0.0f, 0.0f, 0.6f);
  rd_overlay_rects(glyphs, nglyphs, 1.0f, 1.0f, 0.2f, 1.0f);
  rd_overlay_end();
}

#ifdef NIER_EMU
/* nier_nx bring-up: what the game really rendered, read back from the back buffer just before
 * a few swaps and saved as frame-<n>.ppm in the game folder (half size). Independent of how the
 * emulator or a capture tool shows its window. */
static void nier_dump_frame(EGLDisplay d, EGLSurface s, unsigned n) {
  (void)d; (void)s;
  u32 uw = 0, uh = 0;
  nwindowGetDimensions(nwindowGetDefault(), &uw, &uh);
  const int w = (int)uw, h = (int)uh;
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
  uint8_t *px = malloc((size_t)w * h * 4);
  if (!px) return;
  GLint fbo = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
  const GLenum err = glGetError();
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
  size_t lit = 0;
  for (size_t i = 0; i < (size_t)w * h; i++) if (px[i * 4] > 8 || px[i * 4 + 1] > 8 || px[i * 4 + 2] > 8) lit++;
  char path[96]; snprintf(path, sizeof path, "sdmc:/switch/nier_nx/frame-%u.ppm", n);
  FILE *f = fopen(path, "wb");
  if (f) {
    fprintf(f, "P6\n%d %d\n255\n", w / 2, h / 2);
    for (int y = h / 2 - 1; y >= 0; y--)            /* GL rows are bottom-up */
      for (int x = 0; x < w / 2; x++) fwrite(px + ((size_t)(y * 2) * w + (size_t)x * 2) * 4, 1, 3, f);
    fclose(f);
  }
  debugPrintf("[gfx] frame dump #%u: %dx%d, %zu of %zu pixels lit (%.1f%%), glerr=0x%x -> %s\n",
              n, w, h, lit, (size_t)w * h, 100.0 * (double)lit / ((double)w * h), err, f ? path : "(not saved)");
  free(px);
}
#endif

EGLBoolean egl_SwapBuffers_log(EGLDisplay d, EGLSurface s) {
  /* Re-assert the nwindow transform for the first few frames while mesa settles its swapchain. */
  static unsigned frame = 0;
  if (frame < 5) { frame++; nx_window_reassert(); }
#ifdef NIER_EMU
  { static unsigned swaps; swaps++;
    if (swaps == 300 || swaps == 600 || swaps == 900 || swaps == 1300 || swaps == 1800 || swaps == 2400) nier_dump_frame(d, s, swaps); }
#endif
  if (config.debug_gl_trace) {   /* before the overlays: the game's frame only */
    static unsigned traced;
    if (++traced % RD_GLTRACE_PERIOD_FRAMES == 0) rd_gltrace_arm("every 10 s");
    rd_gltrace_frame_end();
  }
  if (config.debug_mem) {
    rd_memwatch_probe_once();   /* what an ETC2 texture costs */
    rd_gldebug_install();       /* GL errors named by the call that raised them */
  }
  if (config.debug_fps_counter) fps_overlay_draw();
  nxp_draw();   /* on-screen cursor overlay; saves/restores all GL state */
  rd_menu_draw();   /* menu navigation focus frame */
  nier_bunker_panel_draw();   /* the Bunker button's panel */
  const uint64_t t0 = rd_now_ns();
  const EGLBoolean r = eglSwapBuffers(d, s);
  __atomic_add_fetch(&nx_stat_swap_ns, rd_now_ns() - t0, __ATOMIC_RELAXED);
  return r;
}

/* GL calls that can block until the GPU is done with a buffer (uploads, maps, syncs). The
 * time spent in them goes to nx_stat_glwait_ns -> "gl=" in the [perf] line: large values on
 * slow frames mean the CPU waits for the GPU there (e.g. re-uploading the smoke's particle
 * mesh into a buffer the GPU still reads). Unity gets them through eglGetProcAddress. */
#define GL_TIMED(call) do {                                                      \
    const uint64_t _t0 = rd_now_ns();                                            \
    call;                                                                        \
    __atomic_add_fetch(&nx_stat_glwait_ns, rd_now_ns() - _t0, __ATOMIC_RELAXED); \
  } while (0)

static void (*real_glBufferSubData)(GLenum, GLintptr, GLsizeiptr, const void *);
static void *(*real_glMapBufferRange)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
static GLboolean (*real_glUnmapBuffer)(GLenum);
static GLenum (*real_glClientWaitSync)(GLsync, GLbitfield, GLuint64);

void timed_glBufferData(GLenum t, GLsizeiptr n, const void *d, GLenum u) {
  GL_TIMED(glBufferData(t, n, d, u));
}
static void timed_glBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, const void *d) {
  GL_TIMED(real_glBufferSubData(t, o, n, d));
}
static void *timed_glMapBufferRange(GLenum t, GLintptr o, GLsizeiptr n, GLbitfield a) {
  void *r; GL_TIMED(r = real_glMapBufferRange(t, o, n, a)); return r;
}
static GLboolean timed_glUnmapBuffer(GLenum t) {
  GLboolean r; GL_TIMED(r = real_glUnmapBuffer(t)); return r;
}
static GLenum timed_glClientWaitSync(GLsync s, GLbitfield f, GLuint64 timeout) {
  GLenum r; GL_TIMED(r = real_glClientWaitSync(s, f, timeout)); return r;
}
static void timed_glFinish(void) { GL_TIMED(glFinish()); }

#ifdef NIER_EMU
/* nier_nx, emulator builds: the engine is told the context is OpenGL ES 3.0. With 3.1+ it uses
 * shaders that read and write buffers directly; Ryujinx's shader translator does not implement
 * those instructions ("Shader instruction Ld/St is not implemented") and what they draw is
 * missing. */
static const unsigned char *(*real_glGetString)(unsigned name);
static void (*real_glGetIntegerv)(unsigned pname, int *out);
static const unsigned char *es30_glGetString(unsigned name) {
  if (name == 0x1F02 /* GL_VERSION */) return (const unsigned char *)"OpenGL ES 3.0 Mesa";
  return real_glGetString(name);
}
static void es30_glGetIntegerv(unsigned pname, int *out) {
  real_glGetIntegerv(pname, out);
  if (pname == 0x821C /* GL_MINOR_VERSION */ && out) *out = 0;
}
#endif

/* A whole-screen glReadPixels comes back with only the left quarter of each row filled (seen
 * as the menu's backdrop, which the game makes from a read-back: scene on the left, black on
 * the right), while a read of a few rows comes back whole. So a large plain read into memory
 * is done in bands of rows. Reads into a pixel buffer object, and formats other than
 * RGBA bytes, go through unchanged. */
#define READ_BAND_ROWS 16
static void (*real_glReadPixels)(int, int, int, int, unsigned, unsigned, void *);
static void banded_glReadPixels(int x, int y, int w, int h, unsigned format, unsigned type, void *out) {
  int pbo = 0, row_length = 0, skip_rows = 0, skip_pixels = 0;
  if (out && h > READ_BAND_ROWS && w >= 64 && format == GL_RGBA && type == GL_UNSIGNED_BYTE) {
    glGetIntegerv(0x88ED /* GL_PIXEL_PACK_BUFFER_BINDING */, &pbo);
    glGetIntegerv(0x0D02 /* GL_PACK_ROW_LENGTH */, &row_length);
    glGetIntegerv(0x0D03 /* GL_PACK_SKIP_ROWS */, &skip_rows);
    glGetIntegerv(0x0D04 /* GL_PACK_SKIP_PIXELS */, &skip_pixels);
    if (!pbo && !row_length && !skip_rows && !skip_pixels) {
      for (int row = 0; row < h; row += READ_BAND_ROWS) {
        int rows = h - row < READ_BAND_ROWS ? h - row : READ_BAND_ROWS;
        real_glReadPixels(x, y + row, w, rows, format, type, (uint8_t *)out + (size_t)row * (size_t)w * 4);
      }
      return;
    }
  }
  real_glReadPixels(x, y, w, h, format, type, out);
}

void *egl_wrap_gl(const char *name, void *real) {
  if (real && !strcmp(name, "glReadPixels")) { real_glReadPixels = real; real = (void *)banded_glReadPixels; }
#ifdef NIER_EMU
  if (real && !strcmp(name, "glGetString")) { real_glGetString = real; real = (void *)es30_glGetString; }
  if (real && !strcmp(name, "glGetIntegerv")) { real_glGetIntegerv = real; real = (void *)es30_glGetIntegerv; }
#endif
  void *w = config.debug_gl_trace && real ? rd_gltrace_wrap(name, real) : NULL;
  void *inner = w ? w : real;
  /* the allocation check and object counts on top of the trace: both can be on */
  void *m = config.debug_mem && inner ? rd_memwatch_wrap(name, inner) : NULL;
  if (m) inner = m;
  /* ETC2 stored as S3TC (rd_etc2bc_gl.h), on top of the check so it sees what mesa gets */
  void *t = config.texture_transcode && inner ? rd_etc2bc_wrap(name, inner) : NULL;
  /* anisotropic_filtering (rd_aniso_gl.h): other functions than the transcoder's */
  if (!t && config.anisotropic_filtering && inner) t = rd_aniso_wrap(name, inner);
  return t ? t : inner;
}

/* The timed version of GL function `name` (remembering `real`), else `real`. */
static void *timed_gl(const char *name, void *real) {
#define TIMED(fn) if (!strcmp(name, #fn)) { real_##fn = real; return (void *)&timed_##fn; }
  TIMED(glBufferSubData) TIMED(glMapBufferRange) TIMED(glUnmapBuffer) TIMED(glClientWaitSync)
#undef TIMED
  if (!strcmp(name, "glBufferData")) return (void *)&timed_glBufferData;
  if (!strcmp(name, "glFinish"))     return (void *)&timed_glFinish;
  return real;
}

void *egl_GetProcAddress_timed(const char *name) {
  void *real = (void *)eglGetProcAddress(name);
  if (!real || !name) return real;
  /* the frame trace (rd_gltrace_gl.h) or the allocation check (rd_memwatch.h) on top */
  return egl_wrap_gl(name, timed_gl(name, real));
}
