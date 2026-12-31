#pragma once
// Builds the game's shader programs before it starts.
//
// A graphics driver builds a program when a scene first draws with it, and the
// game stands still meanwhile. The driver also keeps what it has built, so
// handing it every program beforehand spares the game those pauses. The
// launcher runs this (launcher/shaders.go): on Windows inside WindowsPlayer.exe,
// because the drivers there keep a store for each program file, and on Linux in
// a program of its own. It ends before the game starts, which is when the
// Windows drivers read their store.
//
// It reads the file of shader_library.py and writes lines to stdout:
//   driver VENDOR | RENDERER | VERSION [| complete programs 1]
//   sample US COUNT     the time one program took on average, in microseconds,
//                       from a few spread over the file, and how many it holds
//   built N             the programs before number N are built
//   done REFUSED        after the last one
// After "sample" it waits for "build N" on stdin, to go on from program N.
// It stops when stdin closes.
#include "shader-draw.h"
#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <string>
#include <thread>
#include <type_traits>
#include <unistd.h>
#include <vector>

namespace shader_build {
struct Library {
    std::FILE *file = nullptr;
    std::vector<uint32_t> lengths;
    std::vector<uint64_t> places;
    std::vector<std::array<uint32_t, 3>> programs;  // the texts of vertex shader, fragment shader and attribute names

    bool open(std::FILE *from) {
        char magic[8];
        uint32_t count[2];
        file = from;
        if (!file || std::fread(magic, 1, 8, file) != 8 || std::memcmp(magic, "RESHADE1", 8) ||
            std::fread(count, 4, 2, file) != 2 || count[0] > 1u << 20 || count[1] > 1u << 20) return false;
        lengths.resize(count[0]);
        programs.resize(count[1]);
        if (std::fread(lengths.data(), 4, count[0], file) != count[0] ||
            std::fread(programs.data(), 12, count[1], file) != count[1]) return false;
        uint64_t place = 16 + 4ull * count[0] + 12ull * count[1];
        for (uint32_t length : lengths) {
            if (length > 1u << 24) return false;
            places.push_back(place);
            place += length;
        }
        for (const auto &program : programs)
            for (uint32_t text : program)
                if (text >= lengths.size()) return false;
        return !programs.empty() && !std::fseek(file, 0, SEEK_END) && uint64_t(std::ftell(file)) == place;
    }
    std::string text(uint32_t index) const {
        std::string out(lengths[index], '\0');
        if (std::fseek(file, long(places[index]), SEEK_SET) || std::fread(out.data(), 1, out.size(), file) != out.size()) out.clear();
        return out;
    }
};

struct Functions {
    PFNGLCREATESHADERPROC createShader;
    PFNGLSHADERSOURCEPROC shaderSource;
    PFNGLCOMPILESHADERPROC compileShader;
    PFNGLDELETESHADERPROC deleteShader;
    PFNGLCREATEPROGRAMPROC createProgram;
    PFNGLATTACHSHADERPROC attachShader;
    PFNGLBINDATTRIBLOCATIONPROC bindAttribLocation;
    PFNGLPROGRAMPARAMETERIPROC programParameteri;
    PFNGLLINKPROGRAMPROC linkProgram;
    PFNGLGETPROGRAMIVPROC getProgramiv;
    PFNGLDELETEPROGRAMPROC deleteProgram;
    const GLubyte *(APIENTRY *getString)(GLenum);
    void (APIENTRY *finish)();
    PFNGLMAXSHADERCOMPILERTHREADSKHRPROC maxThreads;  // null without the extension

    template<class Get> bool load(Get get) {
        if (!get(maxThreads, "glMaxShaderCompilerThreadsKHR")) get(maxThreads, "glMaxShaderCompilerThreadsARB");
        return get(createShader, "glCreateShader") && get(shaderSource, "glShaderSource") &&
            get(compileShader, "glCompileShader") && get(deleteShader, "glDeleteShader") &&
            get(createProgram, "glCreateProgram") && get(attachShader, "glAttachShader") &&
            get(bindAttribLocation, "glBindAttribLocation") && get(programParameteri, "glProgramParameteri") &&
            get(linkProgram, "glLinkProgram") && get(getProgramiv, "glGetProgramiv") &&
            get(deleteProgram, "glDeleteProgram") && get(getString, "glGetString") && get(finish, "glFinish");
    }
};

// Where finished programs go when the driver's own cache is no help to the game.
struct Store {
    std::string line;                          // goes below the version line of every shader
    std::function<bool(size_t)> has;           // whether a program is there and the driver still takes it
    std::function<void(size_t, GLuint)> keep;  // a linked program
};

inline std::atomic<bool> stopped{false};

// Hands programs to the driver, a few ahead of the one it waits for: the driver
// works on them with threads of its own. More contexts at once were no faster
// on AMD and crashed NVIDIA's driver.
struct Builder {
    static constexpr size_t ahead = 8;
    const Library &library;
    const Functions &gl;
    struct Pending {
        GLuint program;
        size_t index;
        FirstDraw::Layout layout;
    };
    std::deque<Pending> waiting;
    const FirstDraw *firstDraw = nullptr;
    const Store *store = nullptr;
    int refused = 0;

