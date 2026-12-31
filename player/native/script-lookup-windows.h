#pragma once
#include "script-lookup.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>

namespace script_lookup {
#if defined(__x86_64__) && !defined(__arm64ec__)
using Search = void *(*)(const List *, uintptr_t);
inline Search original;
inline void *(*resolve)(const Id *);
inline bool enabled;
inline FILE *profile;
inline double millis;

template<class T> inline T read(const void *p, size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const unsigned char *>(p)+offset, sizeof value);
    return value;
}

inline void *lookup(const List *list, uintptr_t type) {
    LARGE_INTEGER start, finish;
    if (profile) QueryPerformanceCounter(&start);
    bool hit = false;
    static thread_local Cache cache;
    void *script = enabled ? cache.find(list, type, resolve,
        [](void *object, uintptr_t expected) {
            auto data = read<const void *>(object, 0x78);
            return data && read<uintptr_t>(data, 8) == expected;
        },
        [=] { return original(list, type); },
        [](void *object) { return read<Id>(object, 8); }, hit) : original(list, type);
    if (profile) {
        QueryPerformanceCounter(&finish);
        std::fprintf(profile, "%.5f\t%.6f\t%d\t%d\n", start.QuadPart*millis,
                     (finish.QuadPart-start.QuadPart)*millis, int(hit), int(script!=nullptr));
    }
    return script;
}

inline uint32_t signature(const unsigned char *p, size_t size) {
    uint32_t h = 2166136261u;
    while (size--) h = (h ^ *p++) * 16777619u;
    return h;
}

// Before UnityMain, and only on the x64 player pinned by native_release.py.
// The first 12 bytes are four pushes/stores and a stack adjustment, without
// RIP-relative operands. Keep the original search callable on every miss.
inline bool install(HMODULE unity) {
    enabled = !std::getenv("REINCOMP_DISABLE_SCRIPT_CACHE");
    const bool measure = std::getenv("REINCOMP_PROFILE_SCRIPTS") != nullptr;
    if (!enabled && !measure) return true;
    auto *base = reinterpret_cast<unsigned char *>(unity);
    auto *pe = reinterpret_cast<IMAGE_NT_HEADERS *>(base+reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
    if (pe->OptionalHeader.SizeOfImage != 0x19bd000 || pe->FileHeader.TimeDateStamp != 0x6102c61a) return false;
    auto *entry = base+0x8cb520;
    if (signature(entry, 161) != 0xc6f6da33 || signature(base+0xadb60, 64) != 0xaac1b78f) return false;
    resolve = reinterpret_cast<decltype(resolve)>(base+0xadb60);
    constexpr size_t prefix = 12;
    unsigned char jump[prefix] = {0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0}; // movabs rax, target; jmp rax
    auto *saved = static_cast<unsigned char *>(VirtualAlloc(nullptr, 2*prefix, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE));
    if (!saved) return false;
    auto *resume = entry+prefix;
    std::memcpy(jump+2, &resume, sizeof resume);
    std::memcpy(saved, entry, prefix);
    std::memcpy(saved+prefix, jump, prefix);
    DWORD old;
    if (!VirtualProtect(saved, 2*prefix, PAGE_EXECUTE_READ, &old) ||
        !VirtualProtect(entry, prefix, PAGE_EXECUTE_READWRITE, &old)) {
        VirtualFree(saved, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), saved, 2*prefix);
    original = reinterpret_cast<Search>(saved);
    auto *target = &lookup;
    std::memcpy(jump+2, &target, sizeof target);
    std::memcpy(entry, jump, prefix);
    VirtualProtect(entry, prefix, old, &old);
    FlushInstructionCache(GetCurrentProcess(), entry, prefix);
    if (measure) {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        millis = 1000. / frequency.QuadPart;
        profile = std::fopen("script-lookup.tsv", "w");
        if (profile) std::fprintf(profile, "# cache=%d start_ms elapsed_ms hit found\n", int(enabled));
    }
    return true;
}
#else
inline bool install(HMODULE) { return true; }
#endif
}
