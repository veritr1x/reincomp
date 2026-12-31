#pragma once
#include "../../game/guest.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <xmmintrin.h>

// Unity's scan for unused assets walks the whole managed heap (IL2CPP's Liveness.cpp) while the game stands
// still. Translated, that took 380 to 600 ms on a Steam Deck, and it mostly waited for memory. This is the same
// walk with the same lists and mark bits, asking for each object some objects ahead of using it. It keeps the
// layout of each class it has seen. IL2CPP's own routines answer everything about a class the first time, grow
// the lists, and visit what does not fit in here.
//
// No code here may allocate: while the game is stopped, a stopped thread can hold the lock for it.
namespace live_objects {
typedef uint64_t u64;
typedef void (*Found)(void **objects, int count, void *user);

// IL2CPP's structures in the verified 2019.4 images of both editions.
struct List { u64 *items; u64 size, room; };  // the top bit of room says who owns the memory
struct Walk {
    int32_t first, unused;
    List *all;
    u64 filter;
    List *pending;
    u64 more;
    void *user;
    u64 callback, started, stopped;
    int32_t depth;
};
static_assert(offsetof(Walk, user) == 0x28 && offsetof(Walk, depth) == 0x48);
template<class T> inline T at(u64 address) { T out; std::memcpy(&out, reinterpret_cast<const void *>(address), sizeof out); return out; }
inline u64 room(const List *list) { return list->room & ~(u64(1) << 63); }
inline void ask(u64 address) { _mm_prefetch(reinterpret_cast<const char *>(address), _MM_HINT_T0); }

// How to call a routine of the game, and the routines, which the walk's own calls name.
typedef u64 (*Run)(u64 pc, u64 a, u64 b, u64 c, u64 d);
inline Run run;
constexpr u64 code = GAME_PC64(8257d5ac), codeEnd = GAME_PC64(8257dfa4);
struct Routines {
    u64 visit = code + 0x64, mark = code + 0x43c;  // one object of the pending list; one reference
    u64 nextField, elementSize, typeClass, holdsReferences, isStruct;
    u64 classes, coreImage;  // the list of classes with static fields, and the image the walk leaves out
} inline routines;
// Where the branch at this place in the walk goes, or 0.
inline u64 callee(u64 offset) {
    const uint32_t word = at<uint32_t>(code + offset);
    if (word >> 26 != 0x25) return 0;
    return code + offset + int64_t(int32_t(word << 6) >> 6) * 4;
}
// The address an ADRP at this place puts together with an offset.
inline u64 page(u64 offset) {
    const uint32_t word = at<uint32_t>(code + offset);
    if ((word & 0x9f000000) != 0x90000000) return 0;
    const int64_t pages = int64_t(int32_t(word << 8) >> 13) << 2 | (word >> 29 & 3);
    return ((code + offset) & ~u64(0xfff)) + (pages << 12);
}

// What an object of a class refers to: the offsets of its references, from its start.
struct Layout { u64 key; uint32_t first, count, stride, known; };
constexpr u64 layouts = 1u << 17, offsets = 1u << 20;
inline Layout *table;
inline uint32_t *offset;
inline u64 usedLayouts, usedOffsets;

// Parts of large arrays that are still to be visited, so that the pending list stays short.
struct Rest { u64 next, left, layout; };
constexpr unsigned rests = 1024, chunk = 256;
inline Rest rest[rests];

template<class Reserve> bool install(Run call, Reserve reserve) {
    Routines &r = routines;
    r.nextField = callee(0x354);
    r.elementSize = callee(0x294);
    r.typeClass = callee(0x3cc);
    r.holdsReferences = callee(0x3fc);
    r.isStruct = callee(0x368);
    const u64 classes = page(0x8a4), core = page(0x8cc);
    const uint32_t classesAt = at<uint32_t>(code + 0x8a8), coreAt = at<uint32_t>(code + 0x8e0);
    if (!r.nextField || !r.elementSize || !r.typeClass || r.holdsReferences != code + 0x51c ||
        r.isStruct != code + 0x578 || callee(0x1a8) != r.mark || !classes || !core ||
        (classesAt & 0xffc003ff) != 0x910002d6 || (coreAt & 0xffc003ff) != 0xf94002eb) return false;
    r.classes = classes + (classesAt >> 10 & 0xfff);
    r.coreImage = core + (coreAt >> 10 & 0xfff) * 8;
    table = static_cast<Layout *>(reserve(layouts * sizeof(Layout)));
    offset = static_cast<uint32_t *>(reserve(offsets * sizeof(uint32_t)));
    if (!table || !offset) return false;
    run = call;
    return true;
}

class Walker {
    Walk &walk;
    u64 *all, *pending;
    u64 found, allRoom, waiting, pendingRoom;
    const u64 filter;
    const unsigned filterDepth;
    u64 soon[16]{};
    unsigned turn = 0, parts = 0;
    bool whole = true;  // whether a layout being made can be kept

