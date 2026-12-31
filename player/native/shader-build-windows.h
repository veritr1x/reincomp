#pragma once
// An OpenGL context like the game's for shader-build.h, on a window that is
// never shown. The player's entry program must not import these DLLs: they
// would load at every start of the game, before GuestRuntime.dll has reserved
// its addresses.
#include <windows.h>
#include <winioctl.h>
#include "shader-build.h"
#include "battle-programs.h"

namespace shader_build {
inline uint64_t fingerprint(const Library &library, size_t index) {
    // FNV-1a of the two stages and ordered attribute list, each terminated
    // by a zero, so changes to shader conversion invalidate the profile.
    uint64_t hash = 14695981039346656037ull;
    for (auto id : library.programs[index]) {
        for (unsigned char ch : library.text(id)) hash = (hash ^ ch) * 1099511628211ull;
        hash *= 1099511628211ull;
    }
    return hash;
}

// A preparation that is skipped has the battle programs first. The profile
// is in ascending order, so no swap changes a later candidate.
template<size_t N>
void prioritizeBattle(Library &library, const battle_programs::Program (&profile)[N]) {
    size_t next = 0;
    for (const auto &item : profile) {
        if (item.index < library.programs.size() && fingerprint(library, item.index) == item.fingerprint)
            std::swap(library.programs[next++], library.programs[item.index]);
    }
}

// Unity's name for the cache file of a program: the MD5 of its stages' text
// (GetCachedBinaryName in 2019.4.29f1). It names all of the profile's files.
inline std::string unityName(const Library &library, size_t index) {
    // MinGW's bcrypt.h declares this only for programs that need Windows 10.
    using Hash = LONG (WINAPI *)(void *algorithm, const void *secret, ULONG, const void *data, ULONG, void *out, ULONG);
    static const auto hash = reinterpret_cast<Hash>(reinterpret_cast<void *>(
        GetProcAddress(LoadLibraryExW(L"bcrypt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "BCryptHash")));
    const auto md5 = reinterpret_cast<void *>(0x21);  // BCRYPT_MD5_ALG_HANDLE
    const auto &[vertex, fragment, attributes] = library.programs[index];
    std::string text = library.text(vertex) + library.text(fragment), name;
    unsigned char sum[16];
    if (!hash || text.size() != size_t(library.lengths[vertex]) + library.lengths[fragment] ||
        hash(md5, nullptr, 0, text.data(), ULONG(text.size()), sum, sizeof sum)) return {};
    for (unsigned char byte : sum)
        for (int digit : {byte >> 4, byte & 15}) name += "0123456789abcdef"[digit];
    return name;
}

inline void writeBinary(const Functions &gl, PFNGLGETPROGRAMBINARYPROC binary, GLuint program, const battle_programs::fs::path &path) {
    GLint size = 0;
    gl.getProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &size);
    if (size <= 0 || size > 1 << 24) return;
    std::vector<char> bytes(size);
    GLsizei written = 0;
    GLenum format = 0;
    binary(program, size, &written, &format, bytes.data());
    if (written <= 0 || written > size) return;
    // Unity's 2019.4 OpenGL cache header, then the opaque binary.
    const uint32_t header[] = {format, 0, 0};
    auto temp = path;
    temp += L"." + std::to_wstring(GetCurrentProcessId());
    if (auto file = _wfopen(temp.c_str(), L"wb")) {
        const bool ok = std::fwrite(header, sizeof header, 1, file) == 1 &&
                        std::fwrite(bytes.data(), written, 1, file) == 1;
        if (std::fclose(file) || !ok || !MoveFileW(temp.c_str(), path.c_str()))
            DeleteFileW(temp.c_str());
    }
}

// Radeon's driver returns a program that is new to it complete. The same
// program from its cache links ten times faster, but its binary is a third
// smaller, and its first draw with every kind of target compiles for tens of
// milliseconds. Filling the cache beforehand therefore gave the game, and
// Unity's own cache, only the second kind. So build every program as a new
// one and keep its binary where the game puts it into Unity's cache
// (battle-programs.h). DRIVER names the card, its driver and its version.
template<class Get>
Store completePrograms(const Library &library, const Functions &gl, Get get, const std::string &driver,
                       const battle_programs::fs::path &folder = battle_programs::directory()) {
    namespace fs = battle_programs::fs;
    PFNGLGETPROGRAMBINARYPROC binary;
    PFNGLPROGRAMBINARYPROC load;
    if (driver.rfind("ATI Technologies Inc.", 0) || folder.empty() || !get(binary, "glGetProgramBinary") ||
        !get(load, "glProgramBinary") || unityName(library, 0).empty()) return {};
    std::error_code bad;
    // What earlier drivers and versions left would never be used again.
    for (const auto &other : fs::directory_iterator(folder.parent_path(), bad)) {
        const auto name = other.path().filename().wstring();
        if (!name.rfind(L"reincomp-gl-", 0) && name.rfind(L"reincomp-gl-nv-", 0) && other.path() != folder)
            fs::remove_all(other.path(), bad);
    }
    // One driver serves several cards and takes only the binaries of the same one.
    const auto stamp = folder / "driver";
    std::string of(driver.size() + 1, '\0');
    if (auto file = _wfopen(stamp.c_str(), L"rb")) {
        of.resize(std::fread(of.data(), 1, of.size(), file));
        std::fclose(file);
    }
    if (of != driver) fs::remove_all(folder, bad);
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
    if (of != driver) {
        // All of the programs are half a gigabyte. NTFS packs new files in here to less than half of that.
        const HANDLE opened = CreateFileW(folder.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                          nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (opened != INVALID_HANDLE_VALUE) {
            USHORT format = COMPRESSION_FORMAT_DEFAULT;
            DWORD none;
            DeviceIoControl(opened, FSCTL_SET_COMPRESSION, &format, sizeof format, nullptr, 0, &none, nullptr);
            CloseHandle(opened);
        }
        auto file = _wfopen(stamp.c_str(), L"wb");
        if (!file) return {};
        const bool ok = std::fwrite(driver.data(), 1, driver.size(), file) == driver.size();
        if (std::fclose(file) || !ok) return {};
    }
    const bool room = fs::space(folder, bad).available >= 1ull << 30 && !bad;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    // A line that no earlier run had makes each program new to the driver's cache.
    char line[80];
    std::snprintf(line, sizeof line, "#define REINCOMP_NEW_%08lx%08lx_%lx\n", now.dwHighDateTime, now.dwLowDateTime,
                  GetCurrentProcessId());
    return {line, [&library, &gl, load, folder](size_t index) {
        const auto path = folder / unityName(library, index);
        const auto program = battle_programs::Binary::read(path);
        if (!program) return false;
        const GLuint id = gl.createProgram();
        load(id, program.format, program.bytes.data(), GLsizei(program.bytes.size()));
        GLint linked = 0;
        gl.getProgramiv(id, GL_LINK_STATUS, &linked);
        gl.deleteProgram(id);
        if (!linked) DeleteFileW(path.c_str());
        return linked != 0;
    }, [&library, &gl, binary, folder, room](size_t index, GLuint program) {
        if (room) writeBinary(gl, binary, program, folder / unityName(library, index));
    }};
}

// How long the first draws of a few kept programs take, for shaders.log: a
// card on which that is not a few milliseconds still stalls in the game.
template<class Get>
void timeDraws(const Library &library, const Functions &gl, Get get) {
    PFNGLPROGRAMBINARYPROC load;
    FirstDraw firstDraw{};
    const auto folder = battle_programs::directory();
    if (folder.empty() || !get(load, "glProgramBinary") || !firstDraw.prepare(get)) return;
    size_t drawn = 0;
    std::chrono::steady_clock::duration took{};
    for (size_t i = 0; i < library.programs.size() && drawn < 16; i += library.programs.size() / 64 + 1) {
        const auto layout = FirstDraw::layout(library.text(library.programs[i][2]));
        const auto kept = layout.uv2 ? battle_programs::Binary::read(folder / unityName(library, i)) : battle_programs::Binary{};
        if (!kept) continue;
        const GLuint program = gl.createProgram();
        load(program, kept.format, kept.bytes.data(), GLsizei(kept.bytes.size()));
        GLint linked = 0;
        gl.getProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) {
            const auto start = std::chrono::steady_clock::now();
            firstDraw.run(gl.getProgramiv, program, layout);
            gl.finish();
            took += std::chrono::steady_clock::now() - start;
            ++drawn;
        }
        gl.deleteProgram(program);
    }
    if (!drawn) return;
    char line[80];
    std::snprintf(line, sizeof line, "draws %lld us each, first draws of %zu kept programs\n", static_cast<long long>(
        std::chrono::duration_cast<std::chrono::microseconds>(took).count() / drawn), drawn);
    say(line);
}

template<class Get>
void prepareBinaries(const Library &library, const Functions &gl, Get get) {
    const auto dir = battle_programs::directory();
    PFNGLGETSHADERIVPROC status;
    PFNGLGETPROGRAMBINARYPROC binary;
    if (dir.empty() || !get(status, "glGetShaderiv") || !get(binary, "glGetProgramBinary")) return;
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return;

    // Keep this separate from the timed sample. Only draw these battle
    // variants, in the helper's private context.
    // Unity stores the program before drawing with it. A missing or changed
    // program follows Unity's ordinary source path.
    FirstDraw firstDraw{};
    const bool draw = firstDraw.prepare(get);
    Builder builder{library, gl, {}, draw ? &firstDraw : nullptr};
    for (const auto &item : battle_programs::profile) {
        auto path = dir / item.name;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
            item.index >= library.programs.size() || fingerprint(library, item.index) != item.fingerprint) continue;
        builder.add(item.index, status);
        const GLuint program = builder.waiting.front().program;
        GLint linked = 0;
        gl.getProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) writeBinary(gl, binary, program, path);
        builder.finishOne();
    }
}

inline int runOnWindows(const wchar_t *library) {
    const auto load = [](const wchar_t *name) { return LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); };
    const HMODULE user = load(L"user32.dll"), gdi = load(L"gdi32.dll"), gl = load(L"opengl32.dll");
#define FROM(dll, name) const auto name = reinterpret_cast<decltype(&::name)>(reinterpret_cast<void *>(GetProcAddress(dll, #name)))
    FROM(user, CreateWindowExW); FROM(user, GetDC); FROM(gdi, ChoosePixelFormat); FROM(gdi, SetPixelFormat);
    FROM(gl, wglCreateContext); FROM(gl, wglMakeCurrent); FROM(gl, wglDeleteContext); FROM(gl, wglGetProcAddress);
#undef FROM
    const HDC dc = GetDC(CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, nullptr, nullptr));
    PIXELFORMATDESCRIPTOR format{};
    format.nSize = sizeof format;
    format.nVersion = 1;
    format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    format.cColorBits = 32;
    format.cDepthBits = 24;
    format.cStencilBits = 8;
    HGLRC context = SetPixelFormat(dc, ChoosePixelFormat(dc, &format), &format) ? wglCreateContext(dc) : nullptr;
    if (context && wglMakeCurrent(dc, context)) {
        // Unity's kind of context. A driver may offer it only from within another.
        const auto create = reinterpret_cast<HGLRC (WINAPI *)(HDC, HGLRC, const int *)>(
            reinterpret_cast<void *>(wglGetProcAddress("wglCreateContextAttribsARB")));
        const int core[] = {0x2091, 4, 0x2092, 5, 0x9126, 1, 0};  // WGL_CONTEXT_ MAJOR_VERSION, MINOR_VERSION, PROFILE_MASK
        const HGLRC first = context;
        context = create ? create(dc, nullptr, core) : nullptr;
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(first);
    }
    if (!context || !wglMakeCurrent(dc, context)) {
        std::fprintf(stderr, "Shaders: no OpenGL 4.5 (Windows error %lu)\n", GetLastError());
        return 1;
    }
    const int result = run(_wfopen(library, L"rb"), [&](const char *name) {
        const auto function = reinterpret_cast<void *>(wglGetProcAddress(name));
        return function ? function : reinterpret_cast<void *>(GetProcAddress(gl, name));  // OpenGL 1.1's own
    }, [](const Library &programs, const Functions &functions, auto get, const std::string &driver) {
        return completePrograms(programs, functions, get, driver);
    }, [](Library &programs, const Functions &functions, auto get) {
        if (GetModuleHandleW(L"nvoglv64.dll")) prepareBinaries(programs, functions, get);
        else if (GetModuleHandleW(L"atio6axx.dll")) {
            timeDraws(programs, functions, get);
            prioritizeBattle(programs, battle_programs::profile);
        }
    });
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(context);
    return result;
}
}  // namespace shader_build
