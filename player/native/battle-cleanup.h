#include "../../game/guest.h"
namespace battle_cleanup {
extern "C" Memory *GAME_SUB(8327d014)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82f90584)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82800f78)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832d2738)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832d2c8c)(State &,addr_t,Memory *);

constexpr addr_t cleanAsync = GAME_PC(82800f78);
constexpr addr_t forgetTask = GAME_PC(8410cf30);
constexpr addr_t afterWaveDispose = GAME_PC(832d29d8);
constexpr addr_t afterLoadingDispose = GAME_PC(830700dc);
constexpr addr_t afterSceneRelease = GAME_PC(828ab2c4);
// The original Big Hunt loader requests a global unused-asset scan after each wave.
static bool inBigHunt;
static unsigned deferredScans;
static ULONGLONG exitDeadline;
// ReleaseSceneAsync cleans the outgoing battle just before the loading
// screen appears. LoadSceneAsync requests the same global scan under cover.
enum class ReleasePhase { None, ExpectingRelease, WaitingForLoad };
static ReleasePhase releasePhase;
static ULONGLONG nextPressureCheck;
// The default loader spans all waves of a quest. Only its first loading
// screen disposal is eligible, never the same call from a field or menu.
static addr_t defaultLoader;
// The last StoreBattleProgress is followed by the reward assets and
// another batch of requests when the player closes the results screen.
static bool waveSaved, returningToMap;
static void savingWave() { waveSaved = true; }
static bool paceRequests() {
    return !inBigHunt && (returningToMap || (defaultLoader && waveSaved));
}
enum class EntryPhase { Idle, Loading, Fading, ScanStarted, Playing };
static EntryPhase phase;

// The first battle builds these metadata lists during scene activation and
// the first FinishWave snapshot. Resolve one list per loading frame using
// IL2CPP's own initialize_method entry. This runs neither the methods nor
// their class constructors. The original call sites still initialize on use.
static void prepareMetadata() {
    if (GetCurrentThreadId() != owner || phase != EntryPhase::Loading || inBigHunt) return;
    // 3.7.1 usage IDs passed to sub_825c6f04 in each method's prologue.
    static constexpr struct { unsigned global, jp; } lists[] = {
        {0x15c58, 0x156ae}, // TurnManager..ctor
        {0x15361, 0x14dc3}, // TimelinePlayer..ctor
        {0x0416d, 0x040cd}, // BattleTimelinePlayer..ctor
        {0x04b2d, 0x04a8c}, // CalculatorBattleComponentBase.RegisterBattleComponent
        {0x13c5f, 0x136dc}, // SkillBehaviourActivationDispatcher.Initialize
        {0x15a4b, 0x154a4}, // TurnBattleEventActorPlayAttackSkill..ctor
        {0x15a6f, 0x154c8}, // TurnBattleEventActorPlayRemoveAbnormalSkill..ctor
        {0x00168, 0x0015d}, // ActActorSkillSignal.Awake
        {0x13c1a, 0x13697}, // SkillActFlowManager.Initialize
        {0x00ade, 0x00a74}, // AnimationLeave.Setup
        {0x1533f, 0x14da1}, // TimelinePlayable..ctor
        {0x15b88, 0x155de}, // TurnBattleSnapshot..ctor
        {0x040c7, 0x04029}, // BattleProgressBinaryResolverGetFormatterHelper.GetFormatter
        {0x199e5, 0x19358}, // MessagePack.Unity.UnityResolveryResolverGetFormatterHelper..cctor
    };
    // The VM retains resolved metadata for its lifetime. Resume after a
    // cancelled or unusually short load only when another battle is loading.
    static unsigned next;
    if (next == std::size(lists)) return;
    const auto list = lists[next++];
#ifdef REINCOMP_JP
    threads->Run(GAME_PC(825c6f04), {list.jp});
#else
    threads->Run(GAME_PC(825c6f04), {list.global});
#endif
}

static thread_local unsigned disposingHudPools;

static Memory *disposeHudPool(State &state, addr_t pc, Memory *memory) {
    struct DisposalScope {
        DisposalScope() { ++disposingHudPools; }
        ~DisposalScope() { --disposingHudPools; }
    } scope;
    return GAME_SUB(8327d014)(state, pc, memory);
}

