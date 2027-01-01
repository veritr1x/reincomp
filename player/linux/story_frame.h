// The story's recent dialogue, its pause and the buttons for both (Bunker's story_log.c, story_pause.c and story_hud.c;
// issue 63), as the Windows player's storyFrame does (native-frame-log.h). Each line the game shows goes to
// save/dialogue.log, which the log in the game reads. The story pauses for the key (P), for the button beside the game's
// SKIP, and while the log is open. save/story_buttons.conf says which buttons show (Pod Programs > Mods).
// Call once a frame on Unity's main thread.
#pragma once
#ifdef REINCOMP_STORY_LOG
#include <cstdio>
#include <cstdlib>
#include <string>
extern "C" {
#include "story_log.h"
#include "story_pause.h"
#include "story_hud.h"
}

inline void linuxStoryFrame(void *(*resolve)(const char *),void (*say)(const char *),bool story) {
    struct Ready { bool log=false,pause=false,hud=false; };
    static const Ready ready=[&] {
        // The launcher's layout: the server's data is $REINCOMP_PLAYER_DATA/save (launcher/layout.go).
        const char *data=std::getenv("REINCOMP_PLAYER_DATA");
        if (!data || !*data) return Ready{};
        const std::string save=std::string(data)+"/save/";
        Ready r{story_log_init(resolve,say,(save+"dialogue.log").c_str())==0,
                story_pause_init(resolve,say)==0};
        r.hud=r.log && r.pause && story_hud_init(resolve,say,(save+"dialogue.log").c_str(),(save+"story_buttons.conf").c_str())==0;
        std::fprintf(stderr,"Story: recent dialogue %s, pause %s\n",r.log ? "on" : "not available",r.pause ? "on" : "not available");
        return r;
    }();
    if (ready.log) story_log_tick();
    if (ready.hud) story_hud_frame(story);
    if (ready.pause) story_pause_frame(story);
}
#endif
