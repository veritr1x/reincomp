/* nier_bunker_panel.c -- what the game's Bunker button opens on the Switch.
 *
 * On Android the button (Bunker's bunker_button.c) brings up the Bunker launcher app. There
 * is no such app here. An optional browser beside the server provides Pod Programs.
 * Without it, or on Y, this local panel provides Bunker's switches that
 * live in files beside the saves -- the three battle mods and whether the free camera is
 * allowed. While it is open the controller drives the panel and the game gets no buttons
 * or sticks: Up / Down pick a row, A changes it, B (or +) closes.
 *
 * The battle mods are set through Bunker's own battle_mods_set(), which applies them from
 * the next frame and saves battle_mods.conf. The free camera's switch is free_cam.conf's
 * "enabled" line, which Bunker reads again whenever the camera is asked for.
 * MIT (see LICENSE). */
#ifdef NIER_BUNKER_PATCHES
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "nier_bunker_nx.h"
#include "nier_bunker_view.h"
#include "rd_overlay.h"
#include "util.h"

extern int screen_width, screen_height;   /* main.c */

/* Bunker's battle_mods.h */
typedef struct { int no_death, one_hit, zero_cooldown; } BattleMods;
BattleMods battle_mods_get(void);
void battle_mods_set(BattleMods mods);

#define FREE_CAM_CONF NIER_BUNKER_FOLDER "/free_cam.conf"

enum { ROW_NO_DEATH, ROW_ONE_HIT, ROW_ZERO_COOLDOWN, ROW_FREE_CAMERA, ROWS };
static const char *const ROW_NAME[ROWS] = { "NO DEATH", "ONE HIT", "ZERO COOLDOWN", "FREE CAMERA" };

static volatile int g_open;
static volatile int g_row;
static volatile int g_on[ROWS];
static uint64_t g_letting_go;   /* buttons held when it closed, until they are all up */
static uint64_t g_prev = ~0ull;   /* buttons held on the previous poll; all set so the press that opened it is not taken */

static int free_cam_allowed(void) {
  char text[128] = "";
  FILE *f = fopen(FREE_CAM_CONF, "r");
  if (!f) return 0;
  const size_t n = fread(text, 1, sizeof text - 1, f);
  fclose(f);
  text[n] = 0;
  const char *p = strstr(text, "enabled");
  if (!p || !(p = strchr(p, '='))) return 0;
  for (p++; *p == ' ' || *p == '\t'; p++) {}
  return !strncmp(p, "on", 2) && (p[2] == 0 || p[2] == '\n' || p[2] == '\r' || p[2] == ' ');
}

static void free_cam_allow(int on) {
  FILE *f = fopen(FREE_CAM_CONF ".tmp", "w");
  if (!f) { debugPrintf("[bunker] panel: %s could not be written\n", FREE_CAM_CONF); return; }
  const int ok = fprintf(f, "enabled=%s\n", on ? "on" : "off") > 0;
  if (fclose(f) != 0 || !ok) { remove(FREE_CAM_CONF ".tmp"); return; }
  remove(FREE_CAM_CONF);   /* a rename onto an existing file fails on the SD card */
  if (rename(FREE_CAM_CONF ".tmp", FREE_CAM_CONF) != 0)
    debugPrintf("[bunker] panel: %s could not be written\n", FREE_CAM_CONF);
}

static void local_open(void) {
  const BattleMods mods = battle_mods_get();
  g_on[ROW_NO_DEATH] = mods.no_death;
  g_on[ROW_ONE_HIT] = mods.one_hit;
  g_on[ROW_ZERO_COOLDOWN] = mods.zero_cooldown;
  g_on[ROW_FREE_CAMERA] = free_cam_allowed();
  g_row = 0;
  g_prev = ~0ull;
  g_open = 1;
  debugPrintf("[bunker] panel: opened\n");
}

void nier_bunker_panel_open(void) {
  if (!nier_view_open()) local_open();
}

static void change(int row) {
  const int on = !g_on[row];
  g_on[row] = on;
  if (row == ROW_FREE_CAMERA) free_cam_allow(on);
  else battle_mods_set((BattleMods){ g_on[ROW_NO_DEATH], g_on[ROW_ONE_HIT], g_on[ROW_ZERO_COOLDOWN] });
  debugPrintf("[bunker] panel: %s %s\n", ROW_NAME[row], on ? "on" : "off");
}

