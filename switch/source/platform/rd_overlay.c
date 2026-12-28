/* rd_overlay.c -- the GL-free part of rd_overlay.h. MIT (see LICENSE). */
#include <string.h>
#include <stdint.h>
#include "rd_overlay.h"

/* Unity can change geometry on another thread. Publish both dimensions together. */
static uint32_t viewport_size;

void rd_overlay_set_viewport(unsigned width, unsigned height) {
  if (width && height && width <= UINT16_MAX && height <= UINT16_MAX)
    __atomic_store_n(&viewport_size, (height << 16) | width, __ATOMIC_RELAXED);
}

rd_viewport rd_overlay_viewport(int screen_w, int screen_h) {
  const uint32_t packed = __atomic_load_n(&viewport_size, __ATOMIC_RELAXED);
  if (!packed) return (rd_viewport){screen_w, screen_h};
  return (rd_viewport){(int)(packed & 0xffff), (int)(packed >> 16)};
}

int rd_overlay_rect_tris(const rd_rect *r, int n, float *out, int max) {
  if (n > max) n = max;
  for (int i = 0; i < n; i++) {
    const float x0 = r[i].x, y0 = r[i].y, x1 = x0 + r[i].w, y1 = y0 + r[i].h;
    const float q[RD_OVERLAY_RECT_FLOATS] = { x0,y0, x1,y0, x0,y1,  x1,y0, x1,y1, x0,y1 };
    memcpy(out + i * RD_OVERLAY_RECT_FLOATS, q, sizeof q);
  }
  return n < 0 ? 0 : n;
}
