#include "../../../game/guest.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <vector>

using addr_t = uintptr_t;
struct Register { addr_t qword; };
struct State { struct { Register x0, x1, x2, x3, x19, x21, x23, x30, pc, sp; } gpr; };
struct Memory {};
static unsigned owner = 1, current = owner, activations, writes;
static unsigned GetCurrentThreadId() { return current; }
static bool failed;
static Memory *write(Memory *m, addr_t at, uint32_t value, size_t bytes) {
    std::memcpy(reinterpret_cast<void *>(at), &value, bytes);
    ++writes;
    return m;
}
static Memory *__remill_write_memory_32(Memory *m, addr_t at, uint32_t v) { return write(m, at, v, 4); }
static Memory *__remill_write_memory_8(Memory *m, addr_t at, uint8_t v) { return write(m, at, v, 1); }

namespace battle_cleanup {
enum class EntryPhase { Loading, Fading, ScanStarted, Playing };
static EntryPhase phase;
static bool inBigHunt;
static addr_t defaultLoader = 1;
static bool waveSaved;
static void savingWave() { waveSaved = true; }
static unsigned completedSnapshots;
static void trace(const char *event) {
    if (!std::strcmp(event, "snapshot-fields")) ++completedSnapshots;
}
}
namespace field_metadata {
static addr_t table, registrationSlot = reinterpret_cast<addr_t>(&table);
static std::map<addr_t, addr_t> slots;
static std::set<unsigned> prepared;
template<class T> T read(addr_t address) {
    T value;
    if (auto slot = slots.find(address); slot != slots.end())
        address = reinterpret_cast<addr_t>(&slot->second);
    else if (address >= 0x87100000 && address < 0x87500000)
        return {}; // optional VM slots not populated in this fixture
    std::memcpy(&value, reinterpret_cast<void *>(address), sizeof value);
    return value;
}
static void prepareType(addr_t registration, unsigned index) {
    assert(table && registration == table && prepared.insert(index).second);
}
}
static addr_t handle;
struct TestModules {
    addr_t Symbol(addr_t, const char *name) {
        if (!std::strcmp(name, "il2cpp_gchandle_new")) return 1;
        if (!std::strcmp(name, "il2cpp_gchandle_get_target")) return 2;
        if (!std::strcmp(name, "il2cpp_runtime_invoke")) return 4;
        assert(!std::strcmp(name, "il2cpp_gchandle_free"));
        return 3;
    }
};
static TestModules symbols, *modules = &symbols;
struct TestThreads {
    addr_t container = 0, actors = 0;
    std::vector<addr_t> preparedActors, requests, metadata;
    std::map<unsigned, addr_t> roots;
    unsigned nextRoot = 0;
    addr_t formatter = 0;
    addr_t resolved = 0, options[3] = {0, 0, 123};
    addr_t *list = nullptr;
    addr_t Run(addr_t pc, std::initializer_list<addr_t> args) {
        if (pc == 1) {
            roots[++nextRoot] = *args.begin();
            return nextRoot;
        }
        if (pc == 2) return roots.at(unsigned(*args.begin()));
        if (pc == GAME_PC(84180dbc)) return reinterpret_cast<addr_t>(options);
        if (pc == 4) {
            assert(!resolved && args.size() == 4 && !args.begin()[1]);
            assert(*reinterpret_cast<addr_t *>(args.begin()[2]) == options[2]);
            assert(!*reinterpret_cast<addr_t *>(args.begin()[3]));
            resolved = *args.begin();
            return 0;
        }
        if (pc == 3) {
            assert(roots.erase(unsigned(*args.begin())) == 1);
            return 0;
        }
        if (pc == GAME_PC(8327fd68)) return container;
        if (pc == GAME_PC(82c96f58)) return actors;
        if (pc == GAME_PC(825c6f04)) {
            assert(args.size() == 1);
            metadata.push_back(*args.begin());
            return 0;
        }
        if (pc == GAME_PC(825c6fb0)) {
            assert(args.size() == 1 && !formatter);
            formatter = *args.begin();
            return 0;
        }
        if (pc == GAME_PC(82eeceec)) {
            const auto method = args.begin()[1];
            reinterpret_cast<addr_t *>(list[2])[4 + list[3]++] = method + 100;
            return method + 100;
        }
        if (pc == GAME_PC(833cd744)) {
            ++reinterpret_cast<addr_t *>(args.begin()[0])[0x58 / 8];
            requests.push_back(args.begin()[1]);
            return 0;
        }
        assert(pc == GAME_PC(82c04ff8));
        preparedActors.push_back(args.begin()[1]);
        return 0;
    }
};
static TestThreads vm, *threads = &vm;
namespace recomp {
using Entry = Memory *(*)(State &, addr_t, Memory *);
static std::map<addr_t, Entry> entries;
static void AddGuestDirectEntry(addr_t pc, Entry entry) { assert(entries.emplace(pc, entry).second); }
}
#include "../battle-entry.h"