int nier_bunker_panel_pad(uint64_t held, float dx, float dy, float scroll) {
  int view = nier_view_pad(held, dx, dy, scroll);
  if (view == VIEW_LOCAL) local_open();
  if (view == VIEW_CLOSED) g_letting_go = held;
  if (view != VIEW_OFF) return 1;
  if (!g_open) {
    /* the button that closed it is still down: the game is not to see it as its own press */
    if (g_letting_go && !(held & g_letting_go)) g_letting_go = 0;
    if (g_letting_go) return 1;
    const uint64_t chord = HidNpadButton_Plus | HidNpadButton_Minus;
    if ((held & chord) != chord) return 0;
    nier_bunker_panel_open();
    return 1;
  }
  const uint64_t down = held & ~g_prev;
  g_prev = held;
  if (down & (HidNpadButton_Up | HidNpadButton_StickLUp)) g_row = (g_row + ROWS - 1) % ROWS;
  if (down & (HidNpadButton_Down | HidNpadButton_StickLDown)) g_row = (g_row + 1) % ROWS;
  if (down & HidNpadButton_A) change(g_row);
  if (down & (HidNpadButton_B | HidNpadButton_Plus)) {
    g_letting_go = held;
    g_open = 0;
    debugPrintf("[bunker] panel: closed\n");
  }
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

void nier_bunker_panel_draw(void) {
  if (nier_view_draw()) {
    if (rd_overlay_begin(screen_width, screen_height)) {
      const float px = 4.f * (float)screen_height / 720.f;
      const rd_rect bar = {0, 77*px, (float)screen_width, 26*px};
      rd_overlay_rects(&bar, 1, .07f, .07f, .06f, .95f);
      text("OPENING POD PROGRAMS", 120*px, 83*px, px, .93f, .89f, .76f);
      text("Y LOCAL SETTINGS   PLUS CLOSE", 116*px, 93*px, .75f*px, .8f, .8f, .75f);
      rd_overlay_end();
    }
    return;
  }
  if (!g_open || screen_width <= 0 || screen_height <= 0) return;
  const float px = 4.0f * (float)screen_height / 720.0f;
  const float line = 11.0f * px, w = 132.0f * px, h = (float)(ROWS + 4) * line + 4.0f * px;
  const float x = ((float)screen_width - w) * 0.5f, y = ((float)screen_height - h) * 0.5f;
  if (!rd_overlay_begin(screen_width, screen_height)) return;
  const rd_rect dim = { 0, 0, (float)screen_width, (float)screen_height }, panel = { x, y, w, h };
  rd_overlay_rects(&dim, 1, 0.0f, 0.0f, 0.0f, 0.45f);
  rd_overlay_rects(&panel, 1, 0.07f, 0.07f, 0.06f, 0.95f);
  text("BUNKER", x + 6.0f * px, y + 5.0f * px, px * 1.5f, 0.93f, 0.89f, 0.76f);
  for (int i = 0; i < ROWS; i++) {
    const float ry = y + (float)(i + 2) * line;
    if (i == g_row) {
      const rd_rect mark = { x + 3.0f * px, ry - 3.0f * px, w - 6.0f * px, line };
      rd_overlay_rects(&mark, 1, 0.93f, 0.89f, 0.76f, 0.18f);
    }
    text(ROW_NAME[i], x + 8.0f * px, ry, px, 0.93f, 0.89f, 0.76f);
    if (g_on[i]) text("ON", x + w - 22.0f * px, ry, px, 0.55f, 0.9f, 0.5f);
    else text("OFF", x + w - 22.0f * px, ry, px, 0.6f, 0.6f, 0.58f);
  }
  text("A CHANGE    B CLOSE", x + 8.0f * px, y + (float)(ROWS + 3) * line, px * 0.75f, 0.6f, 0.6f, 0.58f);
  rd_overlay_end();
}
#else
#include "nier_bunker_nx.h"
void nier_bunker_panel_open(void) {}
int nier_bunker_panel_pad(uint64_t held, float dx, float dy, float scroll) {
  (void)held; (void)dx; (void)dy; (void)scroll; return 0;
}
void nier_bunker_panel_draw(void) {}
#endif
