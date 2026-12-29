/* egl.c -- EGL/GLES glue between the engine and switch-mesa: the window surface kept alive and
 * sized, the eglSwapBuffers wrapper (FPS counter and cursor overlay, swap timing), and timed
 * wrappers for the GL calls that can wait for the GPU (counted for the [perf] log).
 * Split out of imports.c, forked from badpiggies_nx by ChanseyIsTheBest
 * (https://github.com/ChanseyIsTheBest/badpiggies_nx, commit 7726be3); extended for realdrift_nx.
 * MIT (see LICENSE). */
#include "rd_game.h"
#define _GNU_SOURCE

#include <string.h>
#include <switch.h>
#include <stdlib.h>
#include <stdio.h>
#ifdef NIER_EMU
#include <GLES3/gl3.h>
#endif
#include "nier_bunker_nx.h"
#include "nier_bunker_view.h"
#include "nx_pointer.h"
#include "rd_fps.h"
#include "rd_platform.h"

#include "config.h"
#include "rd_menu.h"
#include "egl.h"
#include "android_native_unity.h"
#include "rd_perfstat.h"
#include "rd_pacing.h"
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
  if (sfc) {
    g_win_surface = sfc;
    g_win_native = win;
    /* libnx starts at interval one. Unity can leave it untouched. Request
     * immediate presentation once Mesa has configured the three buffers. */
    if (nx_present_clock == RD_PACE_UNLIMITED && win == nwindowGetDefault())
      nwindowSetSwapInterval((NWindow *)win, 0);
  }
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
/* Read back the back buffer only when asked. Automatic screenshots and their SD writes
 * distort the timing of whichever frames happen to cross those thresholds. */
static int dump_requested;
void nier_request_frame_dump(void) { __atomic_store_n(&dump_requested, 1, __ATOMIC_RELAXED); }
static void nier_dump_frame(EGLDisplay d, EGLSurface s, unsigned n) {
  (void)d; (void)s;
  u32 uw = 0, uh = 0;
  nwindowGetDimensions(nwindowGetDefault(), &uw, &uh);
  const int w = (int)uw, h = (int)uh;
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
  uint8_t *px = malloc((size_t)w * h * 4);
  if (!px) return;
  GLint fbo, pbo, alignment, row_length, skip_rows, skip_pixels;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &fbo);
  glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pbo);
  glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
  glGetIntegerv(GL_PACK_ROW_LENGTH, &row_length);
  glGetIntegerv(GL_PACK_SKIP_ROWS, &skip_rows);
  glGetIntegerv(GL_PACK_SKIP_PIXELS, &skip_pixels);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  glPixelStorei(GL_PACK_ROW_LENGTH, 0);
  glPixelStorei(GL_PACK_SKIP_ROWS, 0);
  glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  /* A single large read returns partial rows under Ryujinx, as for the menu below. */
  for (int y = 0; y < h; y += 16)
    glReadPixels(0, y, w, h - y < 16 ? h - y : 16, GL_RGBA, GL_UNSIGNED_BYTE, px + (size_t)y * w * 4);
  const GLenum err = glGetError();
  glPixelStorei(GL_PACK_ALIGNMENT, alignment);
  glPixelStorei(GL_PACK_ROW_LENGTH, row_length);
  glPixelStorei(GL_PACK_SKIP_ROWS, skip_rows);
  glPixelStorei(GL_PACK_SKIP_PIXELS, skip_pixels);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pbo);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)fbo);
  size_t lit = 0;
  for (size_t i = 0; i < (size_t)w * h; i++) if (px[i * 4] > 8 || px[i * 4 + 1] > 8 || px[i * 4 + 2] > 8) lit++;
  char path[96]; snprintf(path, sizeof path, RD_GAME_HOME "/frame-%u.ppm", n);
  FILE *f = fopen(path, "wb");
  if (f) {
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--) {           /* GL rows are bottom-up */
      uint8_t *row = px + (size_t)y * w * 4;
      for (int x = 0; x < w; x++) memmove(row + 3 * x, row + 4 * x, 3);
      fwrite(row, 3, w, f);
    }
    fclose(f);
  }
  debugPrintf("[gfx] frame dump #%u: %dx%d, %zu of %zu pixels lit (%.1f%%), glerr=0x%x -> %s\n",
              n, w, h, lit, (size_t)w * h, 100.0 * (double)lit / ((double)w * h), err, f ? path : "(not saved)");
  free(px);
}