namespace battle_entry {
static unsigned starts, timelines;
extern "C" Memory *GAME_SUB(833cd744)(State &s, addr_t, Memory *m) {
    ++reinterpret_cast<addr_t *>(s.gpr.x0.qword)[0x58 / 8];
    vm.requests.push_back(s.gpr.x1.qword);
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(830ccdc0)(State &s, addr_t, Memory *m) {
    ++starts;
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(82c04ff8)(State &s, addr_t, Memory *m) {
    ++timelines;
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(83249080)(State &s, addr_t, Memory *m) { s.gpr.pc = s.gpr.x30; return m; }
extern "C" Memory *GAME_SUB(82eeceec)(State &s, addr_t, Memory *m) { s.gpr.pc = s.gpr.x30; return m; }
static unsigned count, updates, lateUpdates;
static addr_t successor;
static std::vector<unsigned> enabled;
extern "C" Memory *GAME_SUB(83a0523c)(State &s, addr_t, Memory *m) {
    enabled.push_back(unsigned(s.gpr.x23.qword));
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(83a04b64)(State &s, addr_t, Memory *m) {
    ++updates;
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(83a04d3c)(State &s, addr_t, Memory *m) {
    ++lateUpdates;
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(83a05030)(State &s, addr_t, Memory *m) {
    ++activations;
    for (unsigned i = 0; i < count && s.gpr.x1.qword; ++i) {
        State call{};
        call.gpr.x19 = s.gpr.x0;
        call.gpr.x1.qword = 1;
        call.gpr.x23.qword = i;
        call.gpr.x30.qword = GAME_PC(83a05140);
        assert(activateConductor(call, GAME_PC(83a0523c), m) == m && call.gpr.pc.qword == call.gpr.x30.qword);
    }
    if (successor && !enabled.empty() && enabled.back() + 1 == count) {
        auto machine = reinterpret_cast<addr_t *>(s.gpr.x19.qword);
        machine[0xc0 / 8] = successor;
        machine[0xd0 / 8] = 1;
    }
    s.gpr.pc.qword = failed ? 0 : s.gpr.x30.qword;
    s.gpr.x0.qword = 0;
    return m;
}
}

// Managed state -> List<StateConductor> -> backing array -> component -> class.
struct Node {
    addr_t state[10]{}, list[4]{}, items[14]{}, component[10]{}, klass[10][3]{};
    addr_t address() const { return reinterpret_cast<addr_t>(state); }
    void name(const char *value, unsigned i = 0) {
        state[9] = reinterpret_cast<addr_t>(list);
        list[2] = reinterpret_cast<addr_t>(items);
        list[3] = items[3] = i + 1;
        items[4 + i] = reinterpret_cast<addr_t>(&component[i]);
        component[i] = reinterpret_cast<addr_t>(klass[i]);
        klass[i][2] = reinterpret_cast<addr_t>(value);
    }
};

int main() {
    using namespace battle_cleanup;
    using namespace battle_entry;
    using field_metadata::prepared;
    // Both desktop players take these from here.
    battle_entry::install();
    assert(recomp::entries.size() == 9 && recomp::entries.at(GAME_PC(83a05030)) == activate &&
           recomp::entries.at(GAME_PC(83a04d3c)) == lateUpdate);
    // Values from each 3.7.1 player. Keep the expectations independent of
    // MetadataIndex::index so selecting the wrong column fails the test.
#ifdef REINCOMP_JP
    constexpr unsigned component = 102239, snapshotFirst = 97002, snapshotLast = 100102;
    constexpr unsigned resultFirst = 91973, resultLast = 74025;
    constexpr unsigned resolver = 0x04029, finishQuest = 0x119a4, registration = 0x04a8c;
#else
    constexpr unsigned component = 102618, snapshotFirst = 97378, snapshotLast = 100478;
    constexpr unsigned resultFirst = 92349, resultLast = 74387;
    constexpr unsigned resolver = 0x040c7, finishQuest = 0x11ead, registration = 0x04b2d;
#endif
    phase = EntryPhase::Loading;
    prepareNext(); // VM registration unavailable
    field_metadata::table = 1;
    current = 2;
    prepareNext();
    current = owner;
    inBigHunt = true;
    prepareNext();
    inBigHunt = false;
    assert(prepared.empty());
    prepareNext();
    phase = EntryPhase::Playing;
    prepareNext();
    assert(prepared.size() == 4 && prepared.count(component));
    assert(std::count(vm.metadata.begin(), vm.metadata.end(), resolver) == 1);
    phase = EntryPhase::Loading;
    field_metadata::slots[GAME_PC(873d94c8)] = 0;
    prepareFormatters();
    addr_t formatterClass[3] = {0, 0, reinterpret_cast<addr_t>("Unrelated")};
    auto ref = reinterpret_cast<addr_t>(formatterClass);
    field_metadata::slots[GAME_PC(873d94c8)] = reinterpret_cast<addr_t>(&ref);
    field_metadata::slots[GAME_PC(8729a240)] = reinterpret_cast<addr_t>(&ref);
    prepareFormatters();
    prepareSnapshotField(GAME_PC(8729a240));
    assert(!threads->formatter && !threads->resolved);
    addr_t method[3] = {0, 0, reinterpret_cast<addr_t>("GetFormatterWithVerify")};
    auto methodRef = reinterpret_cast<addr_t>(method);
    field_metadata::slots[GAME_PC(8729a240)] = reinterpret_cast<addr_t>(&methodRef);
    formatterClass[2] = reinterpret_cast<addr_t>("BattleProgressBinaryResolverGetFormatterHelper");
    // A short load gave us only 16 updates in total. One has already run.
    for (int i = 1; i < 16; ++i) prepareNext();
    assert(prepared.size() == 64);
    assert(threads->formatter == ref);
    assert(threads->resolved == methodRef);
    assert(completedSnapshots == 1);
    for (int i = 0; i < 100; ++i) prepareNext();
    assert(completedSnapshots == 1);
    phase = EntryPhase::Playing;
    for (int i = 0; i < 120; ++i) prepareNext();
    assert(prepared.count(snapshotFirst) && prepared.count(snapshotLast) && !prepared.count(resultFirst));
    savingWave();
    current = 2;
    prepareNext();
    current = owner;
    const auto before = prepared.size();
    prepareNext();
    assert(prepared.count(resultFirst) && prepared.size() == before + 1);
    assert(vm.metadata.back() == finishQuest);
    for (int i = 0; i < 100; ++i) prepareNext();
    assert(prepared.count(resultLast));
    waveSaved = false;

    Node from, to;
    State s{};
    Memory memory;
    auto run = [&](uint32_t mode, unsigned expected, bool hold = false, addr_t lr = GAME_PC(83a0f100)) {
        std::array<addr_t, 32> machine{};
        machine[0xb8 / 8] = from.address();
        machine[0xc0 / 8] = to.address();
        machine[0xd0 / 8] = mode;
        auto expectedMachine = machine;
        expectedMachine[0xd0 / 8] = expected;
        if (hold) reinterpret_cast<uint8_t *>(expectedMachine.data())[0xea] = 1;
        s.gpr.x19.qword = reinterpret_cast<addr_t>(machine.data());
        s.gpr.x0.qword = from.address();
        s.gpr.x1.qword = 1;
        s.gpr.x30.qword = lr;
        const auto before = activations;
        writes = 0;
        assert(activate(s, GAME_PC(83a05030), &memory) == &memory);
        assert(before + 1 == activations && s.gpr.pc.qword == (failed ? 0 : lr));
        assert(machine == expectedMachine && writes == unsigned(mode != expected) + hold);
    };
    phase = EntryPhase::Fading;
    run(1, 1); // no conductors
    from.name("QuestSetupBattleGame");
    to.name("FactoryBattleField");
    run(2, 2, true);
    run(1, 2, true);
    run(0, 0);
    from.name("QuestSetupBattleActor");
    run(1, 1); // different successor
    to.name("QuestSetupBattleSkill");
    run(1, 2);
    run(2, 2);
    phase = EntryPhase::ScanStarted;
    from.name("QuestSetupBattleManagerSkill");
    to.name("QuestSetupBattleActorReferenceActor");
    run(1, 2);
    run(1, 1, false, 0x1234);
    failed = true;
    run(1, 1);
    failed = false;
    current = 2;
    run(1, 1);
    current = owner;
    inBigHunt = true;
    run(1, 1);
    inBigHunt = false;
    defaultLoader = 0;
    run(1, 1);
    defaultLoader = 1;
    phase = EntryPhase::Playing;
    run(1, 1);
    phase = EntryPhase::Fading;
    from.name("ResetBattle");
    to.name("QuestSetupBattleGame");
    run(1, 2, true);
    from.name("QuestSetupBattleParty");
    to.name("QuestSetupBattleActor");
    run(1, 2);
    assert(postponeAsset() && !postponeAsset());
    from.name("QuestSetupBattlePlayerBehaviourObserver");
    to.name("QuestSetupBattleHeadUpDisplayCanvas");
    run(1, 2);
    for (int i = 0; i < 4; ++i) assert(postponeAsset());
    assert(!postponeAsset());
    run(1, 2);
    phase = EntryPhase::Playing;
    assert(!postponeAsset());
    phase = EntryPhase::Fading;

    std::array<addr_t, 32> machine{};
    auto call = [&](auto fn, addr_t lr, bool enable = true) {
        State arg{};
        arg.gpr.x19.qword = reinterpret_cast<addr_t>(machine.data());
        arg.gpr.x0.qword = from.address();
        arg.gpr.x1.qword = enable;
        arg.gpr.x30.qword = lr;
        assert(fn(arg, 0, &memory) == &memory && arg.gpr.pc.qword == lr);
    };
    auto setup = [&](const Sequence &sequence) {
        machine = {};
        machine[0xb8 / 8] = from.address();
        enabled.clear();
        updates = lateUpdates = 0;
        count = sequence.count;
        for (unsigned i = 0; i < count; ++i) from.name(sequence.names[i].data(), i);
        to.name("QuestSetupBattleActorReferenceActor");
        successor = count == 10 ? to.address() : 0;
    };
    for (const auto &sequence : sequences) {
        setup(sequence);
        call(activate, GAME_PC(83a0f100));
        assert(enabled.size() == (count == 10 ? 4 : 1));
        assert(postponeAsset() && !postponeAsset());
        current = 2;
        call(lateUpdate, GAME_PC(83a0f86c));
        current = owner;
        call(lateUpdate, 0x1234);
        assert(lateUpdates == 2 && pending.state);
        call(update, GAME_PC(83a0f750));
        assert(!updates);
        call(lateUpdate, GAME_PC(83a0f86c));
        if (sequence.secondEnd != count) {
            assert(enabled.size() == sequence.secondEnd);
            call(lateUpdate, GAME_PC(83a0f86c));
        }
        assert(!pending.state && enabled.size() == count && lateUpdates == 2);
        for (unsigned i = 0; i < count; ++i) assert(enabled[i] == i);
        if (successor) assert(machine[0xd0 / 8] == 2 && reinterpret_cast<uint8_t *>(machine.data())[0xea] == 1);
        call(update, GAME_PC(83a0f750));
        call(lateUpdate, GAME_PC(83a0f86c));
        assert(updates == 1 && lateUpdates == 3);
    }
    phase = EntryPhase::Playing;
    setup(sequences[2]);
    call(activate, GAME_PC(83a0f100));
    assert(pending.state && enabled.size() == 4);
    call(lateUpdate, GAME_PC(83a0f86c));
    call(lateUpdate, GAME_PC(83a0f86c));
    assert(!pending.state && enabled.size() == count);
    for (unsigned i = 0; i < count; ++i) assert(enabled[i] == i);
    assert(machine[0xd0 / 8] == 2);
    setup(sequences[2]);
    from.name("OtherBattleState", 4);
    call(activate, GAME_PC(83a0f100));
    assert(!pending.state && enabled.size() == count);
    phase = EntryPhase::Fading;
    setup(sequences[1]);
    from.name("DifferentConductor", count - 1);
    call(activate, GAME_PC(83a0f100));
    assert(!pending.state && enabled.size() == count);
    setup(sequences[1]);
    call(activate, GAME_PC(83a0f100));
    from.list[3] += addr_t(1) << 32; // Same class names, new list version.
    enabled.clear();
    call(lateUpdate, GAME_PC(83a0f86c));
    assert(!pending.state && enabled.size() == count); // Entire list returned to the game's enabled checks.
    assert(postponeAsset());
    setup(sequences[0]);
    call(activate, GAME_PC(83a0f100));
    machine[0xb8 / 8] = to.address(); // A different state became current before LateUpdate.
    call(update, GAME_PC(83a0f750));
    call(lateUpdate, GAME_PC(83a0f86c));
    assert(updates == 1 && lateUpdates == 1 && enabled.size() == 1);
    call(activate, 0x1234, false);
    assert(!pending.state);
    setup(sequences[1]);
    call(activate, GAME_PC(83a0f100));
    call(activate, 0x1234, false); // Deactivation cancels any remaining work.
    call(lateUpdate, GAME_PC(83a0f86c));
    assert(lateUpdates == 1 && enabled.size() == 1 && !pending.state && !postponeAsset());
    setup(sequences[1]);
    call(activate, GAME_PC(83a0f100));
    defaultLoader = 2;
    prepareNext();
    call(lateUpdate, GAME_PC(83a0f86c));
    assert(lateUpdates == 1 && enabled.size() == 1 && !pending.state && !postponeAsset());

    auto address = [](auto *p) { return reinterpret_cast<addr_t>(p); };
    addr_t conductor[12]{}, container[64]{}, initializer[1]{}, klass[3]{};
    addr_t list[4]{}, items[64]{};
    list[2] = address(items);
    items[3] = 60;
    list[3] = 5;
    vm.container = address(container);
    vm.actors = address(list);
    State arg{};
    active = {};
    active.sequence = &sequences[0];
    active.first = 1;
    active.list = address(list);
    arg.gpr.x0.qword = conductor[10] = 35;
    arg.gpr.x19.qword = items[5] = address(conductor);
    arg.gpr.x30.qword = GAME_PC(82de985c);
    beginSound(arg, 0, &memory);
    assert(!starts && active.source == 35);
    arg.gpr.x0.qword = address(conductor);
    startSound(arg, &memory);
    assert(starts == 1 && arg.gpr.x0.qword == 35);

    active = {};
    active.sequence = &sequences[1];
    active.first = 1;
    container[0x1c0 / 8] = address(initializer);
    initializer[0] = address(klass);
    klass[2] = address("TurnBattleParameterActorInitializerDefault");
    for (int i = 0; i < 5; ++i) items[4+i] = i+1;
    assert(prepareActors() && active.completed == 1);
    assert(prepareActors() && active.completed == 3);
    assert(!prepareActors() && vm.preparedActors == std::vector<addr_t>({1, 2, 3}));
    arg.gpr.x0.qword = address(initializer);
    arg.gpr.x21.qword = address(list);
    arg.gpr.x30.qword = GAME_PC(833c5fac);
    for (unsigned i = 0; i < 5; ++i) {
        arg.gpr.x23.qword = i;
        arg.gpr.x1.qword = items[4+i];
        setupTimelines(arg, 0, &memory);
    }
    assert(timelines == 2);

    active = {};
    active.sequence = &sequences[2];
    active.first = 4;
    addr_t calculator[4]{}, kernel[8]{}, components[3]{}, methods[39]{};
    container[0x1b0 / 8] = address(calculator);
    calculator[3] = address(kernel);
    kernel[7] = address(components);
    components[2] = address(list);
    list[3] = 1;
    vm.list = list;
    for (unsigned i = 0; i < std::size(registrationSlots); ++i) {
        methods[i] = i+1;
        field_metadata::slots[registrationSlots[i]] = address(&methods[i]);
    }
    arg.gpr.x0.qword = address(calculator);
    arg.gpr.x30.qword = GAME_PC(83a0643c);
    registerComponents(arg, 0, &memory);
    assert(vm.metadata.back() == registration);
    assert(active.completed == 16 && active.repeat);
    for (unsigned end : {30, 38, 39}) {
        active.repeat = false;
        resumeRegistration(arg, &memory);
        assert(active.completed == end && active.repeat && list[3] == end+1);
    }
    for (unsigned i = 0; i < 39; ++i) {
        arg.gpr.x30.qword = GAME_PC(832490e0);
        arg.gpr.x0.qword = address(calculator);
        arg.gpr.x1.qword = methods[i];
        registerOne(arg, 0, &memory);
        assert(arg.gpr.x0.qword == methods[i]+100);
    }

    active = {};
    list[3] = 5;
    from.name("QuestSetupRegisterActorMover");
    from.items[4] = address(conductor);
    auto request = [&](unsigned i) {
        arg.gpr.x0.qword = address(conductor);
        arg.gpr.x1.qword = i;
        arg.gpr.x2.qword = 100;
        arg.gpr.x3.qword = 200;
        arg.gpr.x30.qword = GAME_PC(833cd650);
        requestMover(arg, 0, &memory);
    };
    for (unsigned i = 1; i <= 5; ++i) request(i);
    assert(vm.roots.size() == 16 && vm.requests.size() == 1 && conductor[11] == 5);
    arg.gpr.x0.qword = from.address();
    serveMover(arg, &memory);
    assert(vm.requests.size() == 1);
    conductor[11] |= addr_t(1) << 32; // first prefab completed
    for (unsigned i = 2; i <= 5; ++i) {
        serveMover(arg, &memory);
        assert(vm.requests.size() == i && vm.requests.back() == i && uint32_t(conductor[11]) == 5);
    }
    assert(vm.roots.empty() && !movers.size);
    conductor[11] = 0;
    request(1);
    request(2);
    assert(vm.roots.size() == 4);
    defaultLoader = 0;
    prepareNext();
    assert(vm.roots.empty() && !movers.size && vm.requests.size() == 6);
}
