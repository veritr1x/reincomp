#pragma once
#include <chrono>
#include <cstdint>
#include <cstring>

namespace fsr31::timing {
using Clock = std::chrono::steady_clock;
inline double elapsed(Clock::time_point from, Clock::time_point to = Clock::now()) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

// Queue families can expose fewer than 64 timestamp bits. Upper bits are
// undefined. Mask the unsigned delta so crossing the counter wrap is safe.
inline double gpuMs(uint64_t begin, uint64_t end, unsigned bits, double periodNs) {
    if (!bits || bits > 64 || !(periodNs > 0)) return -1;
    const auto mask = UINT64_MAX >> (64 - bits);
    return double((end - begin) & mask) * periodNs / 1e6;
}

struct Sample {
    uint32_t frame{};
    int scene{};
    const char *output = "unknown", *reset = "none";
    double queue{}, gap{}, setup{}, inputs{}, signal{}, recycle{}, record{}, submit{}, acquire{}, total{};
};

// Keep GPU samples keyed to the frame that submitted them, not the frame
// that happens to recycle the fence three dispatches later.
struct Window {
    unsigned count{}, resets{}, gpuCount{}, gpuMisses{}, copied{}, menus{};
    double total{}, gpuTotal{}, gpuPeak=-1, gapPeak{}, queuePeak{};
    uint32_t gpuFrame{}, gapFrame{}, queueFrame{}, resetFrame{};
    const char *resetReason="none";
    Sample worst{};
    void add(const Sample &sample) {
        if (!count || sample.total > worst.total) worst=sample;
        if (sample.gap > gapPeak) { gapPeak=sample.gap; gapFrame=sample.frame; }
        if (sample.queue > queuePeak) { queuePeak=sample.queue; queueFrame=sample.frame; }
        ++count;
        total+=sample.total;
        if (std::strcmp(sample.reset,"none")) {
            ++resets;
            resetFrame=sample.frame;
            resetReason=sample.reset;
        }
        copied+=!std::strcmp(sample.output,"copied");
        menus+=!std::strcmp(sample.output,"menu");
    }
    void gpu(uint32_t frame, double ms) {
        if (ms<0) { ++gpuMisses; return; }
        ++gpuCount;
        gpuTotal+=ms;
        if (ms>gpuPeak) { gpuPeak=ms; gpuFrame=frame; }
    }
};
}
