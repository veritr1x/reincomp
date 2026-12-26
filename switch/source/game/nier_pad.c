/* nier_pad.c -- see nier_pad.h. */
#include <math.h>
#include <switch.h>

#include "nier_pad.h"
#include "nx_pointer.h"
#include "config.h"   /* screen_width / screen_height */
#include "util.h"     /* debugPrintf */

#define PAD_WALK_ID    1001          /* above every real finger and the cursor (1000) */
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
static int   g_back;
static uint64_t g_prev;

int nier_pad_back_now(void) { return g_back; }

int nier_pad_update(NxTouchIn *out, int max) {
  const float W = (float)screen_width, H = (float)screen_height;
  const uint64_t held = nxp_pad_held();
  const uint64_t pressed = held & ~g_prev;
  g_prev = held;
  int n = 0;

  g_back = (pressed & HidNpadButton_B) ? 1 : 0;
  if (g_back) debugPrintf("[pad] back\n");

  float sx, sy;
  nxp_pad_stick(0, &sx, &sy);
  const float len = sqrtf(sx * sx + sy * sy);
  const float ax = W * PAD_WALK_X, ay = H * PAD_WALK_Y;
  if (len > PAD_DEADZONE) {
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

  if ((held & HidNpadButton_X) && n < max) {
    if (pressed & HidNpadButton_X) debugPrintf("[pad] action\n");
    out[n++] = (NxTouchIn){ PAD_ACTION_ID, PAD_ACTION_X * W / 1280.0f, (720.0f - PAD_ACTION_Y) * H / 720.0f };
  }
  return n;
}
