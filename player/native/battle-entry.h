#pragma once
#include "../../game/guest.h"
#include <iterator>
#include <string_view>

namespace battle_entry {
extern "C" Memory *GAME_SUB(83a05030)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(83a0523c)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(83a04b64)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(83a04d3c)(State &, addr_t, Memory *);
using field_metadata::read;

// Only divide the three known 3.7.1 setup sequences. Keep the last
// callback, which can request a transition, after all preparation.
struct Sequence {
    unsigned count, firstEnd, secondEnd;
    std::string_view names[10];
};
static constexpr Sequence sequences[] = {
#ifdef REINCOMP_JP
    {3, 1, 3, {"FactoryBattleField", "FactoryBattleSeBegin", "TransitionCompletedConductor"}},
#else
    {3, 1, 2, {"FactoryBattleField", "FactoryBattleSeBegin", "TransitionCompletedConductor"}},
#endif
    {7, 1, 2, {"QuestSetupBattleActorWeapon", "QuestSetupBattleActorPlayableAsset",
        "QuestSetupBattleActorAct", "QuestSetupBattleParameterActorStatus", "QuestSetupBattleScreenToWorldRay",
        "QuestSetupBattleCameraController", "TransitionCompletedConductor"}},
    {10, 4, 5, {"QuestSetupBattleManagerSkill", "BattleSetupActorManager", "BattleSetupManagerLotteryDefaultSkill",
        "BattleSetupParty", "ConductorFactoryComponents", "BattleSetupRelationTableTeam",
        "BattleSetupRelationTableParty", "BattleSetupRelationTableActor",
        "BattleSkillConductorStartCooltimeCount", "TransitionGoTo"}},
};
struct Batch {
    addr_t machine, state, loader;
    const Sequence *sequence;
    unsigned first, end;
    addr_t list;
    uint32_t version;
    unsigned completed = 0, base = 0;
    addr_t source = 0, collection = 0;
    addr_t preparedActors[3]{};
    bool repeat = false;
};
// Owner thread only. Across frames retain identities, never a guest call
// frame or an unrooted component to call later.
static Batch pending{}, active{};
static addr_t reservedLoader;
static addr_t soundLoader;
static unsigned reservations;
static bool enteringBattle() {
    using battle_cleanup::EntryPhase;
    return battle_cleanup::defaultLoader && !battle_cleanup::inBigHunt &&
           (battle_cleanup::phase == EntryPhase::Fading || battle_cleanup::phase == EntryPhase::ScanStarted);
}
// DefaultBattleLoader lives through the whole quest. Global repeats the
// setup graph on each wave, after the entry loading screen has gone away.
static bool laterWave() {
#ifdef REINCOMP_JP
    return false;
#else
    return battle_cleanup::defaultLoader && !battle_cleanup::inBigHunt &&
           battle_cleanup::phase == battle_cleanup::EntryPhase::Playing;
#endif
}
static void reserve(unsigned ticks = 1) {
    reservedLoader = battle_cleanup::defaultLoader;
    reservations = ticks;
}
static bool postponeAsset() {
    if (!reservations || reservedLoader != battle_cleanup::defaultLoader || !enteringBattle()) {
        reservations = 0;
        return false;
    }
    --reservations;
    return true;
}
#ifndef REINCOMP_JP
#include "battle-preparation.h"

// Global 3.7.1. Once a wave has been saved, prepare one closed generic
// per render interval. No user rows, responses or update calls are cached.
static void prepareResults() {
    static constexpr unsigned types[] = {
        // FinishMainQuest response and continuations
        92349, 92340, 70182, 74354, 32410, 32412, 32414, 101557, 34887, 65591, 66026, 66070, 66068,
        // UserDataBinder's row iterators, buffers, lists and dictionaries
        60982, 60987, 57344, 57351, 55663, 61278, 61281, 43858, 58751, 43848,
        61518, 61523, 58286, 58293, 56008, 60918, 60923, 56946, 56953, 55540,
        61410, 61415, 59467, 59474, 56365, 60978, 60981, 57283, 42706,
        // Result models and ordering
        65588, 74193, 74143, 90548, 90552, 89502, 90559, 74149, 74150, 35014, 35009, 74145,
        74246, 74252, 88723, 74251, 74254, 74243, 74271, 74248, 74249, 89500, 85276, 73950,
        74158, 74157, 74280, 74397, 74393, 74391, 74387,
    };
    // OnCreatedSubFlowQuestResult and SetupBeforeFinishQuestAPI
    static constexpr unsigned methods[] = {
        0x11ead, 0x038a5, 0x16793, 0x11ea8, 0x14b8f, 0x0387d, 0x1642a, 0x053f5,
        0x14b9c, 0x14b8c, 0x14b8d, 0x0539c, 0x0539a, 0x05396, 0x053fb, 0x0539d,
        0x11e9c, 0x04cdd, 0x05148, 0x05145, 0x05147, 0x0514f, 0x0535e, 0x04c5f,
        0x04c50, 0x04c53, 0x04c55, 0x04c52, 0x04c4f, 0x05df0, 0x0696c, 0x14b91,
    };
    static size_t next;
    if (next == std::size(types)) return;
    const auto table = read<addr_t>(field_metadata::registrationSlot);
    if (!table) return;
    if (next < std::size(methods)) threads->Run(GAME_PC(825c6f04), {methods[next]});
    field_metadata::prepareType(table, types[next++]);
}

// The first timeline starts after the setup conductors. Prepare track
// metadata during the fade, then the first wave's snapshot collections.
static void prepareFirstWave() {
    static constexpr unsigned tracks[] = {
        0x15356, 0x1145f, 0x1533e, 0x1533b, 0x132a8, 0x114a5, 0x114a6, 0x132a9,
        0x11498, 0x132a5, 0x132a6, 0x1533f, 0x1149c, 0x114a0, 0x11487, 0x1147c,
        0x114a4, 0x11489, 0x15338, 0x15337, 0x15596, 0x155ae, 0x155aa, 0x155ab,
        0x155b1, 0x1533a, 0x15588, 0x155a0, 0x15578, 0x15590, 0x1558f, 0x15594,
        0x15591, 0x15593, 0x114c4, 0x114c5, 0x15579, 0x1558d, 0x132a7, 0x114a7,
        0x15302, 0x155a9, 0x15325, 0x15268, 0x15270, 0x11477, 0x1149b, 0x1147b,
        0x114a2, 0x1147a, 0x1149f, 0x15267, 0x11476, 0x1563b, 0x11483, 0x1147e,
        0x1149d, 0x11463, 0x132a0, 0x114b4, 0x114ba, 0x114b3, 0x114ad, 0x114b6,
    };
    static constexpr unsigned snapshot[] = {
        97378, 97318, 45242, 97407, 97400, 97343, 97344, 97385, 97379, 97380,
        97337, 97338, 97339, 97399, 69543, 97833, 97824, 97882, 97873, 97908,
        97886, 91441, 100480, 100443, 105954, 17742, 105955, 105956, 105957,
        105953, 105951, 100474, 100391, 100386, 100383, 100380, 100381, 100399,
        100401, 100441, 100442, 100434, 100431, 100385, 100417, 100418, 100416,
        100405, 100455, 100411, 100468, 100379, 100375, 100398, 100392, 100430,
        100425, 100415, 100469, 100407, 100463, 100403, 100448, 100413, 100464,
        100409, 100456, 100421, 100419, 100479, 100438, 100439, 100478,
    };
    static size_t method, next;
    if (next == std::size(snapshot)) return;
    const auto table = read<addr_t>(field_metadata::registrationSlot);
    if (!table) return;
    if (method < std::size(tracks)) {
        for (unsigned i = 0; i < 3 && method < std::size(tracks); ++i)
            threads->Run(GAME_PC(825c6f04), {tracks[method++]});
    } else if (laterWave()) {
        field_metadata::prepareType(table, snapshot[next++]);
    }
}
#endif

// Closed List<T> and Dictionary<TKey,TValue> specializations first inflated
// on the Global 3.7.1 battle route. Resolve up to four types per loading frame. The VM
// keeps the result, so a short or cancelled load can resume next time.
static void prepareNext() {
    if (GetCurrentThreadId() != owner) return;
    const bool reset = battle_cleanup::inBigHunt || battle_cleanup::phase == battle_cleanup::EntryPhase::Loading;
#ifndef REINCOMP_JP
    if (movers.size && (reset || movers.loader != battle_cleanup::defaultLoader)) cancelMovers();
#endif
    if (reset || pending.loader != battle_cleanup::defaultLoader) pending = {};
    if (reset || soundLoader != battle_cleanup::defaultLoader) soundLoader = 0;
    if (reset || reservedLoader != battle_cleanup::defaultLoader || !enteringBattle()) reservations = 0;
#ifndef REINCOMP_JP
    if (battle_cleanup::waveSaved && laterWave()) prepareResults();
    else if (enteringBattle() || laterWave()) prepareFirstWave();
    if (battle_cleanup::inBigHunt || battle_cleanup::phase != battle_cleanup::EntryPhase::Loading) return;
    static constexpr unsigned types[] = {
        102618, 99121, 99105, 99425, 99485, 99460,                      // components
        93589, 101218, 94829, 103188, 22972, 63260, 88156, 100861,       // actors
        102602, 97198, 102677, 99339, 102693, 99518, 99511, 98955, 93207, // field
        22672, 22696, 23028, 22939, 22736, 22596, 98580,                // first timeline
        22642, 22863, 23104, 22895, 23047, 22733, 88295,                // SortClips
        98488, 98504, 98479, 98485, 98474, 98495, 98501, 99541, 45219, // first field
        91480, 98942, 98460, 97813, 97862, 99380, 99382, 99381, 99379,
        44950, 44941, 99704, 32360, 32362, 32364, 101552, 34882, 66034, 66030, 66111,
    };
    // initialize_method lists seen on the same build. Resolve the first
    // animation graph's metadata before its first camera submission. These
    // are VM lookups only, so the directors still start at their usual time.
    static constexpr unsigned methods[] = {
        // Start with the resolver and the five snapshot formatters. Their
        // field lookups can run alongside the rest of the metadata work.
        0x040c7, 0x040c8, 0x15b84, 0x15929, 0x15890, 0x15b7c, 0x15b61, 0x040c9,
        0x15304, 0x1559b, 0x15587, 0x15339, 0x1557c, // TimelineAsset and ScriptPlayable
        0x0873d, 0x08733, 0x0050d, 0x0050a, 0x004dc, 0x004d9, // track bindings
        0x06be9, 0x06be6, 0x06bef, 0x06bf8, 0x06bee, 0x06bf7, 0x06bf6, // animation tracks
        0x1526c, 0x07578, 0x0ba4e,
        0x0b3aa, 0x0a280, 0x024e9, 0x0b99c, 0x0b7c8, 0x0b737, // audio and actor setup
        0x0056d, 0x00adf, 0x0f76f, 0x11f6a, 0x0ba2c, 0x0b723, 0x15351, 0x1535c,
        0x10dfc, 0x15aec, 0x0a823, 0x040fb, 0x0f5f6, 0x0b65b, 0x03f9b,
        0x13c5f, 0x13c5e, 0x04104, 0x03e43, 0x11f9c, 0x0b66a,
        0x147b6, 0x040d4, 0x15b86, // StoreBattleProgress
    };
    static size_t next;
    static size_t method;
    // Only 16 to 22 updates were available before PlayOutAsync, even on
    // multi-second loads. Start field lookups after the two resolver batches.
    if (method >= 8) prepareSnapshotFields();
    if (next == std::size(types) && method == std::size(methods)) return;
    const auto table = field_metadata::read<addr_t>(field_metadata::registrationSlot);
    if (!table) return;
    for (unsigned i = 0; i < 4 && next < std::size(types); ++i)
        field_metadata::prepareType(table, types[next++]);
    for (unsigned i = 0; i < 4 && method < std::size(methods); ++i)
        threads->Run(GAME_PC(825c6f04), {methods[method++]});
    if (method == 8) prepareFormatters();
#endif
}

// A state contains a list of conductors. Match both ends of a transition
// so unrelated graphs using any one of these components keep their timing.
static const char *conductorName(addr_t items, unsigned index) {
    const auto component = items ? read<addr_t>(items + 0x20 + index * sizeof(addr_t)) : 0;
    const auto klass = component ? read<addr_t>(component) : 0;
    return klass ? read<const char *>(klass + 0x10) : nullptr;
}
static const char *firstConductor(addr_t state) {
    const auto list = read<addr_t>(state + 0x48);
    if (!list || read<int32_t>(list + 0x18) < 1) return nullptr;
    return conductorName(read<addr_t>(list + 0x10), 0);
}

static const Sequence *sequenceFor(addr_t list) {
    if (!list) return nullptr;
    const auto count = read<uint32_t>(list + 0x18);
    for (const auto &sequence : sequences) {
        if (sequence.count != count) continue;
        const auto items = read<addr_t>(list + 0x10);
        if (!items || read<addr_t>(items + 0x18) < count) return nullptr;
        for (unsigned i = 0; i < count; ++i) {
            const auto name = conductorName(items, i);
            if (!name || sequence.names[i] != name) return nullptr;
        }
        return &sequence;
    }
    return nullptr;
}

// NodeState.Activate retains the node in x19 and the list index in x23.
// Keep its own checks and skip only void enable calls outside this batch.
static Memory *activateConductor(State &s, addr_t pc, Memory *memory) {
    const auto caller = s.gpr.x30.qword;
    if (caller == GAME_PC(83a05140) && GetCurrentThreadId() == owner && active.sequence &&
        s.gpr.x19.qword == active.state && s.gpr.x1.qword == 1) {
        const auto index = s.gpr.x23.qword;
#ifndef REINCOMP_JP
        if (index == 1 && active.sequence->count == 3 && active.first == 2 && active.source)
            return startSound(s, memory);
        if (index == active.first && active.sequence->count == 7 && index == 1 && prepareActors()) {
            s.gpr.pc.qword = caller;
            return memory;
        }
        if (index == active.first && active.sequence->count == 10 && index == 4 && active.completed)
            return resumeRegistration(s, memory);
#endif
        if (index < active.first || index >= active.end) {
            s.gpr.pc.qword = caller;
            return memory;
        }
    }
    return GAME_SUB(83a0523c)(s, pc, memory);
}

static Memory *queueNext(addr_t machine, addr_t state, bool resumed, Memory *memory) {
    const auto next = read<addr_t>(machine + 0xc0);
    const auto mode = read<uint32_t>(machine + 0xd0);
    if (!next || (mode != 1 && mode != 2)) return memory;
    const auto source = firstConductor(state), target = firstConductor(next);
    if (!source || !target) return memory;
    const std::string_view from = source, to = target;
    const bool field = (from == "QuestSetupBattleGame" && to == "FactoryBattleField") ||
                       (from == "ResetBattle" && to == "QuestSetupBattleGame");
    const bool party = from == "QuestSetupBattleParty" && to == "QuestSetupBattleActor";
    const bool hud = from == "QuestSetupBattlePlayerBehaviourObserver" && to == "QuestSetupBattleHeadUpDisplayCanvas";
    const bool actors = from == "QuestSetupBattleActor" && to == "QuestSetupBattleSkill";
    const bool components = from == "QuestSetupBattleManagerSkill" && to == "QuestSetupBattleActorReferenceActor";
    if (!field && (mode != 1 || (!actors && !components && !party && !hud))) return memory;
    // TransitionInternal uses 1 for immediate and 2 for queued. Leave the
    // pending state in the game's queue and let LateUpdate dispatch it.
    if (mode == 1) memory = __remill_write_memory_32(memory, machine + 0xd0, 2);
    // DoNextState also runs at the end of LateUpdate. Use its one-frame
    // hold for initial setup and transitions requested by a resumed batch.
    if (field || resumed) memory = __remill_write_memory_8(memory, machine + 0xea, 1);
    // Draining sound bundles while the HUD prefab loads can force a
    // synchronous asset lookup to wait for the whole prefab. Give its
    // asynchronous load and deserialization a short head start.
    if (party || components) reserve();
    if (hud) reserve(4);
    battle_cleanup::trace(field ? "queue-field" : party ? "queue-actors" : hud ? "queue-hud" :
                          actors ? "queue-skills" : "queue-references");
    return memory;
}

static Memory *runBatch(Batch batch, State &s, Memory *memory) {
    const auto caller = s.gpr.x30.qword, stack = s.gpr.sp.qword;
    const auto previous = active;
    if (batch.sequence) battle_cleanup::trace(batch.sequence->names[batch.first].data());
    active = batch;
    memory = GAME_SUB(83a05030)(s, GAME_PC(83a05030), memory);
    batch = active;
    active = previous;
    if (s.gpr.pc.qword != caller || s.gpr.sp.qword != stack ||
        batch.loader != battle_cleanup::defaultLoader || read<addr_t>(batch.machine + 0xb8) != batch.state)
        return memory;
    if (batch.sequence && batch.end < batch.sequence->count && !read<addr_t>(batch.machine + 0xc0)) {
        if (!batch.repeat) {
            batch.first = batch.end;
            batch.end = batch.first == batch.sequence->firstEnd ? batch.sequence->secondEnd : batch.sequence->count;
            batch.completed = 0;
        }
        batch.repeat = false;
        if (batch.end < batch.sequence->count || batch.sequence->count == 3) reserve();
        pending = batch;
        return memory;
    }
    return queueNext(batch.machine, batch.state, batch.first != 0, memory);
}

static Memory *activate(State &s, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner) return GAME_SUB(83a05030)(s, pc, memory);
    const auto machine = s.gpr.x19.qword, state = s.gpr.x0.qword;
    const bool change = s.gpr.x30.qword == GAME_PC(83a0f100);
#ifndef REINCOMP_JP
    if (movers.size && state && !s.gpr.x1.qword && itemAt(field(state, 0x48), 0) == movers.conductor)
        cancelMovers();
#endif
    if (pending.state && (pending.state == state || pending.loader != battle_cleanup::defaultLoader ||
                          (change && pending.machine == machine))) {
        pending = {};
        reservations = 0;
    }
    // Only ChangeState's enable call keeps the live machine in x19 here.
    const bool wave = laterWave();
    if (!change || !state || !machine || s.gpr.x1.qword != 1 || (!enteringBattle() && !wave) ||
        read<addr_t>(machine + 0xb8) != state)
        return GAME_SUB(83a05030)(s, pc, memory);
    const auto list = read<addr_t>(state + 0x48);
    const auto sequence = pending.state || active.state ? nullptr : sequenceFor(list);
    // Leave combat, skill and camera states alone. The one-conductor HUD
    // predecessor also needs a turn to yield before the mover factory runs.
    if (wave && !sequence) {
        if (!list || read<uint32_t>(list + 0x18) != 1)
            return GAME_SUB(83a05030)(s, pc, memory);
        const auto name = firstConductor(state);
        if (name && std::string_view(name) == "StoreBattleProgress") {
            battle_cleanup::savingWave();
            battle_cleanup::trace("wave-save");
        }
        if (!name || std::string_view(name) != "QuestSetupBattlePlayerBehaviourObserver")
            return GAME_SUB(83a05030)(s, pc, memory);
    }
    Batch batch{machine, state, battle_cleanup::defaultLoader, sequence, 0, 0, list, 0};
    if (sequence) {
        batch.end = sequence->firstEnd;
        batch.version = read<uint32_t>(list + 0x1c);
    }
    return runBatch(batch, s, memory);
}

