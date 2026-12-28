// Compile with MinGW g++ -std=c++17 field-load-queue.cpp -o field-load-queue.exe
#include <windows.h>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

using addr_t = uintptr_t;
union Register { addr_t qword; uint32_t dword; };
struct State { struct { Register x0, x30, pc; } gpr; };
struct Memory {};
static DWORD owner = GetCurrentThreadId();
static std::atomic<ULONGLONG> loadingOut{}, actorUpdated{};
static std::atomic<unsigned> actorConditions{};
static ULONGLONG now = 10000;
static int64_t micros;
static int queued = 4;
static constexpr addr_t executor = 0x8000;
static int iteratorState;
namespace battle_cleanup {
static addr_t defaultLoader;
static bool inBigHunt, results;
static bool paceRequests() { return results; }
}
namespace battle_entry {
static addr_t soundLoader;
static bool postpone;
static bool postponeAsset() {
    const bool once = postpone;
    postpone = false;
    return once;
}
}
namespace field_metadata {
template<class T> static T read(addr_t address) {
    if (address == executor + 0x10) return T(iteratorState);
    assert(address == executor + 0x2c);
    return T(queued);
}
}

#define GetTickCount64() ::now
#define QueryPerformanceFrequency(out) ((out)->QuadPart = 1000000)
#define QueryPerformanceCounter(out) ((out)->QuadPart = micros)
#include "../field-load-queue.h"
#undef QueryPerformanceCounter
#undef QueryPerformanceFrequency
#undef GetTickCount64

namespace field_load_queue {
static bool ready = true;
extern "C" Memory *GAME_SUB(83da6318)(State &s, addr_t, Memory *m) {
    s.gpr.x0.qword = ready;
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(83d9921c)(State &, addr_t, Memory *) { std::abort(); }
static unsigned preparations;
extern "C" Memory *GAME_SUB(83d8edcc)(State &s, addr_t, Memory *m) {
    ++preparations;
    micros += 1500;
    s.gpr.pc = s.gpr.x30;
    s.gpr.x0.qword = 0;
    return m;
}
}

int main() {
    using namespace field_load_queue;
    constexpr addr_t first = GAME_PC(83da6ccc), next = GAME_PC(83da6dec);
    auto check = [](addr_t caller, addr_t object = executor) {
        State s{};
        Memory memory;
        s.gpr.x0.qword = object;
        s.gpr.x30.qword = caller;
        auto result = canExecute(s, GAME_PC(83da6318), &memory);
        assert(result == &memory && s.gpr.pc.qword == caller);
        return s.gpr.x0.qword != 0;
    };
    loadingOut = now;
    assert(!executorBudgetMicros()); // Menu fade.
    battle_cleanup::defaultLoader = 1;
    auto deferred = [] {
        State s{};
        Memory memory;
        s.gpr.x0.qword = executor;
        s.gpr.x30.qword = GAME_PC(84d78500);
        assert(prepare(s, GAME_PC(83d8edcc), &memory) == &memory);
        assert(s.gpr.pc.qword == s.gpr.x30.qword);
        return s.gpr.x0.qword == 1;
    };
    assert(!deferred() && !prepareTicks);
    battle_entry::soundLoader = 1;
    assert(!deferred() && prepareTicks == 1500);
    assert(deferred() && preparations == 2);
    iteratorState = 1;
    assert(!deferred()); // A previously started coroutine always resumes.
    iteratorState = 0;
    prepareTicks = 0;
    assert(!deferred());
    battle_cleanup::inBigHunt = true;
    assert(!deferred());
    battle_cleanup::inBigHunt = false;
    battle_entry::soundLoader = 2;
    assert(!deferred());
    battle_entry::soundLoader = 0;
    assert(check(first));
    micros += 3999;
    assert(check(next));
    ++micros;
    assert(check(0x1234) && check(next, executor + 8));
    assert(!check(next));
    assert(check(first)); // The next LateUpdate always gets to make progress.
    ready = false;
    battle_entry::postpone = true;
    assert(!check(next) && !check(first));
    assert(battle_entry::postpone); // An idle executor cannot consume the busy one's reservation.
    ready = true;
    queued = 0;
    assert(check(first) && battle_entry::postpone);
    queued = 1;
    assert(check(0x1234));
    assert(!check(first)); // Leave even a single request queued for a heavy battle callback.
    assert(check(first));
    micros += 8000;
    assert(check(next));

    queued = 4;
    owner = 0;
    assert(check(first));
    micros += 8000;
    assert(check(next));
    owner = GetCurrentThreadId();
    battle_cleanup::defaultLoader = 0;
    assert(!executorBudgetMicros()); // Exit during the fade.
    battle_cleanup::defaultLoader = 1;
    now += 3000;
    assert(!executorBudgetMicros());
    battle_cleanup::results = true;
    assert(executorBudgetMicros() == 1500);
    prepareTicks = 0;
    assert(!deferred() && deferred());
    assert(check(first));
    micros += 1500;
    assert(!check(next));
    loading = true;
    assert(executorBudgetMicros() == 8000);
    loading = false;
    battle_cleanup::results = false;
    actorUpdated = now;
    actorConditions = 1;
    assert(!executorBudgetMicros()); // No field pacing for unrelated profiles.
    paceField = true;
    assert(executorBudgetMicros() == 750);
    now += 500;
    assert(!executorBudgetMicros());
    loading = true;
    assert(executorBudgetMicros() == 12000);
}
