/* nier_pad.h -- playing NieR Re[in]carnation with a controller.
 *
 * First the controller acts on the game itself, as on every other player (nier_padnative.h):
 *
 *   D-pad         on menus, questions and a paused battle: moves a focus between the game's own
 *                 controls; the ring marks the focused one. On the field: walks
 *   A             presses the focused control through its own handler
 *   B             presses a page's back arrow
 *   left stick    on the field: goes to the game's movement code
 *
 * What the game does not take that way becomes fingers, the only input it knows otherwise:
 *
 *   right stick   moves the ring (nx_pointer), which shows while it moves and fades a second
 *                 later; A taps where it stands. ZR and ZL always tap there
 *   left stick    a finger pushed the way the stick points, from where the ring stands on a
 *                 menu (scrolling the list under it) and from the lower left elsewhere
 *   B             Android's Back key: closes a window, opens the game's own quit question
 *
 * The other buttons act straight on the screen shown (nier_padnative.h). In a build without
 * Bunker's controller core they do nothing, but X taps the field's action button and ZR and
 * ZL tap at the ring. nx_pointer keeps - (gyro pointing on or off).
 */
#ifndef NIER_PAD_H
#define NIER_PAD_H

#include "unity_input_hook.h"   /* NxTouchIn */

/* Once a frame, after nxp_update. Writes the controller's fingers (the game's picture, y from
 * the bottom) to out and returns how many. Engine main thread. */
int nier_pad_update(NxTouchIn *out, int max, int *cursor_taps);

/* The finger id of the ring's tap. *cursor_taps above is 0 on a frame the game took A itself:
 * the ring's finger is then left out. */
#define NIER_CURSOR_ID 1000

/* 1 during the frame after B went down: the game is told Escape was pressed. */
int nier_pad_back_now(void);

#endif
