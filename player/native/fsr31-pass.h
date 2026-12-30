#pragma once
#ifdef _WIN32
#define FSR_CALLBACK __stdcall
#else
#define FSR_CALLBACK
#endif
#include "fsr31-motion.h"
#include <chrono>
#include <cstdint>
#include <string>

namespace fsr31 {
struct SceneFrame {
    uint32_t index, width, height, renderWidth, renderHeight;
    uintptr_t camera;
    uint32_t sceneColor,sceneDepth,destination;
    uint32_t generation{}, directOutput{};
    bool copyOutput=true;
    int scene;
    float nearClip, farClip, verticalFov, jitterX, jitterY, sharpness;
    motion::Camera clipFromWorld;
    bool reversed;
    // Display's choice for this frame (fsr31-live.h): which upscaler, and the
    // count of choices so far, so a new one is tried afresh after a failure.
    int choice{};
    uint32_t attempt{};
    std::chrono::steady_clock::time_point queued{};
};
enum RenderEvent { Composite, MenuScene };
bool menuReady(uint32_t index);
bool contextLost(uint32_t generation);
uint32_t sharedOutput(uint32_t generation);
void FSR_CALLBACK renderEvent(int event, void *data);
void FSR_CALLBACK releasePass(int event);
void disable(const char *reason);
void running(const std::string &name); // the upscaler that is ready, for FsrStats
void status(const char *format, ...);
}
