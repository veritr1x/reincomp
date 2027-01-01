#pragma once
// Whether the system's pointer is out of the way: while the controller is used, until the mouse is. Asked once
// a frame by the Windows player (desktop-input.h), the Linux player (play_controller.h) and the Linux window
// over the game (bunker_window/game.c), so this is C.
#include <stdbool.h>

typedef struct {
    unsigned last;     // what was held the last time
    bool wait, aside;  // wait: the mouse was used since, and only a fresh press counts
} PointerAside;

// held: a bit for each button, trigger and stick of the controller that is not at rest.
static inline bool pointer_aside(PointerAside *p, unsigned held, bool mouse) {
    const bool fresh = (held & ~p->last) != 0;
    p->last = held;
    if (mouse) {
        p->aside = false;
        // A stick that never quite rests must not take the pointer from a hand on the mouse.
        p->wait = held != 0;
    } else {
        if (fresh || !held) p->wait = false;
        if (held && !p->wait) p->aside = true;
    }
    return p->aside;
}
