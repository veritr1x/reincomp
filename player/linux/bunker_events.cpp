// The Windows player's story and menu adaptations (native/bunker-events.h),
// on Linux: the same header, given the Linux player's calls into the game, its
// IL2CPP exports, Unity's main thread, a clock and Bunker's roulette code.
#include <cfenv> // glibc declares its exception flags before Remill adds ARM flag macros.
#include "runtime.h"
#include "bunker_events.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>
#include <fstream>
#include <string>
#include "../../host/real_time_controls.h"
#include "../../host/mod_tactics.h"
#include "../native/external-mods.h"
#include <unistd.h>
#include <vector>

extern "C" {
#include "roulette_ads.h"
#ifdef REINCOMP_STORY_LOG
#include "story_log.h"
#endif
}
void *linuxBunkerResolve(const char *name); // play_core.cpp: the IL2CPP API for Bunker's modules

extern "C" void DesktopBattleSelection(int);
void RealTimeBattleFrame(const bunker::battle::Display *,bunker::battle::Input *);
void RealTimeBattleHud(const bunker::battle::Display *,bunker::battle::MotionSample *);

namespace linux_events {
namespace {
#include "windows_names.inc"

// As the Windows player's BunkerShowRoulette: Bunker's roulette_ads.c plays the
// video's reward and close events (there is no ironSource on desktop).
void say(const char *line) { std::fprintf(stderr,"%s\n",line); }
bool showBunkerRoulette(void *object,void *method) {
    static const bool ready=roulette_ads_init(linuxBunkerResolve,say,nullptr)==0;
    if (ready) roulette_ads_show(object,method);
    return ready;
}

// As the Windows player's BunkerStoryLine: Bunker's story_log.c copies the line the text player shows.
void bunkerStoryLine(void *player) {
#ifdef REINCOMP_STORY_LOG
    story_log_text(player);
#else
    (void)player;
#endif
}

#include "../native/field-metadata.h"
#include "../native/bunker-events.h"
#include "../native/real-time-battle.h"
}

void install(LinuxGameCall run,LinuxGameSymbol find,const std::atomic<uint64_t> &unityThread) {
    bindHost(std::move(run),std::move(find),unityThread);
    bunker_events::install();
    real_time_battle::install();
    for (const auto &a:adaptations())
        std::fprintf(stderr,"Linux GameAssembly: Bunker adaptation %s at %#llx (%s)\n",a.name,
                     (unsigned long long)a.address,a.probe?"probe":"entry");
}

std::vector<Installed> adaptations() {
    std::vector<Installed> list;
    for (const auto &a:bunker_events::adaptations) list.push_back({a.address,a.name,a.probe!=nullptr});
    for (const auto &a:real_time_battle::adaptations) list.push_back({a.address,a.name,a.probe!=nullptr});
    return list;
}
}