// Match the live machine and state supplied by the game's own update loop.
// Wait to run behaviours until every conductor has been enabled.
static bool currentBatch(const State &s) {
    return GetCurrentThreadId() == owner && pending.state && !battle_cleanup::inBigHunt &&
           pending.loader == battle_cleanup::defaultLoader && pending.machine == s.gpr.x19.qword &&
           pending.state == s.gpr.x0.qword && read<addr_t>(s.gpr.x19.qword + 0xb8) == s.gpr.x0.qword;
}
static Memory *update(State &s, addr_t pc, Memory *memory) {
    if (s.gpr.x30.qword == GAME_PC(83a0f750) && currentBatch(s)) {
        s.gpr.pc.qword = s.gpr.x30.qword;
        return memory;
    }
    return GAME_SUB(83a04b64)(s, pc, memory);
}
static Memory *lateUpdate(State &s, addr_t pc, Memory *memory) {
#ifndef REINCOMP_JP
    if (s.gpr.x30.qword == GAME_PC(83a0f86c) && GetCurrentThreadId() == owner)
        memory = serveMover(s, memory);
#endif
    if (s.gpr.x30.qword != GAME_PC(83a0f86c) || !currentBatch(s))
        return GAME_SUB(83a04d3c)(s, pc, memory);
    auto batch = pending;
    pending = {};
    // If the list changed, let ActivateInternal check enabled flags itself.
    const auto list = read<addr_t>(s.gpr.x0.qword + 0x48);
    if (list != batch.list || read<uint32_t>(list + 0x1c) != batch.version || sequenceFor(list) != batch.sequence)
        batch.sequence = nullptr;
    s.gpr.x1.qword = 1;
    return runBatch(batch, s, memory);
}
} // namespace battle_entry
