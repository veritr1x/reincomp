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
//                       optionally followed by the number of battle programs
//                       and "cached" if every sampled binary loaded, or
//                       "empty" if the store had to be created again
//   warming N           battle programs processed, independent of the build cursor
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
    std::function<GLuint(size_t)> load;        // a linked program for the caller to delete, or zero
    std::function<void(size_t, GLuint)> keep;  // a linked program
    bool empty = false;                        // the previous store is gone
    size_t battle = 0;                         // matching programs moved to the front
    bool fromSource = false;                   // none is kept: the driver's own cache gets each program, drawn once
};

inline std::atomic<bool> stopped{false};

// Hands programs to the driver, a few ahead of the one it waits for: the driver
// works on them with threads of its own. More contexts at once were no faster
// on AMD and crashed NVIDIA's driver.
struct Builder {
    static constexpr size_t ahead = 8;
    // A linked program can still have up to six first draws queued in the
    // Radeon driver, and deleting it does not wait for them. Without a limit
    // the launcher hears nothing for a minute and ends this program.
    static constexpr size_t drawBatch = 16;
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
    // Returns true if the driver accepted an existing binary.
    bool add(size_t index, PFNGLGETSHADERIVPROC checkStage = nullptr) {
        if (store) {
            if (const GLuint program = store->load(index)) {
                gl.deleteProgram(program);
                return true;
            }
        }
        link(index, checkStage);
        return false;
    }
    // As Unity puts a program together. A driver's store also goes by these settings.
    void link(size_t index, PFNGLGETSHADERIVPROC checkStage = nullptr) {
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

// Even an accepted Radeon binary can compile on the first draw with a
// particular target and vertex stream. Exercise the exact binary Unity will
// load, including on a resumed build or when the whole store is already there.
inline size_t warmBattle(Builder &builder, const FirstDraw &draw) {
    using Clock = std::chrono::steady_clock;
    const auto &store = *builder.store;
    const auto &gl = builder.gl;
    size_t processed = 0, drawn = 0, failed = 0;
    Clock::duration took{};
    auto told = Clock::now();
    char line[160];
    while (processed < store.battle && !stopped) {
        const size_t index = processed++;
        GLuint program = store.load(index);
        if (!program) {
            builder.link(index);
            builder.finishOne();
            program = store.load(index);
        }
        if (program) {
            const auto layout = FirstDraw::layout(builder.library.text(builder.library.programs[index][2]));
            const auto start = Clock::now();
            if (draw.run(gl.getProgramiv, program, layout)) {
                // Bound the driver's queue and let Skip take effect between programs.
                gl.finish();
                if (draw.error() == GL_NO_ERROR) {
                    took += Clock::now() - start;
                    ++drawn;
                } else ++failed;
            }
            gl.deleteProgram(program);
        } else ++failed;
        if (Clock::now() - told < std::chrono::milliseconds(100)) continue;
        told = Clock::now();
        std::snprintf(line, sizeof line, "warming %zu\n", processed);
        say(line);
    }
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(took).count();
    std::snprintf(line, sizeof line, "draws %lld us each, %zu of %zu battle programs, %zu unsupported, %zu failed\n",
                  static_cast<long long>(drawn ? us / drawn : 0), drawn, processed, processed - drawn - failed, failed);
    say(line);
    return processed;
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
    std::snprintf(line, sizeof line, "driver %s%s\n", driver.c_str(),
                  store.keep ? " | complete programs 1" : store.fromSource ? " | first draw 4" : "");
    say(line);
    prepare(library, gl, get);

    FirstDraw draw{};
    const bool drawAll = store.fromSource && draw.prepare(get);
    Builder builder{library, gl, {}, drawAll ? &draw : nullptr, store.keep ? &store : nullptr};
    using Clock = std::chrono::steady_clock;
    const size_t count = library.programs.size(), few = std::min<size_t>(count, 64);
    const auto start = Clock::now();
    size_t hits = 0;
    for (size_t i = 0; i < few; ++i) {
        hits += builder.add(i * count / few);
        if (drawAll && (i + 1) % Builder::drawBatch == 0) builder.finish();
    }
    builder.finish();
    const auto took = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
    const bool warm = builder.store && store.battle && draw.prepare(get);
    if (builder.store && (warm || store.empty || hits == few))
        std::snprintf(line, sizeof line, "sample %lld %zu %zu%s\n", static_cast<long long>(took / few), count,
                      warm ? store.battle : 0, hits == few ? " cached" : store.empty ? " empty" : "");
    else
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
    if (warm) next = std::max(next, warmBattle(builder, draw));
    auto told = Clock::now();
    while (next < count && !stopped) {
        builder.add(next++);
        // A start that is cut short goes on from programs whose draws are done.
        if (drawAll) {
            if (next % Builder::drawBatch) continue;
            builder.finish();
        }
        if (Clock::now() - told < std::chrono::milliseconds(100)) continue;
        told = Clock::now();
        std::snprintf(line, sizeof line, "built %zu\n", builder.waiting.empty() ? next : builder.waiting.front().index);
        say(line);
    }
    builder.finish();
    if (next < count || stopped) std::snprintf(line, sizeof line, "built %zu\n", next);
    else std::snprintf(line, sizeof line, "done %zu\n", size_t(builder.refused));
    say(line);
    return 0;
}
}  // namespace shader_build
