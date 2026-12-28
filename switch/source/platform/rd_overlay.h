/* rd_overlay.h -- 2D drawing on top of the finished frame: the on-screen cursor
 * (nx_pointer.c) and the debug FPS counter (imports.c).
 *
 * Coordinates are logical screen pixels, origin top-left, y down. A draw is a
 * rd_overlay_begin() / rd_overlay_end() pair on the render thread with the engine's GL
 * context current -- the natural place is the eglSwapBuffers wrapper, right before the
 * real swap. begin saves every bit of GL state an overlay draw touches and end puts it
 * back, so the engine never sees our draws.
 *
 * rd_overlay.c is the GL-free part (host-tested, tools/tests/test_viewport.c);
 * rd_overlay_gl.c holds the shader and the GL calls.
 * MIT (see LICENSE). */
#ifndef RD_OVERLAY_H
#define RD_OVERLAY_H

typedef struct { float x, y, w, h; } rd_rect;

/* Primitive of a vertex list (GL_TRIANGLES / GL_TRIANGLE_STRIP / GL_TRIANGLE_FAN). */
enum { RD_OVERLAY_TRIANGLES, RD_OVERLAY_STRIP, RD_OVERLAY_FAN };

#define RD_OVERLAY_MAX_RECTS 128   /* per rd_overlay_rects() call */
#define RD_OVERLAY_RECT_FLOATS 12  /* two triangles, x y per vertex */

/* Writes two triangles per rectangle (RD_OVERLAY_RECT_FLOATS floats each) for at most
 * `max` rectangles. Returns how many were converted. */
int rd_overlay_rect_tris(const rd_rect *r, int n, float *out, int max);

/* The compositor expands the game crop to the whole logical display.
 * Use the same crop to place overlays and map logical touches into Unity. */
typedef struct { int width, height; } rd_viewport;
void rd_overlay_set_viewport(unsigned width, unsigned height);
rd_viewport rd_overlay_viewport(int screen_w, int screen_h);

/* Saves the GL state and selects the overlay program for a screen_w x screen_h target.
 * Returns 0 (nothing saved, do not draw or call end) if the program cannot be built. */
int  rd_overlay_begin(int screen_w, int screen_h);
void rd_overlay_end(void);

/* A solid vertex list, each vertex placed at origin + xy * scale. */
void rd_overlay_solid(int prim, const float *xy, int verts, float ox, float oy, float scale,
                      float r, float g, float b, float a);

/* A vertex list sampling texture `tex` (uv per vertex). Texture unit 0 and the active
 * unit are restored afterwards. */
void rd_overlay_textured(int prim, unsigned tex, const float *xy, const float *uv, int verts,
                         float ox, float oy, float scale);

#ifdef NIER_EMU
/* Full-range JPEG 4:2:0 in one R8 texture, Y above side-by-side U and V. */
void rd_overlay_yuv420(unsigned tex, const float *xy, const float *uv);
#endif

/* Solid rectangles in one colour (at most RD_OVERLAY_MAX_RECTS). */
void rd_overlay_rects(const rd_rect *rects, int n, float r, float g, float b, float a);

#endif
