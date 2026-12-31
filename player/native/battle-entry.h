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
    {3, 1, 2, {"FactoryBattleField", "FactoryBattleSeBegin", "TransitionCompletedConductor"}},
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
// DefaultBattleLoader lives through the whole quest. The game repeats the
// setup graph on each wave, after the entry loading screen has gone away.
static bool laterWave() {
    return battle_cleanup::defaultLoader && !battle_cleanup::inBigHunt &&
           battle_cleanup::phase == battle_cleanup::EntryPhase::Playing;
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
// These are indices in each 3.7.1 metadata table, not guest addresses.
// Pair by closed type or by the ordered list of destinations initialized.
struct MetadataIndex {
    unsigned global, jp;
    constexpr unsigned index() const {
#ifdef REINCOMP_JP
        return jp;
#else
        return global;
#endif
    }
};
#include "battle-preparation.h"

// Once a wave has been saved, prepare one closed generic
// per render interval. No user rows, responses or update calls are cached.
static void prepareResults() {
    static constexpr MetadataIndex types[] = {
        // FinishMainQuest response and continuations
        {92349, 91973}, {92340, 91964}, {70182, 69827}, {74354, 73992}, {32410, 32074},
        {32412, 32076}, {32414, 32078}, {101557, 101179}, {34887, 34550}, {65591, 65248},
        {66026, 65683}, {66070, 65727}, {66068, 65725},
        // UserDataBinder's row iterators, buffers, lists and dictionaries
        {60982, 60641}, {60987, 60646}, {57344, 57003}, {57351, 57010}, {55663, 55322},
        {61278, 60937}, {61281, 60940}, {43858, 43517}, {58751, 58410}, {43848, 43507},
        {61518, 61177}, {61523, 61182}, {58286, 57945}, {58293, 57952}, {56008, 55667},
        {60918, 60577}, {60923, 60582}, {56946, 56605}, {56953, 56612}, {55540, 55199},
        {61410, 61069}, {61415, 61074}, {59467, 59126}, {59474, 59133}, {56365, 56024},
        {60978, 60637}, {60981, 60640}, {57283, 56942}, {42706, 42367},
        // Result models and ordering
        {65588, 65245}, {74193, 73831}, {74143, 73781}, {90548, 90172}, {90552, 90176},
        {89502, 89126}, {90559, 90183}, {74149, 73787}, {74150, 73788}, {35014, 34677},
        {35009, 34672}, {74145, 73783},
        {74246, 73884}, {74252, 73890}, {88723, 88347}, {74251, 73889}, {74254, 73892},
        {74243, 73881}, {74271, 73909}, {74248, 73886}, {74249, 73887}, {89500, 89124},
        {85276, 84928}, {73950, 73588},
        {74158, 73796}, {74157, 73795}, {74280, 73918}, {74397, 74035}, {74393, 74031},
        {74391, 74029}, {74387, 74025},
    };
    // OnCreatedSubFlowQuestResult and SetupBeforeFinishQuestAPI
    static constexpr MetadataIndex methods[] = {
        {0x11ead, 0x119a4}, {0x038a5, 0x03819}, {0x16793, 0x161db}, {0x11ea8, 0x1199f},
        {0x14b8f, 0x14607}, {0x0387d, 0x037f2}, {0x1642a, 0x15e77}, {0x053f5, 0x0534c},
        {0x14b9c, 0x14614}, {0x14b8c, 0x14604}, {0x14b8d, 0x14605}, {0x0539c, 0x052f3},
        {0x0539a, 0x052f1}, {0x05396, 0x052ed}, {0x053fb, 0x05352}, {0x0539d, 0x052f4},
        {0x11e9c, 0x11993}, {0x04cdd, 0x04c3b}, {0x05148, 0x050a0}, {0x05145, 0x0509d},
        {0x05147, 0x0509f}, {0x0514f, 0x050a7}, {0x0535e, 0x052b5}, {0x04c5f, 0x04bbe},
        {0x04c50, 0x04baf}, {0x04c53, 0x04bb2}, {0x04c55, 0x04bb4}, {0x04c52, 0x04bb1},
        {0x04c4f, 0x04bae}, {0x05df0, 0x05d07}, {0x0696c, 0x06851}, {0x14b91, 0x14609},
    };
    static size_t next;
    if (next == std::size(types)) return;
    const auto table = read<addr_t>(field_metadata::registrationSlot);
    if (!table) return;
    if (next < std::size(methods)) threads->Run(GAME_PC(825c6f04), {methods[next].index()});
    field_metadata::prepareType(table, types[next++].index());
}

// The first timeline starts after the setup conductors. Prepare track
// metadata during the fade, then the first wave's snapshot collections.
static void prepareFirstWave() {
    static constexpr MetadataIndex tracks[] = {
        {0x15356, 0x14db8}, {0x1145f, 0x10f62}, {0x1533e, 0x14da0}, {0x1533b, 0x14d9d},
        {0x132a8, 0x12d40}, {0x114a5, 0x10fa8}, {0x114a6, 0x10fa9}, {0x132a9, 0x12d41},
        {0x11498, 0x10f9b}, {0x132a5, 0x12d3d}, {0x132a6, 0x12d3e}, {0x1533f, 0x14da1},
        {0x1149c, 0x10f9f}, {0x114a0, 0x10fa3}, {0x11487, 0x10f8a}, {0x1147c, 0x10f7f},
        {0x114a4, 0x10fa7}, {0x11489, 0x10f8c}, {0x15338, 0x14d9a}, {0x15337, 0x14d99},
        {0x15596, 0x14fef}, {0x155ae, 0x15007}, {0x155aa, 0x15003}, {0x155ab, 0x15004},
        {0x155b1, 0x1500a}, {0x1533a, 0x14d9c}, {0x15588, 0x14fe1}, {0x155a0, 0x14ff9},
        {0x15578, 0x14fd1}, {0x15590, 0x14fe9}, {0x1558f, 0x14fe8}, {0x15594, 0x14fed},
        {0x15591, 0x14fea}, {0x15593, 0x14fec}, {0x114c4, 0x10fc7}, {0x114c5, 0x10fc8},
        {0x15579, 0x14fd2}, {0x1558d, 0x14fe6}, {0x132a7, 0x12d3f}, {0x114a7, 0x10faa},
        {0x15302, 0x14d64}, {0x155a9, 0x15002}, {0x15325, 0x14d87}, {0x15268, 0x14cca},
        {0x15270, 0x14cd2}, {0x11477, 0x10f7a}, {0x1149b, 0x10f9e}, {0x1147b, 0x10f7e},
        {0x114a2, 0x10fa5}, {0x1147a, 0x10f7d}, {0x1149f, 0x10fa2}, {0x15267, 0x14cc9},
        {0x11476, 0x10f79}, {0x1563b, 0x15094}, {0x11483, 0x10f86}, {0x1147e, 0x10f81},
        {0x1149d, 0x10fa0}, {0x11463, 0x10f66}, {0x132a0, 0x12d38}, {0x114b4, 0x10fb7},
        {0x114ba, 0x10fbd}, {0x114b3, 0x10fb6}, {0x114ad, 0x10fb0}, {0x114b6, 0x10fb9},
    };
    static constexpr MetadataIndex snapshot[] = {
        {97378, 97002}, {97318, 96942}, {45242, 44901}, {97407, 97031}, {97400, 97024},
        {97343, 96967}, {97344, 96968}, {97385, 97009}, {97379, 97003}, {97380, 97004},
        {97337, 96961}, {97338, 96962}, {97339, 96963}, {97399, 97023}, {69543, 69961},
        {97833, 97457}, {97824, 97448}, {97882, 97506}, {97873, 97497}, {97908, 97532},
        {97886, 97510}, {91441, 91065}, {100480, 100104}, {100443, 100067}, {105954, 105575},
        {17742, 17666}, {105955, 105576}, {105956, 105577}, {105957, 105578},
        {105953, 105574}, {105951, 105572}, {100474, 100098}, {100391, 100015}, {100386, 100010},
        {100383, 100007}, {100380, 100004}, {100381, 100005}, {100399, 100023},
        {100401, 100025}, {100441, 100065}, {100442, 100066}, {100434, 100058}, {100431, 100055},
        {100385, 100009}, {100417, 100041}, {100418, 100042}, {100416, 100040},
        {100405, 100029}, {100455, 100079}, {100411, 100035}, {100468, 100092}, {100379, 100003},
        {100375, 99999}, {100398, 100022}, {100392, 100016}, {100430, 100054},
        {100425, 100049}, {100415, 100039}, {100469, 100093}, {100407, 100031}, {100463, 100087},
        {100403, 100027}, {100448, 100072}, {100413, 100037}, {100464, 100088},
        {100409, 100033}, {100456, 100080}, {100421, 100045}, {100419, 100043}, {100479, 100103},
        {100438, 100062}, {100439, 100063}, {100478, 100102},
    };
    static size_t method, next;
    if (next == std::size(snapshot)) return;
    const auto table = read<addr_t>(field_metadata::registrationSlot);
    if (!table) return;
    if (method < std::size(tracks)) {
        for (unsigned i = 0; i < 3 && method < std::size(tracks); ++i)
            threads->Run(GAME_PC(825c6f04), {tracks[method++].index()});
    } else if (laterWave()) {
        field_metadata::prepareType(table, snapshot[next++].index());
    }
}

// Closed List<T> and Dictionary<TKey,TValue> specializations first inflated
// on the 3.7.1 battle route. Resolve up to four types per loading frame. The VM
// keeps the result, so a short or cancelled load can resume next time.
static void prepareNext() {
    if (GetCurrentThreadId() != owner) return;
    const bool reset = battle_cleanup::inBigHunt || battle_cleanup::phase == battle_cleanup::EntryPhase::Loading;
    if (movers.size && (reset || movers.loader != battle_cleanup::defaultLoader)) cancelMovers();
    if (reset || pending.loader != battle_cleanup::defaultLoader) pending = {};
    if (reset || soundLoader != battle_cleanup::defaultLoader) soundLoader = 0;
    if (reset || reservedLoader != battle_cleanup::defaultLoader || !enteringBattle()) reservations = 0;
    if (battle_cleanup::waveSaved && laterWave()) prepareResults();
    else if (enteringBattle() || laterWave()) prepareFirstWave();
    if (battle_cleanup::inBigHunt || battle_cleanup::phase != battle_cleanup::EntryPhase::Loading) return;
    static constexpr MetadataIndex types[] = {
        // components
        {102618, 102239}, {99121, 98745}, {99105, 98729}, {99425, 99049}, {99485, 99109},
        {99460, 99084},
        // actors
        {93589, 93213}, {101218, 100842}, {94829, 94453}, {103188, 102809}, {22972, 22896},
        {63260, 62919}, {88156, 87780}, {100861, 100485},
        // field
        {102602, 102223}, {97198, 96822}, {102677, 102298}, {99339, 98963}, {102693, 102314},
        {99518, 99142}, {99511, 99135}, {98955, 98579}, {93207, 92831},
        // first timeline
        {22672, 22596}, {22696, 22620}, {23028, 22952}, {22939, 22863}, {22736, 22660},
        {22596, 22520}, {98580, 98204},
        // SortClips
        {22642, 22566}, {22863, 22787}, {23104, 23028}, {22895, 22819}, {23047, 22971},
        {22733, 22657}, {88295, 87919},
        // first field
        {98488, 98112}, {98504, 98128}, {98479, 98103}, {98485, 98109}, {98474, 98098},
        {98495, 98119}, {98501, 98125}, {99541, 99165}, {45219, 44878},
        {91480, 91104}, {98942, 98566}, {98460, 98084}, {97813, 97437}, {97862, 97486},
        {99380, 99004}, {99382, 99006}, {99381, 99005}, {99379, 99003},
        {44950, 44609}, {44941, 44600}, {99704, 99328}, {32360, 32024}, {32362, 32026},
        {32364, 32028}, {101552, 101174}, {34882, 34545}, {66034, 65691}, {66030, 65687},
        {66111, 65768},
    };
    // initialize_method lists for the same route. Resolve the first
    // animation graph's metadata before its first camera submission. These
    // are VM lookups only, so the directors still start at their usual time.
    static constexpr MetadataIndex methods[] = {
        // Start with the resolver and the five snapshot formatters. Their
        // field lookups can run alongside the rest of the metadata work.
        {0x040c7, 0x04029}, {0x040c8, 0x0402a}, {0x15b84, 0x155da}, {0x15929, 0x15382},
        {0x15890, 0x152e9}, {0x15b7c, 0x155d2}, {0x15b61, 0x155b7}, {0x040c9, 0x0402b},
        // TimelineAsset and ScriptPlayable
        {0x15304, 0x14d66}, {0x1559b, 0x14ff4}, {0x15587, 0x14fe0}, {0x15339, 0x14d9b},
        {0x1557c, 0x14fd5},
        // track bindings
        {0x0873d, 0x0860a}, {0x08733, 0x08600}, {0x0050d, 0x00502}, {0x0050a, 0x004ff},
        {0x004dc, 0x004d1}, {0x004d9, 0x004ce},
        // animation tracks
        {0x06be9, 0x06ac6}, {0x06be6, 0x06ac3}, {0x06bef, 0x06acc}, {0x06bf8, 0x06ad5},
        {0x06bee, 0x06acb}, {0x06bf7, 0x06ad4}, {0x06bf6, 0x06ad3},
        {0x1526c, 0x14cce}, {0x07578, 0x07447}, {0x0ba4e, 0x0b808},
        // audio and actor setup
        {0x0b3aa, 0x0b164}, {0x0a280, 0x0a0eb}, {0x024e9, 0x0247a}, {0x0b99c, 0x0b756},
        {0x0b7c8, 0x0b582}, {0x0b737, 0x0b4f1},
        {0x0056d, 0x00562}, {0x00adf, 0x00a75}, {0x0f76f, 0x0f313}, {0x11f6a, 0x11a63},
        {0x0ba2c, 0x0b7e6}, {0x0b723, 0x0b4dd}, {0x15351, 0x14db3}, {0x1535c, 0x14dbe},
        {0x10dfc, 0x1091b}, {0x15aec, 0x15542}, {0x0a823, 0x0a68e}, {0x040fb, 0x0405d},
        {0x0f5f6, 0x0f199}, {0x0b65b, 0x0b415}, {0x03f9b, 0x03efd},
        {0x13c5f, 0x136dc}, {0x13c5e, 0x136db}, {0x04104, 0x04066}, {0x03e43, 0x03da7},
        {0x11f9c, 0x11a95}, {0x0b66a, 0x0b424},
        // StoreBattleProgress
        {0x147b6, 0x14230}, {0x040d4, 0x04036}, {0x15b86, 0x155dc},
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
        field_metadata::prepareType(table, types[next++].index());
    for (unsigned i = 0; i < 4 && method < std::size(methods); ++i)
        threads->Run(GAME_PC(825c6f04), {methods[method++].index()});
    if (method == 8) prepareFormatters();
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
        if (index == 1 && active.sequence->count == 3 && active.first == 2 && active.source)
            return startSound(s, memory);
        if (index == active.first && active.sequence->count == 7 && index == 1 && prepareActors()) {
            s.gpr.pc.qword = caller;
            return memory;
        }
        if (index == active.first && active.sequence->count == 10 && index == 4 && active.completed)
            return resumeRegistration(s, memory);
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
    if (movers.size && state && !s.gpr.x1.qword && itemAt(field(state, 0x48), 0) == movers.conductor)
        cancelMovers();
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
    if (s.gpr.x30.qword == GAME_PC(83a0f86c) && GetCurrentThreadId() == owner)
        memory = serveMover(s, memory);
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

static void install() {
    recomp::AddGuestDirectEntry(GAME_PC(83a05030), activate);
    recomp::AddGuestDirectEntry(GAME_PC(83a0523c), activateConductor);
    recomp::AddGuestDirectEntry(GAME_PC(83a04b64), update);
    recomp::AddGuestDirectEntry(GAME_PC(83a04d3c), lateUpdate);
    recomp::AddGuestDirectEntry(GAME_PC(830ccdc0), beginSound);
    recomp::AddGuestDirectEntry(GAME_PC(82c04ff8), setupTimelines);
    recomp::AddGuestDirectEntry(GAME_PC(82eeceec), registerOne);
    recomp::AddGuestDirectEntry(GAME_PC(83249080), registerComponents);
    recomp::AddGuestDirectEntry(GAME_PC(833cd744), requestMover);
}
} // namespace battle_entry