static int compare_us(const void *a, const void *b) {
  const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
  return (x > y) - (x < y);
}

/* Actual intervals between successful game presents. Include time spent
 * blocking, sleeping and loading, independent of the engine's frame clock. */
static void log_present(uint64_t now) {
  static uint64_t last, start;
  static uint32_t us[RD_LOG_FRAME_EVERY];
  static unsigned count, over;
  unsigned n = __atomic_add_fetch(&nx_stat_presents, 1, __ATOMIC_RELAXED);
  if (!config.debug_log) return;
  if (!last) { last = start = now; return; }
  const uint64_t ns = now - last;
  last = now;
  if (ns > RD_SLOW_FRAME_MS * RD_NS_PER_MS) over++;
  us[count++] = (uint32_t)(ns / 1000);
  if (count < RD_LOG_FRAME_EVERY) return;
  qsort(us, count, sizeof us[0], compare_us);
  double ms = (double)(now - start) / RD_NS_PER_MS;
  debugPrintf("[present] n=%u swaps=%u ms=%.3f fps=%.2f p50=%.3f p95=%.3f p99=%.3f max=%.3f over20=%u\n",
              n, count, ms, ms > 0 ? count * 1000.0 / ms : 0.,
              us[(count - 1) / 2] / 1000., us[(count * 95 - 1) / 100] / 1000.,
              us[(count * 99 - 1) / 100] / 1000., us[count - 1] / 1000., over);
  start = now;
  count = over = 0;
}
#endif

EGLBoolean egl_SwapBuffers_log(EGLDisplay d, EGLSurface s) {
  /* Re-assert the nwindow transform for the first few frames while mesa settles its swapchain. */
  static unsigned frame = 0;
  if (frame < 5) { frame++; nx_window_reassert(); }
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
  nier_bunker_draw();   /* Bunker web UI */
#ifdef NIER_EMU
  if (__atomic_exchange_n(&dump_requested, 0, __ATOMIC_RELAXED))
    nier_dump_frame(d, s, __atomic_load_n(&nx_stat_presents, __ATOMIC_RELAXED) + 1);
  /* Anchor to the previous deadline so scheduling jitter doesn't
   * accumulate. Rebase after a full missed frame or a loading pause. */
  const uint64_t period = rd_present_period(nx_present_clock);
  if (period) {
    static uint64_t deadline;
    uint64_t now = rd_now_ns();
    deadline += period;
    if (now < deadline) svcSleepThread(deadline - now);
    else if (now - deadline >= period) deadline = now;
  }
#endif
  const uint64_t t0 = rd_now_ns();
  const EGLBoolean r = eglSwapBuffers(d, s);
  const uint64_t end = rd_now_ns();
  if (r && nx_present_clock != RD_PACE_NATIVE)
    __atomic_store_n(&nx_pace_present, end, __ATOMIC_RELAXED);
#ifdef NIER_EMU
  if (r) log_present(end);
#endif
  __atomic_add_fetch(&nx_stat_swap_ns, end - t0, __ATOMIC_RELAXED);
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

#if defined(NIER_EMU) && !defined(NIER_MESA_SKINNING)
/* Without the matching Mesa backend, avoid compute skinning on Ryujinx.
 * Generic Maxwell LD/ST are unimplemented and would hide the characters. */
static const unsigned char *(*real_glGetString)(unsigned name);
static void (*real_glGetIntegerv)(unsigned pname, int *out);
static const unsigned char *es30_glGetString(unsigned name) {
  if (name == GL_VERSION) return (const unsigned char *)"OpenGL ES 3.0 Mesa";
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

#ifdef NIER_STANDALONE
#include "nx_programs.h"
#endif

void *egl_wrap_gl(const char *name, void *real) {
#ifdef NIER_STANDALONE
  void *prepared = nx_cached_program_proc(name, real);
  if (prepared) real = prepared;
#endif
  if (real && !strcmp(name, "glReadPixels")) { real_glReadPixels = real; real = (void *)banded_glReadPixels; }
#if defined(NIER_EMU) && !defined(NIER_MESA_SKINNING)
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
