/* Optional Overview, Pod Programs and Archive on the Bunker host. See tools/bunker_view.py. */
#ifndef NIER_BUNKER_VIEW_H
#define NIER_BUNKER_VIEW_H

#include <stdint.h>

enum { VIEW_OFF, VIEW_ACTIVE, VIEW_CLOSED, VIEW_FAILED };

/* The first three run on the game thread. A nonzero input result consumes that
 * frame, including the button or touch that closes the view. */
int nier_view_open(void);
int nier_view_pad(uint64_t held, float dx, float dy, float scroll);
int nier_view_touch(int down, float x, float y);
/* GL thread. Returns 1 while waiting for the first frame. */
int nier_view_draw(void);

#endif
