#pragma once
#include "bridge.h"
#include "../native/live-objects.h"
#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <sys/mman.h>

// The guest keeps the three callbacks in its liveness state. The engine can
// have multiple states, and a callback can re-enter Unity, so bind the matching
// native callbacks for each synchronous begin, traversal, and end invocation.
class LinuxLiveness {
    struct Callbacks { addr_t objects, started, stopped; };
    inline static thread_local const Callbacks *current = nullptr;
    struct Scope {
        const Callbacks *previous;
        explicit Scope(const Callbacks &callbacks) : previous(current) { current=&callbacks; }
        ~Scope() { current=previous; }
    };
    std::array<addr_t,3> markers{};
    std::mutex mutex;
    std::map<addr_t,Callbacks> states;
    live_objects::Run guest = nullptr;
    // The walk itself is native (live-objects.h), unless the image is not the one it knows.
    bool native() {
        static const bool ready = [this] {
            const bool ok = live_objects::install(guest, [](size_t bytes) -> void * {
                void *memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
                return memory == MAP_FAILED ? nullptr : memory;
            });
            if (!ok) std::fputs("Asset scan: the game's own walk is used\n", stderr);
            return ok;
        }();
        return ready;
    }
public:
    enum class Step { Root, Statics, End };
    template<class Bind> void install(Bind bind, live_objects::Run run) {
        guest = run;
        markers[0]=bind(recomp::MakeBridge<void(void **,int,void *)>([](void **objects,int count,void *user) {
            if (!current || !current->objects) throw std::logic_error("unbound Unity liveness object callback");
            reinterpret_cast<void(*)(void **,int,void *)>(current->objects)(objects,count,user);
        }));
        for (unsigned i=1; i<markers.size(); ++i) {
            markers[i]=bind(recomp::MakeBridge<void()>([i]{
                if (!current) throw std::logic_error("unbound Unity liveness world callback");
                auto fn=i==1 ? current->started : current->stopped;
                if (!fn) throw std::logic_error("null Unity liveness world callback");
                reinterpret_cast<void(*)()>(fn)();
            }));
        }
    }
    template<class Run> addr_t begin(std::array<addr_t,6> args,Run run) {
        Callbacks callbacks{args[2],args[4],args[5]};
        Scope scope(callbacks);
        if (native() && int(args[1])>=0) args[1]=std::max(int(args[1]),live_objects::learned);
        args[2]=callbacks.objects ? markers[0] : 0;
        args[4]=callbacks.started ? markers[1] : 0;
        args[5]=callbacks.stopped ? markers[2] : 0;
        // The world is stopped from inside this call until the end of the walk, and a stopped
        // thread can hold the allocator: the record is made here and freed after the end.
        std::map<addr_t,Callbacks> made{{0,callbacks}};
        auto record=made.extract(made.begin());
        auto state=run(args);
        if (state) {
            record.key()=state;
            std::lock_guard lock(mutex);
            if (!states.insert(std::move(record)).inserted) throw std::logic_error("duplicate Unity liveness state");
        }
        return state;
    }
    template<class Run> addr_t visit(addr_t state,Step step,addr_t root,Run run) {
        Callbacks callbacks{};
        decltype(states)::node_type ended;
        {
            std::lock_guard lock(mutex);
            callbacks=states.at(state);
            if (step==Step::End) ended=states.extract(state);
        }
        Scope scope(callbacks);
        if (native() && callbacks.objects) {
            const auto found=reinterpret_cast<live_objects::Found>(callbacks.objects);
            switch (step) {
                case Step::Root: live_objects::Walker(state).root(root,found); return 0;
                case Step::Statics: live_objects::Walker(state).statics(found); return 0;
                case Step::End: live_objects::learn(state); live_objects::unmark(state); break;
            }
        }
        return run();
    }
};
