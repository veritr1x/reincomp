/* nier_padnative.h -- the controller acting on the game itself, with the code every other
 * player uses (build/native_player/pad-native.h and the game side behind it,
 * docs/gamepad-movement.md): on menu screens the D-pad moves a focus between the game's own
 * controls and A and B press them through their own handlers; on the field the movement stick
 * goes to the game's movement code, with no finger made. Built with Bunker's controller core
 * (nier_bunker_core.c), the other buttons act straight on the screen shown, as on those players:
 * Y skips, X is auto-run or the first skill, L and R the tabs or the fighter, ZL and ZR the
 * companion and character skills, + the menu, A with the ring at rest a dialog's button or the
 * field's prompt, and the stick scrolls a menu's list. What this takes, nier_pad.c leaves alone;
 * the rest stays the cursor's and the fingers'.
 * MIT (see LICENSE). */
#ifndef NIER_PADNATIVE_H
#define NIER_PADNATIVE_H

#ifdef __cplusplus
extern "C" {
#endif

/* XInput's button bits, which pad-native.h speaks. */
enum {
  NIER_XI_UP = 0x0001, NIER_XI_DOWN = 0x0002, NIER_XI_LEFT = 0x0004, NIER_XI_RIGHT = 0x0008,
  NIER_XI_START = 0x0010, NIER_XI_BACK = 0x0020, NIER_XI_L3 = 0x0040, NIER_XI_R3 = 0x0080,
  NIER_XI_LB = 0x0100, NIER_XI_RB = 0x0200,
  NIER_XI_A = 0x1000, NIER_XI_B = 0x2000, NIER_XI_X = 0x4000, NIER_XI_Y = 0x8000,
  NIER_XI_LT = 0x10000, NIER_XI_RT = 0x20000,   /* the triggers, as buttons */
};
enum { NIER_SCREEN_FIELD, NIER_SCREEN_BATTLE, NIER_SCREEN_MENUS };

typedef struct {
  unsigned buttons;          /* NIER_XI_* held */
  float x, y;                /* the movement stick past its dead zone, -1..1, right and up positive */
  float ring_x, ring_y;      /* where the ring stands: shares of the screen from the bottom left */
  int aiming;                /* the right stick moves the ring this frame */
  int finger;                /* a real finger is on the screen */
  int ring_rest;             /* the ring is at rest (faded): A may mean a dialog's button */
} NierPadIn;

typedef struct {
  unsigned taken;            /* buttons the game side handled */
  int stick_taken;           /* the game moved with the stick */
  int park;                  /* the ring marks the focused control at park_x, park_y (as ring_x, ring_y) */
  float park_x, park_y;
  int screen;                /* NIER_SCREEN_* as last looked up */
  int direct;                /* the direct buttons are built in: X, ZL and ZR are no fingers */
} NierPadOut;

/* Once a frame on the engine's main thread. Does nothing (and takes nothing) until the game's
 * code is up. */
void nier_padnative_frame(const NierPadIn *in, NierPadOut *out);

/* An export of libil2cpp by name, or NULL (main.c). */
void *nier_il2cpp_symbol(const char *name);

#ifdef __cplusplus
}
#endif
#endif
