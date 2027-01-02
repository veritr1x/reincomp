#pragma once
// An OpenGL context like the game's for shader-build.h, on a window that is
// never shown. The player's entry program must not import these DLLs: they
// would load at every start of the game, before GuestRuntime.dll has reserved
// its addresses.
#include <windows.h>
#include <winioctl.h>
#include "shader-build.h"
#include "battle-programs.h"
#include "program-source.h"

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
size_t prioritizeBattle(Library &library, const battle_programs::Program (&profile)[N]) {
    size_t next = 0;
    for (const auto &item : profile) {
        if (item.index < library.programs.size() && fingerprint(library, item.index) == item.fingerprint)
            std::swap(library.programs[next++], library.programs[item.index]);
    }
    return next;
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

inline void writeBinary(const Functions &gl, PFNGLGETPROGRAMBINARYPROC binary, GLuint program,
                        const battle_programs::fs::path &path, DWORD flags = 0) {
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
        if (std::fclose(file) || !ok || !MoveFileExW(temp.c_str(), path.c_str(), flags))
            DeleteFileW(temp.c_str());
    }
}

// How long this driver takes to load a saved program, in microseconds, or -1.
// Takes the first few of FOLDER, in a process that did not build them.
constexpr size_t fewLoads = 8;
template<class Get>
long timeLoads(const Functions &gl, Get get, const battle_programs::fs::path &folder) {
    PFNGLPROGRAMBINARYPROC load;
    if (!get(load, "glProgramBinary")) return -1;
    std::chrono::steady_clock::duration took{};
    long loaded = 0;
    for (const auto &[name, file] : battle_programs::list(folder)) {
        const auto program = battle_programs::Binary::read(folder / name);
        if (!program) continue;
        const GLuint id = gl.createProgram();
        GLint linked = 0;
        const auto start = std::chrono::steady_clock::now();
        load(id, program.format, program.bytes.data(), GLsizei(program.bytes.size()));
        gl.getProgramiv(id, GL_LINK_STATUS, &linked);
        if (linked) took += std::chrono::steady_clock::now() - start;
        gl.deleteProgram(id);
        if (linked && ++loaded == fewLoads) break;
    }
    return loaded ? long(std::chrono::duration_cast<std::chrono::microseconds>(took).count() / loaded) : -1;
}

