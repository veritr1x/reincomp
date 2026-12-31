#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace battle_programs {
namespace fs = std::filesystem;

// Unity 2019.4.29f1 uses its own program IDs. Recorded on the Global
// Chapter 1 and 2 battle routes by matching glGetProgramBinary results to Unity's
// cache files. The index only locates a candidate in the 3.7.1 library.
// Check the exact pair and binding order before using the recorded ID.
struct Program {
    unsigned index;
    uint64_t fingerprint;
    const char *name;
};
inline constexpr Program profile[] = {
#include "battle-programs.inc"
};

// The helper and the game run separately. A binary belongs to one local
// driver installation and adapter, and may not travel with a save.
inline fs::path directory() {
    const auto amd = GetModuleHandleW(L"atio6axx.dll");
    const auto nvidia = GetModuleHandleW(L"nvoglv64.dll");
    // On hybrid machines the module list alone may be ambiguous. Never
    // feed one vendor's program binaries to the other vendor's driver.
    if (amd && nvidia) return {};
    const auto driver = amd ? amd : nvidia;
    wchar_t file[MAX_PATH];
    const auto length = driver ? GetModuleFileNameW(driver, file, MAX_PATH) : 0;
    if (!length || length >= MAX_PATH) return {};
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(file, GetFileExInfoStandard, &info)) return {};
    wchar_t temp[MAX_PATH];
    const auto n = GetTempPathW(MAX_PATH, temp);
    if (!n || n >= MAX_PATH) return {};
    char name[80];
    std::snprintf(name, sizeof name, "reincomp-gl-%s-%08lx%08lx", nvidia ? "nv" : "amd",
                  info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime);
    return fs::path(temp) / name;
}

// A file of Unity's 2019.4 OpenGL cache.
struct Binary {
    uint32_t format = 0;
    std::vector<unsigned char> bytes;
    explicit operator bool() const { return !bytes.empty(); }

    static Binary read(const fs::path &path) {
        Binary out;
        const auto file = _wfopen(path.c_str(), L"rb");
        if (!file) return out;
        uint32_t header[3]{};
        const long size = std::fseek(file, 0, SEEK_END) == 0 ? std::ftell(file) : -1;
        std::rewind(file);
        if (size > 12 && size <= 1 << 24 && std::fread(header, sizeof header, 1, file) == 1 &&
            header[0] && !header[1] && !header[2]) {
            out.format = header[0];
            out.bytes.resize(size - sizeof header);
            if (std::fread(out.bytes.data(), out.bytes.size(), 1, file) != 1) out.bytes.clear();
        }
        std::fclose(file);
        return out;
    }
};

inline fs::path ready;
inline size_t next = std::size(profile);
inline std::atomic<bool> installed{false};