    void load() {
        all = walk.all->items; found = walk.all->size; allRoom = room(walk.all);
        pending = walk.pending->items; waiting = walk.pending->size; pendingRoom = room(walk.pending);
    }
    void store() { walk.all->size = found; walk.pending->size = waiting; }
    // Lets the game's own routine do something with the lists.
    void original(u64 pc, u64 object) {
        store();
        run(pc, object, u64(&walk), 0, 0);
        load();
    }
    bool wanted(u64 klass) const {
        return !filter || (at<uint8_t>(klass + 0x128) >= filterDepth && filterDepth &&
                           at<u64>(at<u64>(klass + 0xc8) + (filterDepth - 1) * 8) == filter);
    }
    void mark(u64 object) {
        const u64 klass = at<u64>(object);
        if (klass & 1) return;
        const bool refers = at<uint8_t>(klass + 0x12e) & 0x20;
        if (!refers && !wanted(klass)) return;
        if (found == allRoom || waiting == pendingRoom) return original(routines.mark, object);
        all[found++] = object;
        *reinterpret_cast<u64 *>(object) = klass | 1;
        if (refers) pending[waiting++] = object;
    }
    // A reference. Its object is asked for now and used some references later, when it has arrived.
    void reference(u64 object) {
        if (!object) return;
        ask(object);
        u64 &slot = soon[turn++ % 16];
        const u64 before = slot;
        slot = object;
        if (before) mark(before);
    }

    // The references of a value of this class at BASE, as TraverseObjectInternal finds them.
    void collect(u64 klass, int64_t base) {
        if (!(at<uint8_t>(klass + 0x12e) & 4)) { whole = false; return; }
        for (; klass; klass = at<u64>(klass + 0x58)) {
            u64 turnOfFields = 0;
            while (const u64 field = run(routines.nextField, klass, u64(&turnOfFields), 0, 0))
                if (!(at<uint32_t>(at<u64>(field + 8) + 8) & 0x10)) add(field, base);
        }
    }
    void add(u64 field, int64_t base) {
        if (!(run(routines.holdsReferences, field, 0, 0, 0) & 1)) return;
        const u64 type = at<u64>(field + 8);
        const int32_t place = at<int32_t>(field + 0x18);
        if (run(routines.isStruct, type, 0, 0, 0) & 1) {
            const bool generic = (at<uint32_t>(type + 8) & 0xff0000) == 0x150000;
            const u64 klass = generic ? at<u64>(at<u64>(type) + 0x18) : run(routines.typeClass, at<uint32_t>(type), 0, 0, 0);
            if (!klass) { whole = false; return; }
            collect(klass, base + place - 16);  // the offsets count an object's header, which a value has not
        } else if (place != -1) {
            if (base + place < 0 || usedOffsets == offsets) whole = false;
            else offset[usedOffsets++] = uint32_t(base + place);
        }
    }
    // The layout for this key, made by MAKE the first time. Null when it cannot be kept yet, or there is no place.
    template<class Make> const Layout *layout(u64 key, Make make) {
        u64 i = (key * 0x9e3779b97f4a7c15ull) >> 47;
        for (; table[i].key; i = (i + 1) % layouts) if (table[i].key == key) return &table[i];
        if (usedLayouts > layouts / 2) return nullptr;
        const u64 first = usedOffsets;
        whole = true;
        Layout made{key, uint32_t(first), 0, 0, 1};
        make(made);
        if (!whole) { usedOffsets = first; return nullptr; }
        made.count = uint32_t(usedOffsets - first);
        // making it does not visit objects, so no other layout can have taken this place
        ++usedLayouts;
        return &(table[i] = made);
    }
    const Layout *ofObject(u64 klass) { return layout(klass, [&](Layout &) { collect(klass, 0); }); }
    const Layout *ofElement(u64 klass) {
        return layout(klass | 2, [&](Layout &made) {
            made.stride = uint32_t(run(routines.elementSize, klass, 0, 0, 0));
            collect(klass, -16);
        });
    }

