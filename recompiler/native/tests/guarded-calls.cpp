// Link a shard that imported sum with the canonical entry and a tiny host.
// A null TLS offset forces cache misses through the real slow-path ABI.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <initializer_list>

using Word = uint64_t;
constexpr unsigned x0 = 544, x1 = x0 + 16, lr = x0 + 30 * 16, sp = lr + 16, pc = sp + 16;
struct alignas(16) State {
  char bytes[1200]{};
  Word get(unsigned at) const { Word n; std::memcpy(&n, bytes + at, 8); return n; }
  void set(unsigned at, Word n) { std::memcpy(bytes + at, &n, 8); }
};
using Entry = void *(*)(State &, Word, void *);
static unsigned calls, jumps;
static Word last;
extern "C" {
Word __bunker_exec_tls_offset = 0, __bunker_poll_tls_offset = 0;
Word __bunker_guest_override_filter[1024]{};
char __bunker_trace_anchor;
uint32_t __bunker_guest_poll_requested() { return 0; }
void __bunker_guest_poll_slow(...) { __builtin_trap(); }
uint32_t __bunker_guest_transfer_pending(State &) { return 0; }
void *__bunker_guest_call_finish(State &, void *, void *) { __builtin_trap(); }
void *__bunker_guest_call(State &state, Word target, void *memory, Word expected, Word saved, Entry direct) {
  assert(!direct && saved == state.get(sp));
  ++calls;
  last = target;
  state.set(x0, 42);
  state.set(pc, expected);
  return memory;
}
void *__remill_jump(State &state, Word target, void *memory) {
  ++jumps;
  last = target;
  state.set(x0, 99);
  state.set(pc, state.get(lr));
  return memory;
}
void *repeated(State &, Word, void *) asm(REPEATED);
void *indirect(State &, Word, void *) asm(INDIRECT);
void *forwarding(State &, Word, void *) asm(FORWARDING);
}

int main() {
  alignas(16) Word stack[16]{};
  alignas(16) Word table[4]{}, object[] = {Word(table), 0};
  State state;
  auto run = [&](Entry entry, Word target, bool hook) {
    calls = jumps = 0;
    table[3] = object[1] = target;
    state.set(x0, Word(object));
    state.set(x1, 3);
    state.set(lr, 0x808088);
    state.set(sp, Word(stack + 16));
    const auto bit = (SUM >> 2) & 65535;
    __bunker_guest_override_filter[bit / 64] = hook ? Word(1) << (bit % 64) : 0;
    assert(entry(state, 0x1000, table) == table);
    assert(state.get(sp) == Word(stack + 16) && state.get(pc) == 0x808088);
    return state.get(x0);
  };
  assert(run(repeated, SUM, false) == Word(object) + 2500 * 3 && !calls);
  for (bool hook : {false, true}) for (Word target : {Word(SUM), Word(SUM + 0x100000)}) {
    const bool fast = !hook && target == SUM;
    assert(run(indirect, target, hook) == (fast ? Word(object) + 8 : 43));
    assert(calls == !fast && (fast || target == last));
    assert(run(forwarding, target, hook) == (fast ? Word(object) : 99));
    assert(jumps == !fast && (fast || target == last));
  }
}