// The finished programs of a folder, by name. A listing answers for thousands
// of files at once, where asking for each one takes half a second.
struct Listed {
    DWORD size;
    uint64_t written;
    bool operator==(const Listed &other) const { return size == other.size && written == other.written; }
};
inline std::map<std::wstring, Listed> list(const fs::path &folder) {
    std::map<std::wstring, Listed> out;
    WIN32_FIND_DATAW item;
    const auto find = FindFirstFileExW((folder / L"*").c_str(), FindExInfoBasic, &item, FindExSearchNameMatch, nullptr,
                                       FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return out;
    do {
        const std::wstring name = item.cFileName;
        if (name.size() == 32)
            out[name] = {item.nFileSizeLow, uint64_t(item.ftLastWriteTime.dwHighDateTime) << 32 | item.ftLastWriteTime.dwLowDateTime};
    } while (FindNextFileW(find, &item));
    FindClose(find);
    return out;
}

// Unity initializes its cache (including invalidating older versions) at
// startup. Only add to it after that. REPLACE is for Radeon, where Unity's own
// file can be of a program that still compiles when it is drawn
// (completePrograms in shader-build-windows.h). Returns how many were added.
inline int installFrom(const fs::path &from, const fs::path &cache, bool replace) {
    uint32_t version[5]{};
    auto file = _wfopen((cache / "version").c_str(), L"rb");
    if (!file) return 0;
    const bool compatible = std::fread(version, sizeof version, 1, file) == 1 &&
                            version[0] == 2 && std::fgetc(file) == EOF;
    std::fclose(file);
    if (!compatible) return 0;
    int added = 0;
    const auto present = list(cache);
    for (const auto &[name, file] : list(from)) {
        const auto source = from / name, target = cache / name;
        if (const auto old = present.find(name); old != present.end()) {
            if (!replace || old->second == file || !DeleteFileW(target.c_str())) continue;
        }
        // The same file under a second name, on a drive that has those.
        added += CreateHardLinkW(target.c_str(), source.c_str(), nullptr) || CopyFileW(source.c_str(), target.c_str(), TRUE);
    }
    ready = cache;
    next = 0;
    installed = true;
    return added;
}

// Unity owns the context. Exercise each prepared binary in a temporary
// program on its render thread. Never bind it or change the camera state.
using RenderEvent = void (WINAPI *)(int);
using Issue = void (*)(RenderEvent, int);
inline Issue issue;
inline void WINAPI warmProgram(int index) {
    if (index < 0 || size_t(index) >= std::size(profile)) return;
    const auto gl = GetModuleHandleW(L"opengl32.dll");
    if (!gl) return;
    const auto find = reinterpret_cast<PROC (WINAPI *)(const char *)>(GetProcAddress(gl, "wglGetProcAddress"));
    if (!find) return;
    const auto create = reinterpret_cast<unsigned (WINAPI *)()>(find("glCreateProgram"));
    const auto load = reinterpret_cast<void (WINAPI *)(unsigned, unsigned, const void *, int)>(find("glProgramBinary"));
    const auto status = reinterpret_cast<void (WINAPI *)(unsigned, unsigned, int *)>(find("glGetProgramiv"));
    const auto destroy = reinterpret_cast<void (WINAPI *)(unsigned)>(find("glDeleteProgram"));
    if (!create || !load || !status || !destroy) return;
    const auto binary = Binary::read(ready / profile[index].name);
    if (!binary) return;
    if (const auto program = create()) {
        load(program, binary.format, binary.bytes.data(), int(binary.bytes.size()));
        int linked = 0;
        status(program, 0x8b82, &linked); // Finish any asynchronous link on the covered frame.
        destroy(program);
    }
}

// Limit the work to one per covered frame. Without plugin events, still
// pay the first file open cost before the battle camera starts rendering.
inline void prepareNext() {
    if (!installed || next == std::size(profile)) return;
    if (issue) {
        issue(warmProgram, int(next++));
        return;
    }
    const auto path = ready / profile[next++].name;
    if (auto file = _wfopen(path.c_str(), L"rb")) {
        uint32_t header[3];
        std::fread(header, sizeof header, 1, file);
        std::fclose(file);
    }
}

// From the first frame on, when Unity has checked its cache. A thread does the
// work, because Radeon has thousands of files the first time.
inline void install() {
    static bool tried;
    if (tried) return;
    tried = true;
    const auto from = directory();
    if (from.empty() || GetFileAttributesW(from.c_str()) == INVALID_FILE_ATTRIBUTES) return;
#ifdef REINCOMP_JP
    constexpr auto company = L"SQUARE ENIX Co_,Ltd_ (JP)";
#else
    constexpr auto company = L"SQUARE ENIX Co_,Ltd_";
#endif
    const auto cache = from.parent_path() / company / L"Nier Reincarnation" / L"UnityShaderCache";
    const bool replace = GetModuleHandleW(L"atio6axx.dll") != nullptr;
    std::thread([from, cache, replace] {
        const auto start = GetTickCount64();
        const int added = installFrom(from, cache, replace);
        std::fprintf(stderr, "Shader programs: %d added to Unity's cache in %llu ms\n", added, GetTickCount64() - start);
    }).detach();
}
}  // namespace battle_programs