    GLuint shader(GLenum type, uint32_t index) {
        const GLuint id = gl.createShader(type);
        std::string text = library.text(index);
        if (store) text.insert(text.find('\n') + 1, store->line);
        const char *from = text.data();
        const GLint length = GLint(text.size());
        gl.shaderSource(id, 1, &from, &length);
        gl.compileShader(id);
        return id;
    }
    // As Unity puts a program together. A driver's store also goes by these settings.
    void add(size_t index, PFNGLGETSHADERIVPROC checkStage = nullptr) {
        if (store && store->has(index)) return;
        const auto &[vertex, fragment, attributes] = library.programs[index];
        const GLuint program = gl.createProgram();
        const GLuint parts[] = {shader(GL_VERTEX_SHADER, vertex), shader(GL_FRAGMENT_SHADER, fragment)};
        for (GLuint part : parts) {
            // Unity waits on each stage before it attaches it.
            GLint compiled = 0;
            if (checkStage) checkStage(part, GL_COMPILE_STATUS, &compiled);
            gl.attachShader(program, part);
        }
        std::string names = library.text(attributes);
        const auto layout = firstDraw ? FirstDraw::layout(names) : FirstDraw::Layout{};
        GLuint location = 0;
        for (char *name = std::strtok(names.data(), " "); name; name = std::strtok(nullptr, " "))
            gl.bindAttribLocation(program, location++, name);
        gl.programParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        gl.linkProgram(program);
        for (GLuint part : parts) gl.deleteShader(part);
        waiting.push_back({program, index, layout});
        if (waiting.size() >= ahead) finishOne();
    }
    void finishOne() {
        const auto &[program, index, layout] = waiting.front();
        GLint linked = 0;
        gl.getProgramiv(program, GL_LINK_STATUS, &linked);
        // Mesa answers before its threads are done, and drops their work with the program.
        if (gl.maxThreads)
            for (GLint done = 0; gl.getProgramiv(program, GL_COMPLETION_STATUS_KHR, &done), linked && !done;)
                std::this_thread::sleep_for(std::chrono::microseconds(200));
        refused += !linked;
        if (linked && firstDraw) firstDraw->run(gl.getProgramiv, program, layout);
        if (linked && store) store->keep(index, program);
        gl.deleteProgram(program);
        waiting.pop_front();
    }
    void finish() {
        while (!waiting.empty()) finishOne();
        gl.finish();
    }
};

inline void say(const char *line) {
    std::fputs(line, stdout);
    std::fflush(stdout);
}

// The caller has made an OpenGL context current, of the kind the game uses.
// OPEN returns the Store to use with this driver, or one without a function
// for the driver's own cache. PREPARE runs before the programs are timed.
struct Nothing {
    template<class... Arguments> Store operator()(Arguments &&...) const { return {}; }
};
template<class Find, class Open = Nothing, class Prepare = Nothing>
int run(std::FILE *from, Find find, Open open = {}, Prepare prepare = {}) {
    char line[1024];
    Library library;
    Functions gl;
    if (!library.open(from)) return std::fputs("Shaders: the collected file is missing or damaged\n", stderr), 2;
    const auto get = [&](auto &function, const char *name) {
        function = reinterpret_cast<std::decay_t<decltype(function)>>(find(name));
        return function != nullptr;
    };
    if (!gl.load(get)) return std::fputs("Shaders: this OpenGL driver lacks a function\n", stderr), 3;
    if (gl.maxThreads) gl.maxThreads(0xffffffffu);
    const auto name = [&](GLenum what) {
        const auto text = reinterpret_cast<const char *>(gl.getString(what));
        return std::string(text ? text : "");
    };
    const std::string driver = name(GL_VENDOR) + " | " + name(GL_RENDERER) + " | " + name(GL_VERSION);
    const Store store = open(library, gl, get, driver);
    // The launcher keys its progress by this line, so programs that only the
    // driver's cache holds from an earlier version don't count as prepared.
    std::snprintf(line, sizeof line, "driver %s%s\n", driver.c_str(), store.keep ? " | complete programs 1" : "");
    say(line);
    prepare(library, gl, get);

    Builder builder{library, gl, {}, nullptr, store.keep ? &store : nullptr};
    using Clock = std::chrono::steady_clock;
    const size_t count = library.programs.size(), few = std::min<size_t>(count, 64);
    const auto start = Clock::now();
    for (size_t i = 0; i < few; ++i) builder.add(i * count / few);
    builder.finish();
    const auto took = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
    std::snprintf(line, sizeof line, "sample %lld %zu\n", static_cast<long long>(took / few), count);
    say(line);

    size_t next = 0;
    if (!std::fgets(line, sizeof line, stdin) || std::sscanf(line, "build %zu", &next) != 1) return 0;
    std::thread([] {
        char more;  // getchar would hold a lock that the end of this program waits for
        while (read(0, &more, 1) > 0) {}
        stopped = true;
    }).detach();
    builder.refused = 0;
    auto told = Clock::now();
    while (next < count && !stopped) {
        builder.add(next++);
        if (Clock::now() - told < std::chrono::milliseconds(100)) continue;
        told = Clock::now();
        std::snprintf(line, sizeof line, "built %zu\n", next - builder.waiting.size());
        say(line);
    }
    builder.finish();
    std::snprintf(line, sizeof line, next < count ? "built %zu\n" : "done %zu\n", next < count ? next : size_t(builder.refused));
    say(line);
    return 0;
}
}  // namespace shader_build
