// What the log in the game (Bunker's story_hud.c; issue 63) gets of a frame's input: the same that Bunker's own stories are
// offered before the game. Both players use it. Include after host/mod_story.h.
#pragma once
#ifdef REINCOMP_STORY_LOG
extern "C" {
#include "story_hud.h"
}

// True while the log is open: nothing else gets the input then.
inline bool storyHudInput(const reincomp::stories::Input &input) {
    StoryHudInput next{};
    next.x=input.x; next.y=input.y;
    next.width=input.width; next.height=input.height;
    next.seconds=input.dt;
    next.press=input.click;
    next.choose=input.choose;
    next.held=input.pointerHeld;
    next.back=input.back;
    next.buttons=input.gameButtons!=0;
    next.vertical=input.vertical;
    return story_hud_input(&next)!=0;
}
#endif
