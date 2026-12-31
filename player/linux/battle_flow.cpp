// Around a turn-based battle the game looks for unused assets, collects its heap and prepares code and metadata
// in single frames, also while the player already fights. The Windows player moves that under the loading
// screens and spreads it over frames (native/battle-*.h). This is the same code with the Linux player's host.
#include <cfenv> // glibc declares its exception flags before Remill adds ARM flag macros.
#include "runtime.h"
#include "cooperative_poll.h"
#include "battle_flow.h"
#include "../../host/load_gc.h"
#include "../../host/memory_room.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace linux_battles {
namespace {
#include "windows_names.inc"
using ULONGLONG=uint64_t;
struct MEMORYSTATUSEX { uint32_t dwLength; uint64_t ullAvailPhys,ullAvailPageFile; };
bool GlobalMemoryStatusEx(MEMORYSTATUSEX *status) {
    const auto room=memory_room::read();
    status->ullAvailPhys=status->ullAvailPageFile=room.available;
    return room.available!=0;
}
#define __declspec(attributes)
#include "../native/field-metadata.h"
#include "../native/battle-cleanup.h"
#include "../native/battle-entry.h"
#include "../native/battle-results.h"
#undef __declspec

// Once, as the loading screen begins to leave the battle: better a collection there than in the first waves.
void prepareHeap() {
    static const load_gc::Api gc{
        [] { return bool(threads->Run(modules->Symbol(handle,"il2cpp_gc_is_disabled"))&0xff); },
        [] { return bool(threads->Run(modules->Symbol(handle,"il2cpp_gc_is_incremental"))&0xff); },
        [] { return int64_t(threads->Run(modules->Symbol(handle,"il2cpp_gc_get_used_size"))); },
        [] { return int64_t(threads->Run(modules->Symbol(handle,"il2cpp_gc_get_heap_size"))); },
        [](int generation) { threads->Run(modules->Symbol(handle,"il2cpp_gc_collect"),{addr_t(generation)}); }
    };
    load_gc::Policy::collectIfNeeded(gc,false,nullptr,true);
}
}

void install(LinuxGameCall run,LinuxGameSymbol find,const std::atomic<uint64_t> &unityThread) {
    bindHost(std::move(run),std::move(find),unityThread);
    battle_cleanup::install();
    battle_entry::install();
    battle_results::install();
    recomp::AddGuestProbe(GAME_PC(8306e6d4),[](State &) { // the loading screen's PlayOutAsync
        if (battle_cleanup::loadingOut()) prepareHeap();
    });
}

void frame() {
    battle_cleanup::ServiceBattleCleanup();
    battle_cleanup::prepareMetadata();
    battle_entry::prepareNext();
}
}
