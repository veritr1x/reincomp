/* nier_pad.h -- playing NieR Re[in]carnation with a controller.
 *
 * The game only knows fingers. This turns the controller into them:
 *
 *   left stick    a finger held on the screen and pushed the way the stick points: walking in
 *                 the field and in the side-on stories, scrolling a list in a menu
 *   right stick   moves the cursor (nx_pointer); A, ZR or ZL tap where it points
 *   X             taps the field's action button (talk, enter, pick up)
 *   B             Android's Back key: closes a window, opens the game's own quit question
 *
 * nx_pointer keeps the rest: + shows or hides the cursor, L / R centre it, D-pad up / down
 * sets its speed, - turns gyro pointing on or off.
 */
#ifndef NIER_PAD_H
#define NIER_PAD_H

#include "unity_input_hook.h"   /* NxTouchIn */

/* Once a frame, after nxp_update. Writes the controller's fingers (the game's picture, y from
 * the bottom) to out and returns how many. */
int nier_pad_update(NxTouchIn *out, int max);

/* 1 during the frame after B went down: the game is told Escape was pressed. */
int nier_pad_back_now(void);

#endif
