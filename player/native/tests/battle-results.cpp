#include <cassert>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <set>

using addr_t = uintptr_t;
struct Memory {};
struct Reg { addr_t qword; };
struct State { struct { Reg x0, x1, x2, x3, x4, x5, x19, x20, x22, x30, pc; } gpr; };
static unsigned owner = 1, current = 1;
static unsigned GetCurrentThreadId() { return current; }
static bool poll;
static bool __bunker_guest_poll_requested() { return poll; }
static void __remill_write_memory_64(Memory *, addr_t dest, addr_t value) {
    std::memcpy(reinterpret_cast<void *>(dest), &value, 8);
}
namespace field_metadata {
template<class T> T read(addr_t at) {
    T result;
    std::memcpy(&result, reinterpret_cast<void *>(at), sizeof result);
    return result;
}
}
namespace recomp {
static void AddGuestDirectEntry(addr_t, Memory *(*)(State &, addr_t, Memory *)) {}
}
namespace battle_cleanup {
static bool waveSaved, inBigHunt;
static void trace(const char *) {}
}
template<class T> static addr_t address(T *p) { return reinterpret_cast<addr_t>(p); }
static int handle;
static addr_t subset[36];
static struct VM {
    std::set<unsigned> roots;
    unsigned next = 0, fail = 0;
    const char *Symbol(int, const char *name) { return name; }
    addr_t Run(const char *name, std::initializer_list<addr_t> args) {
        if (!std::strcmp(name, "il2cpp_array_new")) {
            subset[3] = args.begin()[1];
            return address(subset);
        }
        if (!std::strcmp(name, "il2cpp_gchandle_new")) {
            assert(args.begin()[1] == 1);
            if (++next == fail) return 0;
            roots.insert(next);
            return next;
        }
        assert(!std::strcmp(name, "il2cpp_gchandle_free"));
        assert(roots.erase(unsigned(*args.begin())) == 1);
        return 0;
    }
} vm, *threads = &vm, *modules = &vm;
#include "../battle-results.h"
using namespace battle_results;

static unsigned lookups, calls;
static addr_t received;
extern "C" Memory *GAME_SUB(83106a78)(State &s, addr_t, Memory *m) {
    received = s.gpr.x0.qword;
    return m;
}
extern "C" Memory *GAME_SUB(8468a7ec)(State &s, addr_t pc, Memory *m) {
    assert(pc == GAME_PC(8468a7ec) && s.gpr.x0.qword == 12 && s.gpr.x1.qword == 0x214);
    assert(s.gpr.x2.qword == 13 && !s.gpr.x4.qword && s.gpr.x5.qword == 14);
    ++calls;
    s.gpr.x0.qword = read<addr_t>(s.gpr.x3.qword + 0x20);
    s.gpr.pc = s.gpr.x30;
    return m;
}
extern "C" Memory *GAME_SUB(8462deb0)(State &s, addr_t, Memory *m) {
    ++lookups;
    const auto caller = s.gpr.x30;
    s.gpr.x3 = s.gpr.x1;
    s.gpr.x0 = {12}; s.gpr.x1 = {0x214}; s.gpr.x2 = {13}; s.gpr.x5 = {14};
    s.gpr.x30 = {GAME_PC(8458b89c)};
    auto result = battle_results::invoke(s, GAME_PC(8468a7ec), m);
    s.gpr.pc = caller;
    return result;
}
extern "C" Memory *GAME_SUB(83564ec8)(State &, addr_t, Memory *m) {
    addr_t rows[] = {70, 70, 71, 70};
    for (int i = 0; i < 4; ++i) {
        State s{};
        addr_t args[] = {0, 0, 0, 1, address(&rows[i])};
        s.gpr.x0 = {i == 3 ? 10u : 11u};
        s.gpr.x1 = {address(args)};
        s.gpr.x30 = {GAME_PC(835651a8)};
        createRow(s, GAME_PC(8462deb0), m);
        assert(s.gpr.pc.qword == GAME_PC(835651a8) && s.gpr.x0.qword == address(&rows[i]));
    }
    return m;
}

int main() {
    State s{};
    install();
    for (int mode = 0; mode < 4; ++mode) {
        current = mode == 1 ? 2 : 1;
        battle_cleanup::waveSaved = mode != 0;
        vm.fail = mode == 2 ? vm.next + 2 : 0;
        calls = lookups = 0;
        checkRows(s, GAME_PC(83564ec8), nullptr);
        assert(calls == 4 && lookups == (mode == 3 ? 3u : 4u));
        assert(!selection && vm.roots.empty());
    }
    addr_t rows[24][3]{}, element[40]{}, arrayClass[9]{}, listClass[3]{}, items[28]{};
    addr_t list[] = {address(listClass), 0, address(items), 24};
    listClass[2] = address("List`1");
    arrayClass[8] = address(element);
    items[0] = address(arrayClass);
    items[3] = 24;
    for (unsigned i = 0; i < 24; ++i) {
        rows[i][2] = i % 12;
        items[4+i] = address(rows[i]);
    }
    int32_t chapter[12]{};
    chapter[11] = 5;
    addr_t hierarchy[] = {0, 0, 0, address(chapter), address(list), 0, address(list)};
    addr_t group[] = {0, 0, address(chapter)}, sequence[] = {0, 0, 5};
    s.gpr.x19 = {address(hierarchy)};
    s.gpr.x20 = {address(group)};
    s.gpr.x22 = {address(sequence)};
    auto run = [&](addr_t caller) {
        s.gpr.x30 = {caller};
        s.gpr.x0 = {address(list)};
        chapterGroups(s, GAME_PC(83106a78), nullptr);
        return received;
    };
    for (addr_t pc : {GAME_PC(82c82954), GAME_PC(82c82e40), GAME_PC(82c82f10)}) {
        assert(run(pc) == address(subset));
        assert(subset[3] == 2 && subset[4] == address(rows[5]) && subset[5] == address(rows[17]));
        assert(list[2] == address(items) && list[3] == 24);
    }
    assert(run(1) == address(list));
    poll = true;
    assert(run(GAME_PC(82c82954)) == address(list));
    poll = false;
    items[7] = 0;
    assert(run(GAME_PC(82c82954)) == address(list));
}
