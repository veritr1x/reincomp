// The collector saves its registers while every other thread is stopped, and a stopped thread can hold
// Unity's allocator lock. So the save must neither allocate nor free (gc_registers.h, nonlocal_jmp.cpp).
#include "../gc_registers.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>

static thread_local bool worldStopped=false;
void *operator new(size_t bytes) {
    if (worldStopped) { std::fputs("FAIL allocated while the threads are stopped\n",stderr); std::_Exit(1); }
    if (auto *p=std::malloc(bytes)) return p;
    throw std::bad_alloc();
}
void operator delete(void *p) noexcept {
    if (p && worldStopped) { std::fputs("FAIL freed while the threads are stopped\n",stderr); std::_Exit(1); }
    std::free(p);
}
void operator delete(void *p,size_t) noexcept { operator delete(p); }

namespace {
using linux_gc::Jumps;
alignas(16) uint8_t stack[4096];
constexpr uint64_t cookie=0x5a5a5a5a5a5a5a5aull;
Jumps jumps{[] { return Jumps::Thread{1,1,uintptr_t(stack),uintptr_t(stack)+sizeof stack}; },
    linux_gc::environment,[] { return uint64_t(6); },[](addr_t pc) { return pc==GAME_PC(825b0580); },cookie};
bool saved;
addr_t buffer;
template<class F> bool refuses(F f) {
    try { f(); } catch (const std::runtime_error &) { return true; }
    return false;
}
}
// The game's helper: a jmp_buf in its own frame, then setjmp.
extern "C" Memory *GAME_SUB(825b0544)(State &s,addr_t,Memory *memory) {
    s.gpr.sp.qword-=0x140;
    s.gpr.x30.qword=GAME_PC(825b0580);
    buffer=s.gpr.sp.qword+8;
    jumps.Save(s,buffer,1);
    uint64_t x19;
    std::memcpy(&x19,reinterpret_cast<void *>(buffer+15*8),8);
    saved=(x19^cookie)==0x1919;
    s.gpr.sp.qword+=0x140;
    return memory;
}

int main() {
    static State state{};
    state.gpr.sp.qword=uintptr_t(stack)+2048;
    state.gpr.x19.qword=0x1919;
    for (int i=0;i<3;++i) {
        saved=false;
        worldStopped=true;
        linux_gc::spill(state,GAME_PC(825b0544),nullptr);
        worldStopped=false;
        assert(saved && !linux_gc::currentFrame);
    }
    // Nothing can jump back there, and nobody else's buffer is accepted.
    assert(refuses([]{ jumps.Inspect(state,buffer,1); }));
    assert(refuses([]{ jumps.Save(state,buffer,1); }));
    std::puts("PASS gc registers: saved without the allocator");
}
