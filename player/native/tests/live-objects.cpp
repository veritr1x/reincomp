// The native walk of the managed heap (live-objects.h) against a graph whose reachable objects are known:
// classes with a descriptor, with fields, structs and a parent, arrays of both kinds, and static fields.
#include "../live-objects.h"
#include <algorithm>
#include <cassert>
#include <deque>
#include <random>
#include <vector>
using namespace live_objects;

namespace {
enum : u64 { NextField = 1, ElementSize, TypeClass, HoldsReferences, IsStruct };
struct Type { u64 data; uint32_t flags; uint32_t kind; };  // kind is the test's own: 0 plain, 1 reference, 2 struct
struct Field { u64 name; u64 type; u64 parent; int32_t place, unused; };
struct Class {
    alignas(8) uint8_t bytes[0x130]{};
    std::vector<Field *> fields;
    uint32_t size = 0;
    template<class T> void set(size_t at, T value) { std::memcpy(bytes + at, &value, sizeof value); }
    u64 address() const { return u64(bytes); }
};
std::deque<Class> classes;
std::deque<Type> types;
std::deque<Field> fields;
Class &of(u64 klass) { return *std::find_if(classes.begin(), classes.end(), [&](Class &c) { return c.address() == klass; }); }
Class &make(uint8_t flags) {
    auto &c = classes.emplace_back();
    c.set(0x12e, uint8_t(flags | 4));  // its size is known
    return c;
}
void field(Class &c, int32_t place, uint32_t kind, uint32_t flags = 0, Class *value = nullptr) {
    // a struct's type names its class by its place in a table
    u64 data = 0;
    for (size_t i = 0; value && i < classes.size(); ++i) if (&classes[i] == value) data = i;
    types.push_back({data, flags, kind});
    fields.push_back({0, u64(&types.back()), c.address(), place, 0});
    c.fields.push_back(&fields.back());
}

unsigned grown;
void grow(List *list) {
    auto *items = static_cast<u64 *>(std::malloc((room(list) * 2) * 8));
    std::memcpy(items, list->items, list->size * 8);
    std::free(list->items);
    list->items = items; list->room = room(list) * 2;
    ++grown;
}
// The game's routines, as far as the walk asks for them.
u64 game(u64 pc, u64 a, u64 b, u64, u64) {
    if (pc == NextField) {
        auto &c = of(a);
        u64 &turn = *reinterpret_cast<u64 *>(b);
        return turn < c.fields.size() ? u64(c.fields[turn++]) : 0;
    }
    if (pc == ElementSize) return of(a).size;
    if (pc == TypeClass) return classes[a].address();
    if (pc == HoldsReferences) return reinterpret_cast<Type *>(reinterpret_cast<Field *>(a)->type)->kind != 0;
    if (pc == IsStruct) return reinterpret_cast<Type *>(a)->kind == 2;
    assert(pc == routines.mark);  // it comes here only for a full list
    auto &walk = *reinterpret_cast<Walk *>(b);
    const u64 klass = at<u64>(a);
    if (walk.all->size == room(walk.all)) grow(walk.all);
    if (walk.pending->size == room(walk.pending)) grow(walk.pending);
    walk.all->items[walk.all->size++] = a;
    *reinterpret_cast<u64 *>(a) = klass | 1;
    if (at<uint8_t>(klass + 0x12e) & 0x20) walk.pending->items[walk.pending->size++] = a;
    return 0;
}

struct Object { std::vector<u64> words; std::vector<size_t> refers; u64 klass; };
std::vector<Object> heap;
std::vector<u64> reported;
void report(void **objects, int count, void *user) {
    assert(user == &heap);
    for (int i = 0; i < count; ++i) reported.push_back(u64(objects[i]));
}
}

