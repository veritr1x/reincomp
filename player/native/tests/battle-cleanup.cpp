// Compile with MinGW g++ -std=c++17 battle-cleanup.cpp -o battle-cleanup.exe
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <vector>

using addr_t = uintptr_t;
using ULONGLONG = unsigned long long;
struct Register { addr_t qword = 0; };
struct State { struct { Register x0, x30, sp, pc; } gpr; };
struct Memory {};
struct MEMORYSTATUSEX { unsigned length; uint64_t ullAvailPhys, ullAvailPageFile; };
static unsigned owner = 1, current = owner;
static ULONGLONG clockMs = 1000;
static uint64_t physical = 8ull << 30, commit = physical;
static unsigned GetCurrentThreadId() { return current; }
static ULONGLONG GetTickCount64() { return clockMs; }
static bool GlobalMemoryStatusEx(MEMORYSTATUSEX *s) {
    s->ullAvailPhys = physical;
    s->ullAvailPageFile = commit;
    return true;
}
namespace recomp {
using Entry = Memory *(*)(State &, addr_t, Memory *);
static std::map<addr_t, void(*)(State &)> probes;
static std::map<addr_t, Entry> entries;
static void AddGuestProbe(addr_t pc, void(*probe)(State &)) { probes[pc] = probe; }
static void AddGuestDirectEntry(addr_t pc, Entry fn) { entries[pc] = fn; }
}
struct Calls {
    std::vector<addr_t> log, metadata;
    addr_t Run(addr_t fn, std::initializer_list<addr_t> args) {
        if (fn == 0x825c6f04) {
            assert(args.size() == 1);
            metadata.push_back(*args.begin());
        } else log.push_back(fn);
        return 0;
    }
} calls;
static auto *threads = &calls;
#include "../battle-cleanup.h"