static Memory *completeBattleProgressAnimation(State &state, addr_t pc, Memory *memory) {
    if (disposingHudPools) {
        // Returning a pooled player can fire WithoutWinTurnBattleProgressUI's
        // completion after the battle configuration is gone. Advancing the old
        // wave here faults ReleaseSceneAsync and strands the field transition.
        state.gpr.pc.qword = state.gpr.x30.qword;
        return memory;
    }
    return GAME_SUB(82f90584)(state, pc, memory);
}

static void trace(const char *event) {
    static const bool enabled = std::getenv("REINCOMP_TRACE_BATTLE_CLEANUP") != nullptr;
    if (enabled) {
        if (auto log = std::fopen("battle-cleanup.log", "a")) {
            std::fprintf(log, "%llu %s %u\n", GetTickCount64(), event, deferredScans);
            std::fclose(log);
        }
    }
}

static void startScan() {
    const auto task = threads->Run(cleanAsync, {0, 0});
    threads->Run(forgetTask, {task, 0});
}

static void flush() {
    returningToMap = false;
    exitDeadline = 0;
    releasePhase = ReleasePhase::None;
    if (!deferredScans) return;
    trace("flush");
    deferredScans = 0;
    startScan();
}

static bool hasReserve(const MEMORYSTATUSEX &status) {
    constexpr uint64_t reserve = 4ull << 30;
    return status.ullAvailPhys > reserve && status.ullAvailPageFile > reserve;
}

static bool hasReserve() {
    MEMORYSTATUSEX status{sizeof(status)};
    return GlobalMemoryStatusEx(&status) && hasReserve(status);
}

static void beginDefault(State &s) {
    if (GetCurrentThreadId() != owner || inBigHunt) return;
    if (exitDeadline) flush();
    defaultLoader = s.gpr.x0.qword;
    waveSaved = returningToMap = false;
    phase = EntryPhase::Loading;
    trace("battle-load");
}

// PlayOutAsync is called while the loading screen still covers the battle.
static bool loadingOut() {
    if (GetCurrentThreadId() != owner) return false;
    returningToMap = false;
    if (releasePhase == ReleasePhase::WaitingForLoad) flush();
    if (phase != EntryPhase::Loading) return false;
    phase = EntryPhase::Fading;
    // Under pressure we cannot wait until the end of the quest. Start the
    // game's scan while the loading screen still covers the scene. Only the
    // corresponding disposal below can consume this early request.
    MEMORYSTATUSEX status{sizeof(status)};
    if (defaultLoader && !inBigHunt && !deferredScans && GlobalMemoryStatusEx(&status) && !hasReserve(status)) {
        phase = EntryPhase::ScanStarted;
        trace("entry-scan");
        startScan();
    }
    trace("battle-ready");
    return true;
}

static void endDefault(State &s, bool terminated) {
    if (GetCurrentThreadId() != owner || !defaultLoader || s.gpr.x0.qword != defaultLoader) return;
    returningToMap = terminated && waveSaved && phase == EntryPhase::Playing;
    waveSaved = false;
    defaultLoader = 0;
    if (terminated && phase == EntryPhase::Playing)
        releasePhase = ReleasePhase::ExpectingRelease;
    phase = EntryPhase::Idle;
    // The game's scene-release scan normally follows immediately. Reuse
    // Big Hunt's fallback if teardown skips it (including a cancelled load).
    if (deferredScans || releasePhase == ReleasePhase::ExpectingRelease) {
        trace("exit");
        exitDeadline = GetTickCount64() + 1000;
    }
}

extern "C" __declspec(dllexport) void ServiceBattleCleanup() {
    if (GetCurrentThreadId() != owner || !exitDeadline) return;
    const auto now = GetTickCount64();
    if (now >= exitDeadline) {
        flush();
    } else if (releasePhase == ReleasePhase::WaitingForLoad && now >= nextPressureCheck) {
        nextPressureCheck = now + 250;
        if (!hasReserve()) flush();
    }
}