    void part(u64 &next, u64 &left, const Layout *of, u64 most) {
        for (; left && most; --left, --most) {
            if (of) {
                for (uint32_t i = 0; i < of->count; ++i) reference(at<u64>(next + offset[of->first + i]));
                next += of->stride;
            } else {
                reference(at<u64>(next));
                next += 8;
            }
        }
    }
    void visit(u64 object) {
        const u64 klass = at<u64>(object) & ~u64(1);
        u64 bits = at<u64>(klass + 8);
        if (bits & 1) {
            for (bits &= ~u64(3); bits;) {
                const int i = __builtin_clzll(bits);
                bits ^= u64(1) << 63 >> i;
                reference(at<u64>(object + i * 8));
            }
            return;
        }
        if (at<uint8_t>(klass + 0x12a)) {
            const u64 element = at<u64>(klass + 0x40);
            const Layout *of = nullptr;
            if (at<uint8_t>(element + 0x12e) & 2) {
                if (!(of = ofElement(element))) return original(routines.visit, object);
                if (!of->count) return;
            }
            u64 next = object + 0x20, left = at<uint32_t>(object + 0x18);
            part(next, left, of, parts < rests ? chunk : ~u64(0));
            if (left) rest[parts++] = {next, left, u64(of)};
            return;
        }
        const Layout *of = ofObject(klass);
        if (!of) return original(routines.visit, object);
        for (uint32_t i = 0; i < of->count; ++i) reference(at<u64>(object + offset[of->first + i]));
    }
    void follow() {
        for (;;) {
            if (waiting) {
                visit(pending[--waiting]);
                continue;
            }
            for (unsigned i = 0; i < 16; ++i) {  // the oldest first
                u64 &slot = soon[turn++ % 16];
                const u64 before = slot;
                slot = 0;
                if (before) mark(before);
            }
            if (waiting) continue;
            if (!parts) return;
            Rest &last = rest[parts - 1];
            Rest now = last;
            part(now.next, now.left, reinterpret_cast<const Layout *>(now.layout), chunk);
            if (now.left) last = now; else --parts;
        }
    }
    void report(Found callback) {
        void *batch[64];
        int count = 0;
        for (u64 i = u64(int64_t(walk.first)); i < found; ++i) {
            if (i + 12 < found) ask(all[i + 12]);
            if (!wanted(at<u64>(all[i]) & ~u64(1))) continue;
            batch[count++] = reinterpret_cast<void *>(all[i]);
            if (count == 64) { callback(batch, count, walk.user); count = 0; }
        }
        if (count) callback(batch, count, walk.user);
    }

public:
    explicit Walker(u64 state) : walk(*reinterpret_cast<Walk *>(state)), filter(walk.filter),
                                 filterDepth(filter ? at<uint8_t>(filter + 0x128) : 0) {
        load();
        walk.first = int32_t(found);
        waiting = 0;
    }
    void root(u64 object, Found callback) {
        visit(object);
        follow();
        store();
        report(callback);
    }
    void statics(Found callback) {
        const u64 classes = at<u64>(routines.classes), count = at<u64>(routines.classes + 8), core = at<u64>(routines.coreImage);
        for (u64 n = 0; n < count; ++n) {
            const u64 klass = at<u64>(classes + n * 8);
            if (!klass || at<u64>(klass) == core || !(at<uint8_t>(klass + 0x12e) & 0x80)) continue;
            const u64 fields = at<u64>(klass + 0xb8);
            const auto each = [&](auto use) {
                u64 turnOfFields = 0;
                while (const u64 field = run(routines.nextField, klass, u64(&turnOfFields), 0, 0)) {
                    const uint32_t flags = at<uint32_t>(at<u64>(field + 8) + 8);
                    // a constant has no storage, and one of a reference type is null
                    if ((flags & 0x50) == 0x10 && at<int32_t>(field + 0x18) != -1) use(field);
                }
            };
            const Layout *of = layout(klass | 4, [&](Layout &) { each([&](u64 field) { add(field, 0); }); });
            if (of) {
                if (fields) for (uint32_t i = 0; i < of->count; ++i) reference(at<u64>(fields + offset[of->first + i]));
                continue;
            }
            // A struct of a class that is not set up yet has no references the game knows of. Use the others.
            const u64 first = usedOffsets;
            each([&](u64 field) { add(field, 0); });
            if (fields) for (u64 i = first; i < usedOffsets; ++i) reference(at<u64>(fields + offset[i]));
            usedOffsets = first;
        }
        follow();
        store();
        report(callback);
    }
};

// Clears the mark bits, which the end of the walk would do object by object.
inline void unmark(u64 state) {
    List &all = *reinterpret_cast<Walk *>(state)->all;
    for (u64 i = 0; i < all.size; ++i) {
        if (i + 12 < all.size) ask(all.items[i + 12]);
        *reinterpret_cast<u64 *>(all.items[i]) &= ~u64(1);
    }
    all.size = 0;
}

// How much room the next walk should start with. The lists get four entries and one entry for each, and growing
// one in the middle of a walk starts the game's threads and stops them again.
inline int learned = 65536;
inline void learn(u64 state) {
    const Walk &walk = *reinterpret_cast<const Walk *>(state);
    u64 want = (walk.all->size + 3) / 4;
    if (room(walk.pending) > want) want = room(walk.pending);
    if (want > 262144) want = 262144;  // at most 10 MiB
    if (int(want) > learned) learned = int(want);
}
}  // namespace live_objects
