// What /proc/meminfo says about room for the game's battle heap (host/memory_room.h).
#include "../../../host/memory_room.h"
#include <cassert>

int main() {
    const auto room=memory_room::parse("MemTotal:       16268240 kB\nMemFree:          812344 kB\nMemAvailable:    9876540 kB\nBuffers:               0 kB\n");
    assert(room.total==16268240ull*1024 && room.available==9876540ull*1024);
    // Kernels before 3.14 do not say how much is available: that is no room, not all of it.
    const auto old=memory_room::parse("MemTotal: 16268240 kB\nMemFree: 812344 kB\n");
    assert(old.total==16268240ull*1024 && !old.available);
    const auto none=memory_room::parse("");
    assert(!none.total && !none.available);
#ifdef __linux__
    const auto now=memory_room::read();
    assert(now.total>=now.available && now.available);
#endif
    std::puts("PASS memory room: total and available memory from /proc/meminfo");
}