static Memory *clean(State &state, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner)
        return GAME_SUB(82800f78)(state, pc, memory);

    const addr_t caller = state.gpr.x30.qword;
    const bool battleEntry = caller == afterLoadingDispose &&
                             (phase == EntryPhase::Fading || phase == EntryPhase::ScanStarted);
    bool completed = battleEntry && phase == EntryPhase::ScanStarted;
    if (battleEntry) phase = EntryPhase::Playing;
    const bool hunt = inBigHunt && deferredScans < 3 && (caller == afterWaveDispose || caller == afterLoadingDispose);
    if (completed) {
        trace("entry-scan-reused");
    } else if (releasePhase == ReleasePhase::ExpectingRelease && caller == afterSceneRelease &&
               !inBigHunt && GetTickCount64() < exitDeadline) {
        // Only the first release after normal termination can join the
        // incoming scene's scan. Under pressure keep the original one-second
        // exit deadline, just long enough for the loading panel to come in.
        MEMORYSTATUSEX status{sizeof(status)};
        if (GlobalMemoryStatusEx(&status)) {
            releasePhase = ReleasePhase::WaitingForLoad;
            if (hasReserve(status)) {
                const auto now = GetTickCount64();
                nextPressureCheck = now + 250;
                exitDeadline = now + 5000;
                trace("defer-release");
            } else {
                nextPressureCheck = exitDeadline;
                trace("cover-release");
            }
            ++deferredScans;
            completed = true;
        }
    } else if ((battleEntry && !deferredScans) || hunt) {
        if (hasReserve()) {
            ++deferredScans;
            trace("defer");
            completed = true;
        }
    }
    if (completed) {
        // A null awaiter encodes CompletedTask.
        state.gpr.x0.qword = 0;
        state.gpr.pc.qword = caller;
        return memory;
    }
    if (deferredScans) trace("collected-by-game");
    if (phase == EntryPhase::Playing) phase = EntryPhase::Idle;
    releasePhase = ReleasePhase::None;
    exitDeadline = 0;
    deferredScans = 0;
    return GAME_SUB(82800f78)(state, pc, memory);
}

template<recomp::Entry dispose>
static Memory *finish(State &state, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner)
        return dispose(state, pc, memory);

    const auto caller = state.gpr.x30.qword;
    const auto stack = state.gpr.sp.qword;
    inBigHunt = false;
    auto result = dispose(state, pc, memory);
    if (deferredScans && !exitDeadline && state.gpr.pc.qword == caller && state.gpr.sp.qword == stack) {
        // Returning to quests requests a scan as part of scene teardown.
        // Let that scan collect the outgoing waves. Other exit paths get a
        // bounded fallback from the player's main-thread maintenance tick.
        trace("exit");
        exitDeadline = GetTickCount64() + 1000;
    }
    return result;
}

static void install() {
    recomp::AddGuestDirectEntry(GAME_PC(8327d014), disposeHudPool);
    recomp::AddGuestDirectEntry(GAME_PC(82f90584), completeBattleProgressAnimation);
    // TurnBattleAssetLoaderDefault pre-initialize and terminate, plus its
    // base Dispose for loads cancelled before normal battle termination.
    recomp::AddGuestProbe(GAME_PC(834be68c), beginDefault);
    recomp::AddGuestProbe(GAME_PC(834be7cc), [](State &s) { endDefault(s, true); });
    recomp::AddGuestProbe(GAME_PC(832cf8e0), [](State &s) { endDefault(s, false); });
    // BigHunt.OnInitialize, pre-initialize asset load, and next-wave asset load.
    for (addr_t pc : {GAME_PC64(832d2bec), GAME_PC64(832d2688), GAME_PC64(832d25c8)})
        recomp::AddGuestProbe(pc, [](State &) {
            if (GetCurrentThreadId() != owner) return;
            if (exitDeadline) flush();
            inBigHunt = true;
        });
    recomp::AddGuestDirectEntry(cleanAsync, clean);
    recomp::AddGuestDirectEntry(GAME_PC(832d2738), finish<GAME_SUB(832d2738)>); // TerminateBattle
    recomp::AddGuestDirectEntry(GAME_PC(832d2c8c), finish<GAME_SUB(832d2c8c)>); // OnDispose
}
}