// Runs this program once more, for timeLoads. Its exit status is the answer.
constexpr wchar_t timeLoadsOf[] = L"REINCOMP_TIME_LOADS";
constexpr DWORD loadsTimed = 1000;
inline long loadsInNewProcess(const battle_programs::fs::path &folder) {
    wchar_t self[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (!n || n >= MAX_PATH) return -1;
    std::wstring command = L"\"" + std::wstring(self) + L"\"";
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION child{};
    // A card chosen in Display has a temporary folder of its own (gpu-choice.h), which the new process finds again.
    const auto temp = folder.parent_path();
    const bool own = !temp.filename().wstring().rfind(L"reincomp-", 0);
    if (own) SetEnvironmentVariableW(L"TMP", temp.parent_path().c_str());
    SetEnvironmentVariableW(timeLoadsOf, folder.c_str());
    const bool started = CreateProcessW(self, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &child);
    SetEnvironmentVariableW(timeLoadsOf, nullptr);
    if (own) SetEnvironmentVariableW(L"TMP", temp.c_str());
    if (!started) return -1;
    DWORD status = 0;
    if (WaitForSingleObject(child.hProcess, 30000) != WAIT_OBJECT_0) TerminateProcess(child.hProcess, 0);
    else GetExitCodeProcess(child.hProcess, &status);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return status >= loadsTimed && status < 1u << 30 ? long(status - loadsTimed) : -1;
}

// Radeon can return a smaller binary from its own cache that compiles on
// first use. Build each program as a new one and save the result for Unity
// (battle-programs.h). Even these binaries can still need a first draw on
// some cards. DRIVER names the card, its driver and its version.
//
// Where loading saved programs is slow in itself, the store only names that:
// the driver's own cache then gets every program, drawn once (program-source.h).
// SLOWLOAD lies far from both kinds: 1 ms on RDNA 2, and 68 and 107 ms on an
// RX 7800 XT and an RX 7600.
constexpr long slowLoad = 20000;
template<class Get>
Store completePrograms(const Library &library, const Functions &gl, Get get, const std::string &driver,
                       const battle_programs::fs::path &folder = battle_programs::directory(),
                       const std::function<long(const battle_programs::fs::path &)> &timed = loadsInNewProcess) {
    namespace fs = battle_programs::fs;
    PFNGLGETPROGRAMBINARYPROC binary;
    PFNGLPROGRAMBINARYPROC load;
    GLenum (APIENTRY *error)();
    if (driver.rfind("ATI Technologies Inc.", 0) || folder.empty() || !get(binary, "glGetProgramBinary") ||
        !get(load, "glProgramBinary") || !get(error, "glGetError") || unityName(library, 0).empty()) return {};
    std::error_code bad;
    const auto source = program_source::mark(folder);
    // What earlier drivers and versions left would never be used again.
    for (const auto &other : fs::directory_iterator(folder.parent_path(), bad)) {
        const auto name = other.path().filename().wstring();
        if (!name.rfind(L"reincomp-gl-", 0) && name.rfind(L"reincomp-gl-nv-", 0) && other.path() != folder && other.path() != source)
            fs::remove_all(other.path(), bad);
    }
    // One driver serves several cards and takes only the binaries of the same one.
    const auto names = [&](const fs::path &path) {
        std::string of(driver.size() + 1, '\0');
        auto file = _wfopen(path.c_str(), L"rb");
        if (!file) return false;
        of.resize(std::fread(of.data(), 1, of.size(), file));
        std::fclose(file);
        return of == driver;
    };
    const auto sign = [&](const fs::path &path) {
        auto file = _wfopen(path.c_str(), L"wb");
        if (!file) return false;
        const bool ok = std::fwrite(driver.data(), 1, driver.size(), file) == driver.size();
        return !std::fclose(file) && ok;
    };
    Store fromSource;
    fromSource.fromSource = true;
    if (names(source)) return fromSource;
    DeleteFileW(source.c_str());
    const auto stamp = folder / "driver";
    const bool fresh = !names(stamp);
    if (fresh) fs::remove_all(folder, bad);
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
    if (fresh) {
        // All of the programs are half a gigabyte. NTFS packs new files in here to less than half of that.
        const HANDLE opened = CreateFileW(folder.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                          nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (opened != INVALID_HANDLE_VALUE) {
            USHORT format = COMPRESSION_FORMAT_DEFAULT;
            DWORD none;
            DeviceIoControl(opened, FSCTL_SET_COMPRESSION, &format, sizeof format, nullptr, 0, &none, nullptr);
            CloseHandle(opened);
        }
        if (!sign(stamp)) return {};
    }
    const bool room = fs::space(folder, bad).available >= 1ull << 30 && !bad;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    // A line that no earlier run had makes each program new to the driver's cache.
    char line[80];
    std::snprintf(line, sizeof line, "#define REINCOMP_NEW_%08lx%08lx_%lx\n", now.dwHighDateTime, now.dwLowDateTime,
                  GetCurrentProcessId());
    Store store{line, [&library, &gl, load, error, folder](size_t index) -> GLuint {
        const auto path = folder / unityName(library, index);
        const auto program = battle_programs::Binary::read(path);
        if (!program) return 0;
        const GLuint id = gl.createProgram();
        if (!id) return 0;
        load(id, program.format, program.bytes.data(), GLsizei(program.bytes.size()));
        GLint linked = 0;
        gl.getProgramiv(id, GL_LINK_STATUS, &linked);
        if (linked) return id;
        error();  // An invalid binary format must not fail the next offscreen draw or its setup.
        gl.deleteProgram(id);
        DeleteFileW(path.c_str());
        return 0;
    }, [&library, &gl, binary, folder, room](size_t index, GLuint program) {
        // A truncated file also counts as a miss. Replace it only once the new binary is on disk.
        if (room) writeBinary(gl, binary, program, folder / unityName(library, index), MOVEFILE_REPLACE_EXISTING);
    }, fresh};
    // Once for each card and driver, with programs of this run or an earlier one.
    const auto tried = folder / "timed";
    if (!names(tried)) {
        Builder builder{library, gl, {}, nullptr, &store};
        const size_t count = library.programs.size(), few = std::min(count, fewLoads);
        if (battle_programs::list(folder).size() < few) {
            for (size_t i = 0; i < few; ++i) builder.link(i * count / few);
            builder.finish();
        }
        const long us = timed(folder);
        char said[96];
        std::snprintf(said, sizeof said, "loads %ld us each from saved programs%s\n", us, us > slowLoad ? ", so the game links from source" : "");
        say(us < 0 ? "loads were not timed\n" : said);
        if (us > slowLoad && sign(source)) {
            // Unity's caches hold the same files, under the names of both editions (battle-programs.h).
            fs::remove_all(folder, bad);
            for (const auto company : {L"SQUARE ENIX Co_,Ltd_", L"SQUARE ENIX Co_,Ltd_ (JP)"})
                fs::remove_all(folder.parent_path() / company / L"Nier Reincarnation" / L"UnityShaderCache", bad);
            return fromSource;
        }
        if (us >= 0) sign(tried);
    }
    return store;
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
    const auto find = [&](const char *name) {
        const auto function = reinterpret_cast<void *>(wglGetProcAddress(name));
        return function ? function : reinterpret_cast<void *>(GetProcAddress(gl, name));  // OpenGL 1.1's own
    };
    if (const wchar_t *folder = _wgetenv(timeLoadsOf)) {
        Functions functions;
        const auto get = [&](auto &function, const char *name) {
            function = reinterpret_cast<std::decay_t<decltype(function)>>(find(name));
            return function != nullptr;
        };
        const long us = functions.load(get) ? timeLoads(functions, get, folder) : -1;
        return us < 0 ? 1 : int(loadsTimed + std::min(us, 1L << 29));
    }
    const int result = run(_wfopen(library, L"rb"), find, [](Library &programs, const Functions &functions, auto get, const std::string &driver) {
        auto store = completePrograms(programs, functions, get, driver);
        if (GetModuleHandleW(L"atio6axx.dll") && !GetModuleHandleW(L"nvoglv64.dll"))
            store.battle = prioritizeBattle(programs, battle_programs::profile);
        return store;
    }, [](const Library &programs, const Functions &functions, auto get) {
        if (GetModuleHandleW(L"nvoglv64.dll")) prepareBinaries(programs, functions, get);
    });
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(context);
    return result;
}
}  // namespace shader_build
