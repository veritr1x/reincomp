#pragma once
#include "../../game/guest.h"

// Global 3.7.1 only. Keep all progress, date, unlock and save decisions
// in the original game.
namespace battle_results {
using field_metadata::read;
extern "C" Memory *GAME_SUB(83564ec8)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(8462deb0)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(8468a7ec)(State &, addr_t, Memory *);
extern "C" Memory *GAME_SUB(83106a78)(State &, addr_t, Memory *);

// CheckDataChange calls Activator.CreateInstance(Type, object[]) for
// each row. Remember only the default binder's first successful selection
// during this call. Type, constructor and binder must survive a collection.
struct Selection {
    uint32_t roots[3]{};
    addr_t pinned[3]{};
    addr_t argumentClass = 0, method = 0;
    addr_t type = 0, args = 0, argument = 0;
    bool binding = false, ready = false;
    ~Selection() {
        for (auto root : roots)
            if (root) threads->Run(modules->Symbol(handle, "il2cpp_gchandle_free"), {root});
    }
};
static thread_local Selection *selection;

static Memory *checkRows(State &s, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner || !battle_cleanup::waveSaved || battle_cleanup::inBigHunt)
        return GAME_SUB(83564ec8)(s, pc, memory);
    Selection local;
    struct Restore {
        Selection *previous;
        ~Restore() { selection = previous; }
    } restore{selection};
    selection = &local;
    return GAME_SUB(83564ec8)(s, pc, memory);
}

static Memory *invoke(State &s, addr_t pc, Memory *memory) {
    auto c = selection;
    // RuntimeType.CreateInstanceImpl -> MonoCMethod.Invoke. The binder
    // must have kept the original argument array and object unchanged.
    if (c && c->binding && !c->roots[0] && s.gpr.x30.qword == GAME_PC(8458b89c) &&
        s.gpr.x1.qword == 0x214 && s.gpr.x0.qword && s.gpr.x2.qword && !s.gpr.x4.qword &&
        s.gpr.x3.qword == c->args && read<addr_t>(c->args + 0x20) == c->argument) {
        const addr_t values[] = {c->type, s.gpr.x0.qword, s.gpr.x2.qword};
        c->method = s.gpr.x5.qword;
        for (unsigned i = 0; i < 3; ++i) {
            c->roots[i] = uint32_t(threads->Run(modules->Symbol(handle, "il2cpp_gchandle_new"), {values[i], 1}));
            if (!c->roots[i]) break;
            c->pinned[i] = values[i];
        }
    }
    return GAME_SUB(8468a7ec)(s, pc, memory);
}

static Memory *createRow(State &s, addr_t pc, Memory *memory) {
    auto c = selection;
    const auto type = s.gpr.x0.qword, args = s.gpr.x1.qword;
    auto original = [&] { return GAME_SUB(8462deb0)(s, pc, memory); };
    if (!c || c->binding || s.gpr.x30.qword != GAME_PC(835651a8) ||
        !type || !args || read<addr_t>(args + 0x18) != 1) return original();
    const auto arg = read<addr_t>(args + 0x20);
    if (!arg) return original();
    if (!c->roots[0]) {
        c->type = type;
        c->args = args;
        c->argument = arg;
        c->argumentClass = read<addr_t>(arg);
        c->binding = true;
        auto result = original();
        c->binding = false;
        c->ready = c->roots[2] && s.gpr.pc.qword == GAME_PC(835651a8) && s.gpr.x0.qword &&
                   read<addr_t>(args + 0x20) == arg;
        c->type = c->args = c->argument = 0;
        if (c->ready) battle_cleanup::trace("row-constructor");
        return result;
    }
    if (!c->ready || c->argumentClass != read<addr_t>(arg) || c->pinned[0] != type) return original();
    // Invoke through the same managed method, including its argument
    // validation, allocation, exception wrapping and constructor side effects.
    s.gpr.x0.qword = c->pinned[1];
    s.gpr.x1.qword = 0x214;
    s.gpr.x2.qword = c->pinned[2];
    s.gpr.x3.qword = args;
    s.gpr.x4.qword = 0;
    s.gpr.x5.qword = c->method;
    s.gpr.pc.qword = GAME_PC(8468a7ec);
    return GAME_SUB(8468a7ec)(s, GAME_PC(8468a7ec), memory);
}

// EventStoryHierarchy uses three equality predicates, 82c83364, 83078870
// and 830788a8, on the group and sequence lists. Give Where/ToList a
// smaller input. Never change the hierarchy's list or retain it across calls.
static Memory *chapterGroups(State &s, addr_t pc, Memory *memory) {
    auto original = [&] { return GAME_SUB(83106a78)(s, pc, memory); };
    const auto caller = s.gpr.x30.qword;
    if ((caller != GAME_PC(82c82954) && caller != GAME_PC(82c82e40) && caller != GAME_PC(82c82f10)) ||
        GetCurrentThreadId() != owner ||
        !s.gpr.x0.qword || !s.gpr.x19.qword || __bunker_guest_poll_requested()) return original();
    const auto list = s.gpr.x0.qword, hierarchy = s.gpr.x19.qword;
    const bool sequence = caller == GAME_PC(82c82f10);
    if (read<addr_t>(hierarchy + (sequence ? 0x30 : 0x20)) != list ||
        std::strcmp(read<const char *>(read<addr_t>(list) + 0x10), "List`1")) return original();
    int32_t id;
    if (sequence) {
        if (!s.gpr.x22.qword) return original();
        id = read<int32_t>(s.gpr.x22.qword + 0x10);
    } else {
        const auto closure = caller == GAME_PC(82c82e40) ? s.gpr.x20.qword : hierarchy;
        if (!closure) return original();
        const auto chapter = read<addr_t>(closure + (closure == hierarchy ? 0x18 : 0x10));
        if (!chapter) return original();
        id = read<int32_t>(chapter + 0x2c);
    }
    const auto count = read<int32_t>(list + 0x18);
    const auto items = read<addr_t>(list + 0x10);
    if (!items || count < 16 || count > 16384 || size_t(count) > read<size_t>(items + 0x18)) return original();
    const auto element = read<addr_t>(read<addr_t>(items) + 0x40);
    if (!element || (read<uint8_t>(element + 0x12e) & 2)) return original();
    unsigned indices[32], n = 0;
    for (int i = 0; i < count; ++i) {
        const auto row = read<addr_t>(items + 0x20 + i * 8);
        if (!row) return original();
        if (read<int32_t>(row + 0x10) != id) continue;
        if (n == std::size(indices)) return original();
        indices[n++] = i;
    }
    const auto subset = threads->Run(modules->Symbol(handle, "il2cpp_array_new"), {element, n});
    if (!subset) return original();
    static unsigned seen;
    const auto bit = sequence ? 1u : caller == GAME_PC(82c82e40) ? 2u : 4u;
    if (!(seen & bit)) {
        seen |= bit;
        battle_cleanup::trace(sequence ? "chapter-sequences" : "chapter-groups");
    }
    for (unsigned i = 0; i < n; ++i)
        __remill_write_memory_64(memory, subset + 0x20 + i * 8, read<addr_t>(items + 0x20 + indices[i] * 8));
    s.gpr.x0.qword = subset;
    return original();
}

static void install() {
    recomp::AddGuestDirectEntry(GAME_PC(83564ec8), checkRows);
    recomp::AddGuestDirectEntry(GAME_PC(8462deb0), createRow);
    recomp::AddGuestDirectEntry(GAME_PC(8468a7ec), invoke);
    recomp::AddGuestDirectEntry(GAME_PC(83106a78), chapterGroups);
}
}