static int collections, animationCompletions, poolDisposals;
namespace battle_cleanup {
extern "C" Memory *sub_82800f78(State &, addr_t, Memory *m) { ++collections; return m; }
extern "C" Memory *sub_832d2738(State &s, addr_t, Memory *m) { s.gpr.pc = s.gpr.x30; return m; }
extern "C" Memory *sub_832d2c8c(State &s, addr_t pc, Memory *m) { return sub_832d2738(s, pc, m); }
extern "C" Memory *sub_82f90584(State &s, addr_t, Memory *m) {
    ++animationCompletions;
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *sub_8327d014(State &s, addr_t, Memory *m) {
    ++poolDisposals;
    // Returning a player to the pool can synchronously invoke its completion.
    return recomp::entries.at(0x82f90584)(s, 0x82f90584, m);
}
}

int main() {
    using namespace battle_cleanup;
    install();
    State s;
    Memory memory;
    s.gpr.x30.qword = 0x1234;
    // Unhooked entries dispatch to the original game methods.
    recomp::entries.try_emplace(0x8327d014, sub_8327d014);
    recomp::entries.try_emplace(0x82f90584, sub_82f90584);
    auto completeAnimation = recomp::entries.at(0x82f90584);
    assert(completeAnimation(s, 0x82f90584, &memory) == &memory);
    assert(animationCompletions == 1);
    s.gpr.pc.qword = 0;
    assert(recomp::entries.at(0x8327d014)(s, 0x8327d014, &memory) == &memory);
    assert(poolDisposals == 1 && animationCompletions == 1 && s.gpr.pc.qword == 0x1234);
    completeAnimation(s, 0x82f90584, &memory);
    assert(animationCompletions == 2);

    auto request = [&](addr_t caller) {
        s.gpr.x30.qword = caller;
        recomp::entries.at(cleanAsync)(s, cleanAsync, nullptr);
    };
    auto enter = [&] { recomp::probes.at(0x832d2bec)(s); };
    auto leave = [&] { recomp::entries.at(0x832d2738)(s, 0x832d2738, nullptr); };
    auto startQuest = [&] {
        s.gpr.x0.qword = 0x7000;
        recomp::probes.at(0x834be68c)(s);
    };
    auto stopQuest = [&](addr_t loader, addr_t method = 0x834be7cc) {
        s.gpr.x0.qword = loader;
        recomp::probes.at(method)(s);
    };
    // The field disposes the same loading UI. A cancelled battle and a
    // pre-initialize call on a worker must not arm a later field transition.
    assert(!loadingOut());
    request(afterLoadingDispose);
    prepareMetadata();
    assert(calls.metadata.empty());
    startQuest();
    prepareMetadata();
    assert(calls.metadata.size() == 1);
    stopQuest(0x7000, 0x832cf8e0);
    prepareMetadata();
    assert(calls.metadata.size() == 1);
    assert(!loadingOut());
    current = 2;
    startQuest();
    current = owner;
    assert(!loadingOut());
    request(afterLoadingDispose);
    assert(collections == 2 && !deferredScans);

    startQuest();
    request(afterLoadingDispose);  // Too early, unrelated cleanup.
    current = 2;
    prepareMetadata();
    assert(calls.metadata.size() == 1);
    assert(!loadingOut());
    current = owner;
    prepareMetadata();
    assert(calls.metadata.size() == 2 && calls.metadata[0] != calls.metadata[1]);
    stopQuest(0x7777);  // Different loader.
    assert(loadingOut() && !loadingOut());
    prepareMetadata();
    assert(calls.metadata.size() == 2);
    request(afterWaveDispose);  // Only Big Hunt can defer a wave disposal.
    s.gpr.pc.qword = 0;
    request(afterLoadingDispose);
    assert(collections == 4 && deferredScans == 1 && !s.gpr.x0.qword && s.gpr.pc.qword == afterLoadingDispose);
    clockMs += 60000;
    ServiceBattleCleanup();
    assert(calls.log.empty());  // No maintenance flush in the middle of play.
    assert(!paceRequests());
    savingWave();
    assert(paceRequests());
    stopQuest(0x7000);
    assert(paceRequests());
    assert(exitDeadline);
    request(afterSceneRelease);  // Try Again and Done both release the scene.
    assert(collections == 4 && deferredScans == 2 && exitDeadline);
    assert(!s.gpr.x0.qword && s.gpr.pc.qword == afterSceneRelease);
    clockMs += 2100;
    ServiceBattleCleanup();
    assert(calls.log.empty());
    request(0x828a50c0);  // LoadSceneAsync collects the outgoing scene too.
    assert(collections == 5 && !exitDeadline && !deferredScans);
    assert(paceRequests() && !loadingOut() && !paceRequests());

    startQuest();
    for (int i = 0; i < 100; ++i) prepareMetadata();
    assert(calls.metadata.size() == 14 && calls.metadata.back() == 0x199e5);
    assert(loadingOut());
    physical = 3ull << 30;
    request(afterLoadingDispose);
    physical = 8ull << 30;
    request(afterLoadingDispose);  // The opportunity was consumed under pressure.
    assert(collections == 7 && !deferredScans);
    stopQuest(0x7000);
    startQuest();
    prepareMetadata();
    assert(calls.metadata.size() == 14);
    assert(loadingOut());
    request(afterLoadingDispose);
    stopQuest(0x7000, 0x832cf8e0);
    clockMs += 1000;
    ServiceBattleCleanup();
    ServiceBattleCleanup();
    assert((calls.log == std::vector<addr_t>{cleanAsync, forgetTask}));
    assert(!deferredScans && !exitDeadline);
    calls.log.clear();

    // Cancellation during the fade must not suppress the next menu scan.
    startQuest();
    assert(loadingOut());
    stopQuest(0x7000, 0x832cf8e0);
    request(afterLoadingDispose);
    assert(collections == 8 && !deferredScans);

    // A worker cannot consume the opportunity. A second main-thread
    // request runs normally even if the same loader is still alive.
    startQuest();
    assert(loadingOut());
    current = 2;
    request(afterLoadingDispose);
    current = owner;
    request(afterLoadingDispose);
    assert(collections == 9 && deferredScans == 1);
    request(afterLoadingDispose);
    stopQuest(0x7000);
    assert(collections == 10 && !deferredScans && !exitDeadline);
    collections = 0;

    // Under physical or commit pressure the scan starts before the fade.
    // The matching disposal must not start it again, even if headroom
    // recovers. Other callers, including worker threads, still collect.
    for (auto low : {&physical, &commit}) {
        *low = 4ull << 30;
        startQuest();
        current = 2;
        assert(!loadingOut() && calls.log.empty());
        current = owner;
        assert(loadingOut() && !loadingOut());
        assert((calls.log == std::vector<addr_t>{cleanAsync, forgetTask}));
        current = 2;
        request(afterLoadingDispose);
        current = owner;
        request(afterWaveDispose);
        assert(collections == 2);
        *low = 8ull << 30;
        s.gpr.x0.qword = 123;
        s.gpr.pc.qword = 0;
        request(afterLoadingDispose);
        assert(collections == 2 && !deferredScans && !s.gpr.x0.qword && s.gpr.pc.qword == afterLoadingDispose);
        request(afterLoadingDispose);
        stopQuest(0x7000);
        assert(collections == 3 && calls.log.size() == 2 && !exitDeadline);
        calls.log.clear();
        collections = 0;
    }

    commit = 3ull << 30;
    startQuest();
    assert(loadingOut());
    stopQuest(0x7000, 0x832cf8e0);
    request(afterLoadingDispose);  // A later field or menu still needs its own scan.
    assert(collections == 1 && calls.log.size() == 2 && !deferredScans && !exitDeadline);
    commit = 8ull << 30;
    calls.log.clear();
    collections = 0;

    // The release window is specific to a normal battle, its caller and
    // the main thread. A second call must still collect.
    auto finishQuest = [&] {
        startQuest();
        assert(loadingOut());
        request(afterLoadingDispose);
        stopQuest(0x7000);
    };
    finishQuest();
    current = 2;
    request(afterSceneRelease);
    current = owner;
    request(afterSceneRelease);
    assert(collections == 1 && deferredScans == 2);
    request(afterSceneRelease);
    assert(collections == 2 && !deferredScans && !exitDeadline);
    finishQuest();
    request(0x1234);
    request(afterSceneRelease);
    assert(collections == 4 && !exitDeadline);
    startQuest();
    assert(loadingOut());
    request(afterLoadingDispose);
    stopQuest(0x7000, 0x832cf8e0);
    request(afterSceneRelease);
    assert(collections == 5 && !exitDeadline);
    finishQuest();
    clockMs += 1001;
    request(afterSceneRelease);
    assert(collections == 6 && !exitDeadline);

    // Keep the low-memory safeguard even when only the incoming load
    // is missing. Pressure, the fade and timeout all flush exactly once.
    finishQuest();
    commit = 3ull << 30;
    request(afterSceneRelease);
    assert(collections == 6 && exitDeadline == clockMs + 1000);
    clockMs += 1000;
    ServiceBattleCleanup();
    assert((calls.log == std::vector<addr_t>{cleanAsync, forgetTask}));
    assert(!deferredScans && !exitDeadline);
    calls.log.clear();
    commit = 8ull << 30;
    for (int reason : {0, 1, 2}) {
        finishQuest();
        request(afterSceneRelease);
        if (reason == 0) {
            physical = 3ull << 30;
            clockMs += 250;
        } else if (reason == 1) {
            assert(!loadingOut());
        } else {
            clockMs += 5000;
        }
        ServiceBattleCleanup();
        physical = 8ull << 30;
        ServiceBattleCleanup();
        assert((calls.log == std::vector<addr_t>{cleanAsync, forgetTask}));
        assert(!exitDeadline && !deferredScans);
        calls.log.clear();
    }
    collections = 0;

    request(afterWaveDispose);
    assert(collections == 1);
    enter();
    physical = 3ull << 30;
    request(afterWaveDispose);
    physical = 8ull << 30;
    commit = 3ull << 30;
    request(afterLoadingDispose);
    commit = physical;
    current = 2;
    request(afterWaveDispose);
    current = owner;
    assert(collections == 4 && deferredScans == 0);

    request(afterLoadingDispose);
    request(afterWaveDispose);
    request(afterWaveDispose);
    assert(collections == 4 && deferredScans == 3 && s.gpr.pc.qword == afterWaveDispose);
    request(afterWaveDispose);
    assert(collections == 5 && deferredScans == 0);
    request(afterWaveDispose);
    leave();
    request(0x828ab2c4);  // The game's regular scene-release scan consumes the pending work.
    clockMs += 2000;
    ServiceBattleCleanup();
    assert(collections == 6 && calls.log.empty());

    enter();
    request(afterLoadingDispose);
    leave();
    ServiceBattleCleanup();
    assert(calls.log.empty());
    clockMs += 1000;
    ServiceBattleCleanup();
    ServiceBattleCleanup();
    assert((calls.log == std::vector<addr_t>{cleanAsync, forgetTask}));

    enter();
    request(afterWaveDispose);
    leave();
    enter();  // Starting another match before the deadline flushes the last one.
    assert(calls.log.size() == 4 && deferredScans == 0 && !exitDeadline);
}
