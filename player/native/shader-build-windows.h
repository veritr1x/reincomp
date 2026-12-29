#pragma once
// An OpenGL context like the game's for shader-build.h, on a window that is
// never shown. The player's entry program must not import these DLLs: they
// would load at every start of the game, before GuestRuntime.dll has reserved
// its addresses.
#include <windows.h>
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

// The driver specializes these programs at draw time, even when Unity
// loads their linked binaries. Put those draws first on Radeon, including
// after a previous build stopped with only the binaries on disk. The
// profile is in ascending order, so no swap changes a later candidate.
template<size_t N>
void prioritizeBattle(Library &library, const battle_programs::Program (&profile)[N]) {
    size_t next = 0;
    for (const auto &item : profile) {
        if (item.index < library.programs.size() && fingerprint(library, item.index) == item.fingerprint)
            std::swap(library.programs[next++], library.programs[item.index]);
    }
}

template<class Get>
void prepareBinaries(const Library &library, const Functions &gl, Get get) {
    const auto dir = battle_programs::directory();
    PFNGLGETSHADERIVPROC status;
    PFNGLGETPROGRAMBINARYPROC binary;
    if (dir.empty() || !get(status, "glGetShaderiv") || !get(binary, "glGetProgramBinary")) return;
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return;

    // Keep this separate from the timed sample. On NVIDIA only draw
    // these battle variants, in the helper's private context.
    // Unity stores the program before drawing with it. A missing or changed
    // program follows Unity's ordinary source path.
    FirstDraw firstDraw{};
    const bool draw = GetModuleHandleW(L"nvoglv64.dll") && firstDraw.prepare(get);
    Builder builder{library, gl, {}, draw ? &firstDraw : nullptr};
    for (const auto &item : battle_programs::profile) {
        auto path = dir / item.name;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
            item.index >= library.programs.size() || fingerprint(library, item.index) != item.fingerprint) continue;
        builder.add(item.index, status);
        const GLuint program = builder.waiting.front().program;
        GLint linked = 0, size = 0;
        gl.getProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) gl.getProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &size);
        if (size > 0 && size <= 1 << 24) {
            std::vector<char> bytes(size);
            GLsizei written = 0;
            GLenum format = 0;
            binary(program, size, &written, &format, bytes.data());
            if (written > 0 && written <= size) {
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
        }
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
    }, [](Library &lib, const Functions &functions, auto get, bool draw) {
        prepareBinaries(lib, functions, get);
        if (draw) prioritizeBattle(lib, battle_programs::profile);
    });
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(context);
    return result;
}
}  // namespace shader_build
