// The names under which the Windows player's shared headers (../native) know their host: calls into the game,
// its IL2CPP exports, Unity's main thread and a clock. Include in the namespace that includes those headers,
// and call bindHost before they are used.
const std::atomic<uint64_t> *mainThread=nullptr;
LinuxGameCall call;
LinuxGameSymbol symbol;
void bindHost(LinuxGameCall run,LinuxGameSymbol find,const std::atomic<uint64_t> &unityThread) {
    call=std::move(run); symbol=std::move(find); mainThread=&unityThread;
}

struct { operator uint64_t() const { return mainThread?mainThread->load(std::memory_order_relaxed):0; } } owner;
uint64_t GetCurrentThreadId() { return uint64_t(gettid()); }
uint64_t GetTickCount64() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC,&now);
    return uint64_t(now.tv_sec)*1000+uint64_t(now.tv_nsec)/1000000;
}
struct Threads { uint64_t Run(addr_t pc,const std::vector<addr_t> &args={}) const { return call(pc,args); } } threadsValue;
const Threads *threads=&threadsValue;
struct Modules { addr_t Symbol(addr_t,const char *name) const { return symbol(name); } } modulesValue;
const Modules *modules=&modulesValue;
constexpr addr_t handle=0;
