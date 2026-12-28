#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <vector>

using addr_t = uintptr_t;
struct Memory {};
struct Register { addr_t qword; };
struct State { struct { Register x0, x1, x2, x3, pc, x30; } gpr; };
static bool poll;
static bool __bunker_guest_poll_requested() { return poll; }
static void __remill_write_memory_64(Memory *, addr_t dest, addr_t value) {
    std::memcpy(reinterpret_cast<void *>(dest), &value, sizeof value);
}
namespace recomp {
using Entry = Memory *(*)(State &, addr_t, Memory *);
static void AddGuestDirectEntry(addr_t, Entry) {}
}
static struct VM {
    addr_t Run(addr_t, std::initializer_list<addr_t>) { std::abort(); }
} vm, *threads = &vm;
#include "../liveness-walk.h"
using namespace liveness_walk;
template<class T> static addr_t address(T *p) { return reinterpret_cast<addr_t>(p); }

int main() {
    addr_t klass[40]{}, descriptor[40]{}, allItems[5]{}, pendingItems[5]{};
    reinterpret_cast<uint8_t *>(klass)[0x12e] = 0x20;
    addr_t children[2] = {address(klass), address(klass)};
    ObjectList all{allItems, 0, 5}, pending{pendingItems, 0, 5};
    addr_t context[] = {0, address(&all), 0, address(&pending)};
    addr_t object[] = {address(descriptor) | 1, 0, address(children+1), 0, address(children), address(children+1)};
    State s{};
    s.gpr.x30.qword = 123;
    s.gpr.x1.qword = address(context);
    s.gpr.x0.qword = address(object);
    descriptor[1] = 1 | (uint64_t(1) << 61) | (uint64_t(1) << 59) | (uint64_t(1) << 58);
    pending.capacity = 2;
    assert(!VisitLivenessBitmap(s) && !all.size && !pending.size);
    assert(children[0] == address(klass) && children[1] == address(klass));
    pending.capacity = 5;
    poll = true;
    assert(!VisitLivenessBitmap(s) && !all.size);
    poll = false;
    assert(VisitLivenessBitmap(s));
    assert(s.gpr.pc.qword == 123 && s.gpr.x0.qword == 0); // Last child was a duplicate.
    assert(all.size == 2 && pending.size == 2 && allItems[0] == address(children+1));
    assert(allItems[1] == address(children) && pendingItems[0] == allItems[0] && pendingItems[1] == allItems[1]);
    descriptor[1] = 1;
    s.gpr.x0.qword = address(object);
    assert(VisitLivenessBitmap(s) && s.gpr.x0.qword == address(object));

    // An unboxed entry with one primitive, a static field and a string.
    addr_t types[3][2] = {{0, 0x080000}, {0, 0x120010}, {0, 0x0e0000}};
    addr_t fields[3][4] = {{0, address(types[0]), 0, 16}, {0, address(types[1]), 0, 0},
                           {0, address(types[2]), 0, 24}};
    addr_t value[] = {99, address(children)};
    descriptor[0x80/8] = address(fields);
    reinterpret_cast<uint8_t *>(descriptor)[0x11c] = 3;
    reinterpret_cast<uint8_t *>(descriptor)[0x12e] = 0x86;
    s.gpr.x0.qword = address(value);
    s.gpr.x1.qword = 1;
    s.gpr.x2.qword = address(descriptor);
    s.gpr.x3.qword = address(context);
    children[0] = address(klass);
    assert(VisitLivenessValue(s) && s.gpr.x0.qword == 1 && pending.size == 3);
    s.gpr.x0.qword = address(value);
    children[0] = address(klass);
    for (auto flags : {0x110000, 0x150000, 0x400e0000}) {
        types[2][1] = flags;
        assert(!VisitLivenessValue(s) && all.size == 3 && children[0] == address(klass));
    }
}
