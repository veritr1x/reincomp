#pragma once
// What the Windows player does around turn-based battles, on Linux (battle_flow.cpp).
#include "bunker_events.h"

namespace linux_battles {
// Registers the entries (before PublishGuestOverrides). The arguments are linux_events::install's.
void install(LinuxGameCall run,LinuxGameSymbol find,const std::atomic<uint64_t> &unityThread);
// Unity's main thread, once a frame.
void frame();
}
