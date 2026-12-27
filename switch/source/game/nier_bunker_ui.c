/* The Bunker icon and shortcuts always enter the web Overview. Only a brief
 * connection status is drawn here, independently of the browser thread. */
#include "nier_bunker_nx.h"
#ifdef NIER_BUNKER_PATCHES
#include <stdatomic.h>
#include <switch.h>
#include "nier_bunker_view.h"
#include "rd_overlay.h"
#include "util.h"

extern int screen_width, screen_height;
static atomic_uint_fast64_t error_until;
static uint64_t releasing;

static void unavailable(void) {
  debugPrintf("[bunker] Web Overview unavailable\n");
  error_until = armGetSystemTick() + armNsToTicks(2500000000ULL);
}

void nier_bunker_open(void) {
  error_until = 0;
  if (!nier_view_open()) unavailable();
}

int nier_bunker_input(uint64_t held, float dx, float dy, float scroll) {
  int view = nier_view_pad(held, dx, dy, scroll);
  if (view == VIEW_FAILED) unavailable();
  if (view == VIEW_CLOSED || view == VIEW_FAILED) releasing = held;
  if (view != VIEW_OFF) return 1;
  /* Swallow the closing buttons until released. Also debounce a failed open. */
  releasing &= held;
  if (releasing) return 1;
  const uint64_t chord = HidNpadButton_Plus | HidNpadButton_Minus;
  if ((held & chord) != chord) return 0;
  releasing = chord;
  nier_bunker_open();
  return 1;
}

/* ---- drawing: 3x5 capitals, as rd_fps.c's digits ---- */
static const unsigned char LETTER[26][5] = {
  { 2, 5, 7, 5, 5 }, { 6, 5, 6, 5, 6 }, { 3, 4, 4, 4, 3 }, { 6, 5, 5, 5, 6 }, { 7, 4, 6, 4, 7 },
  { 7, 4, 6, 4, 4 }, { 7, 4, 5, 5, 7 }, { 5, 5, 7, 5, 5 }, { 7, 2, 2, 2, 7 }, { 1, 1, 1, 5, 7 },
  { 5, 5, 6, 5, 5 }, { 4, 4, 4, 4, 7 }, { 5, 7, 7, 5, 5 }, { 6, 5, 5, 5, 5 }, { 7, 5, 5, 5, 7 },
  { 7, 5, 7, 4, 4 }, { 7, 5, 5, 7, 1 }, { 6, 5, 6, 5, 5 }, { 7, 4, 7, 1, 7 }, { 7, 2, 2, 2, 2 },
  { 5, 5, 5, 5, 7 }, { 5, 5, 5, 5, 2 }, { 5, 5, 7, 7, 5 }, { 5, 5, 2, 5, 5 }, { 5, 5, 2, 2, 2 },
  { 7, 1, 2, 4, 7 },
};

static void text(const char *s, float x, float y, float px, float r, float g, float b) {
  rd_rect out[RD_OVERLAY_MAX_RECTS];
  int n = 0;
  for (int i = 0; s[i]; i++) {
    if (s[i] < 'A' || s[i] > 'Z') continue;
    const unsigned char *rows = LETTER[s[i] - 'A'];
    const float gx = x + (float)(i * 4) * px;
    for (int row = 0; row < 5; row++)
      for (int c = 0; c < 3; ) {
        if (!(rows[row] & (4 >> c))) { c++; continue; }
        const int start = c;
        while (c < 3 && (rows[row] & (4 >> c))) c++;
        if (n == RD_OVERLAY_MAX_RECTS) { rd_overlay_rects(out, n, r, g, b, 1.0f); n = 0; }
        out[n++] = (rd_rect){ gx + (float)start * px, y + (float)row * px, (float)(c - start) * px, px };
      }
  }
  if (n) rd_overlay_rects(out, n, r, g, b, 1.0f);
}

void nier_bunker_draw(void) {
  int opening = nier_view_draw();
  uint64_t until = error_until;
  if (!opening && (!until || armGetSystemTick() >= until)) return;
  if (screen_width <= 0 || screen_height <= 0 || !rd_overlay_begin(screen_width, screen_height)) return;
  const float px = 4.f * (float)screen_height / 720.f;
  const rd_rect bar = {0, 79*px, (float)screen_width, 22*px};
  rd_overlay_rects(&bar, 1, .07f, .07f, .06f, .95f);
  if (opening) {
    text("OPENING BUNKER", 120*px, 83*px, px, .93f, .89f, .76f);
    text("PLUS CLOSE", 138*px, 93*px, .75f*px, .8f, .8f, .75f);
  } else text("BUNKER WEB VIEW UNAVAILABLE", 82*px, 87*px, px, .93f, .89f, .76f);
  rd_overlay_end();
}
#else
void nier_bunker_open(void) {}
int nier_bunker_input(uint64_t held, float dx, float dy, float scroll) {
  (void)held; (void)dx; (void)dy; (void)scroll; return 0;
}
void nier_bunker_draw(void) {}
#endif
