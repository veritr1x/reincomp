/* nier_pad.c -- see nier_pad.h. */
#include <math.h>
#include <switch.h>

#include "nier_pad.h"
#include "nier_padnative.h"
#include "nx_pointer.h"
#include "config.h"   /* screen_width / screen_height */
#include "util.h"     /* debugPrintf */

#define PAD_WALK_ID    1001          /* above every real finger and the ring (NIER_CURSOR_ID) */
#define PAD_ACTION_ID  1002
#define PAD_DEADZONE   0.25f
/* The walking finger rests left of centre, low on the screen, clear of the field's buttons,
 * and travels up to a fifth of the picture's height: far enough for the game to read a full
 * push, which a test finger dragged a third of the height also gave. */
#define PAD_WALK_X     0.26f
#define PAD_WALK_Y     0.31f         /* from the bottom */
#define PAD_WALK_REACH 0.20f
#define PAD_WALK_EASE  0.35f         /* share of the remaining way covered each frame */
/* The field's action button, in the 1280x720 picture with y from the top. */
#define PAD_ACTION_X   983.0f
#define PAD_ACTION_Y   645.0f

static int   g_walking;
static float g_wx, g_wy;
static float g_ax, g_ay;             /* where the walking finger went down */
static int   g_back;
static int   g_ring_down;             /* the ring's finger is on the screen */
static uint64_t g_prev;

/* The controller in XInput's bits, for the code shared with the other players. */
static unsigned xinput_buttons(uint64_t held) {
  static const struct { uint64_t nx; unsigned xi; } map[] = {
    { HidNpadButton_Up, NIER_XI_UP }, { HidNpadButton_Down, NIER_XI_DOWN },
    { HidNpadButton_Left, NIER_XI_LEFT }, { HidNpadButton_Right, NIER_XI_RIGHT },
    { HidNpadButton_A, NIER_XI_A }, { HidNpadButton_B, NIER_XI_B },
    { HidNpadButton_X, NIER_XI_X }, { HidNpadButton_Y, NIER_XI_Y },
    { HidNpadButton_L, NIER_XI_LB }, { HidNpadButton_R, NIER_XI_RB },
    { HidNpadButton_StickL, NIER_XI_L3 }, { HidNpadButton_StickR, NIER_XI_R3 },
    { HidNpadButton_ZL, NIER_XI_LT }, { HidNpadButton_ZR, NIER_XI_RT }, { HidNpadButton_Plus, NIER_XI_START },
  };
  unsigned out = 0;
  for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++)
    if (held & map[i].nx) out |= map[i].xi;
  return out;
}

int nier_pad_back_now(void) { return g_back; }

int nier_pad_update(NxTouchIn *out, int max, int *cursor_taps) {
  const float W = (float)screen_width, H = (float)screen_height;
  const uint64_t held = nxp_pad_held();
  const uint64_t pressed = held & ~g_prev;
  g_prev = held;
  int n = 0;

  float sx, sy;
  nxp_pad_stick(0, &sx, &sy);
  const float len = sqrtf(sx * sx + sy * sy);

  /* The game itself first: focus, A and B on its controls, the stick to its movement. */
  NierPadIn in = { .buttons = xinput_buttons(held), .aiming = nxp_aiming(), .finger = nxp_touching(),
                   .ring_rest = nxp_ring_alpha() <= 0.0f };
  if (len > PAD_DEADZONE) { in.x = sx; in.y = sy; }
  nxp_ring_share(&in.ring_x, &in.ring_y);
  NierPadOut took;
  nier_padnative_frame(&in, &took);
  if (took.park) nxp_park(took.park_x, took.park_y);
  static unsigned told;
  if (took.taken != told) { told = took.taken; if (told) debugPrintf("[pad] the game took buttons %04x\n", told); }
  static int told_stick;   /* taken on the field whether the stick is pushed or not */
  if (took.stick_taken != told_stick) { told_stick = took.stick_taken; debugPrintf("[pad] the stick is %s\n", told_stick ? "the game's movement's" : "a finger again"); }

  /* A the game took is no tap at the ring. Without the direct buttons ZR and ZL tap there too. */
  const uint64_t triggers = took.direct ? 0 : (uint64_t)(HidNpadButton_ZR | HidNpadButton_ZL);
  const int ring_held = (held & triggers) || ((held & HidNpadButton_A) && !(took.taken & NIER_XI_A));
  if (g_ring_down && !ring_held) nx_input_hook_cancel(NIER_CURSOR_ID);
  g_ring_down = ring_held;
  *cursor_taps = ring_held;

  g_back = (pressed & HidNpadButton_B) && !(took.taken & NIER_XI_B) ? 1 : 0;
  if (g_back) debugPrintf("[pad] back\n");

  if (!g_walking) {
    g_ax = W * PAD_WALK_X; g_ay = H * PAD_WALK_Y;
    if (took.screen == NIER_SCREEN_MENUS) { g_ax = in.ring_x * W; g_ay = in.ring_y * H; }
  }
  const float ax = g_ax, ay = g_ay;
  if (len > PAD_DEADZONE && !took.stick_taken) {
    const float k = len > 1.0f ? 1.0f / len : 1.0f;
    const float tx = ax + sx * k * H * PAD_WALK_REACH;
    const float ty = ay + sy * k * H * PAD_WALK_REACH;      /* stick up is up the picture */
    if (!g_walking) {                                       /* the finger first touches at rest */
      g_walking = 1; g_wx = ax; g_wy = ay;
      debugPrintf("[pad] walk finger down\n");
    } else {
      g_wx += (tx - g_wx) * PAD_WALK_EASE;
      g_wy += (ty - g_wy) * PAD_WALK_EASE;
    }
    if (n < max) out[n++] = (NxTouchIn){ PAD_WALK_ID, g_wx, g_wy };
  } else if (g_walking) {
    /* Lifted as a cancelled touch: a button that happened to lie under it is not pressed. */
    g_walking = 0;
    nx_input_hook_cancel(PAD_WALK_ID);
    debugPrintf("[pad] walk finger up\n");
  }

  if (!took.direct && (held & HidNpadButton_X) && n < max) {   /* with them X is auto-run or a skill */
    if (pressed & HidNpadButton_X) debugPrintf("[pad] action\n");
    out[n++] = (NxTouchIn){ PAD_ACTION_ID, PAD_ACTION_X * W / 1280.0f, (720.0f - PAD_ACTION_Y) * H / 720.0f };
  }
  return n;
}