int main() {
    routines.nextField = NextField; routines.elementSize = ElementSize; routines.typeClass = TypeClass;
    routines.holdsReferences = HoldsReferences; routines.isStruct = IsStruct;
    run = game;
    table = static_cast<Layout *>(std::calloc(layouts, sizeof(Layout)));
    offset = static_cast<uint32_t *>(std::calloc(offsets, sizeof(uint32_t)));

    auto &plain = make(0);                      // no references, like a string
    auto &bits = make(0x20);                    // references in its words 2 and 5
    bits.set(8, u64(1) << 61 | u64(1) << 58 | 1);
    auto &value = make(2 | 0x20);               // a struct of 24 bytes with a reference in its second word
    value.size = 24;
    field(value, 0x10, 0); field(value, 0x18, 1);
    auto &base = make(0x20);
    field(base, 0x10, 1);
    auto &derived = make(0x20);                 // the parent's reference, its own, and the struct's
    derived.set(0x58, base.address());
    field(derived, 0x18, 0); field(derived, 0x20, 1); field(derived, 0x28, 2, 0, &value);
    field(derived, 0x08, 1, 0x10);              // a static field is not in the object
    auto &references = make(0x20), &structs = make(0x20);
    references.set(0x12a, uint8_t(1)); references.set(0x40, bits.address());
    structs.set(0x12a, uint8_t(1)); structs.set(0x40, value.address());

    std::mt19937_64 random(1);
    const auto pick = [&](u64 n) { return random() % n; };
    constexpr size_t count = 60000;
    heap.resize(count);
    struct Slot { size_t object, word; };
    std::vector<Slot> slots;
    for (size_t i = 0; i < count; ++i) {
        auto &o = heap[i];
        const auto shape = [&](Class &c, size_t words, std::vector<size_t> places) {
            o.klass = c.address(); o.words.assign(words, 0); o.words[0] = o.klass;
            for (auto place : places) slots.push_back({i, place});
        };
        const size_t length = i % 5000 == 7 ? 3000 : pick(9);
        std::vector<size_t> places;
        switch (pick(5)) {
            case 0: shape(plain, 4, {}); break;
            case 1: shape(bits, 6, {2, 5}); break;
            case 2: shape(derived, 8, {2, 4, 6}); break;
            case 3:
                for (size_t n = 0; n < length; ++n) places.push_back(4 + n);
                shape(references, 4 + length, places); o.words[3] = length; break;
            case 4:
                for (size_t n = 0; n < length; ++n) places.push_back(4 + n * 3 + 1);
                shape(structs, 4 + length * 3, places); o.words[3] = length; break;
        }
    }
    for (auto [object, word] : slots) {
        if (!pick(3)) continue;
        const size_t target = pick(count);
        heap[object].words[word] = u64(heap[target].words.data());
        heap[object].refers.push_back(target);
    }
    // Two classes with static fields: the core library's is left out.
    u64 image = 0, core = 0, coreImage = u64(&core);
    auto &holder = make(0x80), &hidden = make(0x80);
    holder.set(0, u64(&image)); hidden.set(0, coreImage);
    u64 kept[3] = {0, u64(heap[11].words.data()), 7}, skipped[1] = {u64(heap[12].words.data())};
    holder.set(0xb8, u64(kept)); hidden.set(0xb8, u64(skipped));
    field(holder, 0, 1, 0x10); field(holder, 8, 1, 0x10); field(holder, 16, 0, 0x10);
    field(holder, 16, 1, 0x50); field(holder, -1, 1, 0x10); field(holder, 16, 1);  // a constant, a thread's, an object's
    field(hidden, 0, 1, 0x10);
    u64 list[3] = {hidden.address(), 0, holder.address()}, classList[2] = {u64(list), 3};
    routines.classes = u64(classList); routines.coreImage = u64(&coreImage);

    std::vector<uint8_t> seen(count);
    std::vector<size_t> open;
    std::vector<u64> expected;
    const auto enter = [&](size_t i) {
        if (!seen[i]) { seen[i] = 1; open.push_back(i); expected.push_back(u64(heap[i].words.data())); }
    };
    const auto close = [&] {
        while (!open.empty()) { const auto i = open.back(); open.pop_back(); for (auto next : heap[i].refers) enter(next); }
        std::sort(expected.begin(), expected.end());
    };
    for (const u64 filter : {u64(0), plain.address()}) {
        // A filter names the wanted class: others are followed and not reported.
        u64 hierarchy[1] = {plain.address()};
        plain.set(0xc8, u64(hierarchy)); plain.set(0x128, uint8_t(1));
        List all{static_cast<u64 *>(std::malloc(64 * 8)), 0, 64 | u64(1) << 63}, pending{static_cast<u64 *>(std::malloc(16 * 8)), 0, 16};
        Walk walk{0, 0, &all, filter, &pending, 0, &heap, 0, 0, 0, 0};
        const auto check = [&] {
            auto want = expected;
            if (filter) want.erase(std::remove_if(want.begin(), want.end(), [&](u64 o) { return (at<u64>(o) & ~u64(1)) != filter; }), want.end());
            std::sort(reported.begin(), reported.end());
            assert(reported == want);
            assert(!walk.pending->size);
            reported.clear(); expected.clear();
        };
        std::fill(seen.begin(), seen.end(), 0);
        grown = 0;
        Walker(u64(&walk)).statics(report);
        enter(11); close(); check();
        assert(grown);  // both lists were too short
        // What the first walk found is not found again. The walk starts at an object without marking it.
        size_t start = 0;
        while (seen[start] || heap[start].refers.empty()) ++start;
        Walker(u64(&walk)).root(u64(heap[start].words.data()), report);
        for (auto next : heap[start].refers) enter(next);
        close(); check();
        learned = 1; learn(u64(&walk));
        assert(u64(learned) == std::max((all.size + 3) / 4, room(&pending)));
        assert(all.size > 100);
        unmark(u64(&walk));
        for (auto &o : heap) assert(o.words[0] == o.klass);
        assert(!all.size);
        std::free(all.items); std::free(pending.items);
    }
    std::puts("PASS live objects: the native walk finds what the graph reaches");
}
