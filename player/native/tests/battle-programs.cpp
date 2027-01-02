// Compile with MinGW g++ -std=c++17 battle-programs.cpp and pass a new scratch directory.
#include "../shader-build-windows.h"
#include <cassert>
#include <fstream>
#include <set>

int main(int argc, char **argv) {
    using namespace battle_programs;
    if (argc != 2 || !fs::create_directory(argv[1])) return 1;
    fs::current_path(argv[1]);
    std::set<std::string> names;
    for (const auto &item : profile) {
        std::string name = item.name;
        assert(name.size() == 32 && name.find_first_not_of("0123456789abcdef") == std::string::npos);
        assert(names.insert(name).second);
    }
    for (size_t i = 1; i < std::size(profile); ++i) assert(profile[i - 1].index < profile[i].index);

    const fs::path from = "driver", to = "unity";
    assert(fs::create_directory(from) && fs::create_directory(to));
    const char *id = profile[0].name;
    std::ofstream(from / id) << "compiled";
    installFrom(from, to, false);
    assert(!fs::exists(to / id));
    const auto version = [&](uint32_t revision, size_t count) {
        uint32_t words[5]{revision};
        std::ofstream(to / "version", std::ios::binary).write(reinterpret_cast<char *>(words), count * 4);
        return installFrom(from, to, false);
    };
    version(2, 4);
    assert(!fs::exists(to / id));
    version(3, 5);
    assert(!fs::exists(to / id) && next == std::size(profile));
    version(2, 5);
    assert(fs::file_size(to / id) == 8 && !fs::exists(to / profile[1].name));
    assert(installed);
    prepareNext();
    assert(next == 1);
    static int submitted = 1;
    issue = [](RenderEvent event, int index) {
        assert(event == warmProgram && index == submitted);
        ++submitted;
    };
    for (size_t i = 0; i <= std::size(profile); ++i) prepareNext();
    assert(next == std::size(profile) && submitted == int(next));
    issue = nullptr;
    // Unity's own file stays, except on Radeon, where it can be one that still compiles when it is drawn.
    assert(DeleteFileW((from / id).c_str()));
    std::ofstream(from / id) << "different";
    std::ofstream(from / "driver") << "card";
    std::ofstream(from / (std::string(id) + ".123")) << "unfinished";
    std::ofstream(to / profile[1].name) << "by Unity";
    assert(installFrom(from, to, false) == 0 && fs::file_size(to / id) == 8);
    assert(installFrom(from, to, true) == 1 && fs::file_size(to / id) == 9);
    assert(fs::equivalent(from / id, to / id));  // one file on the drive, under two names
    assert(installFrom(from, to, true) == 0);
    assert(fs::file_size(to / profile[1].name) == 8);
    assert(std::distance(fs::directory_iterator(to), fs::directory_iterator()) == 3);

    shader_build::Library library;
    library.file = std::fopen("library", "w+b");
    assert(library.file && std::fwrite("vfabba", 1, 6, library.file) == 6);
    library.places = {0, 1, 2, 4};
    library.lengths = {1, 1, 2, 2};
    library.programs = {{0, 1, 2}, {0, 1, 3}, {1, 0, 2}};
    const auto key = shader_build::fingerprint(library, 0);
    assert(key == 0x7cd81ef553c2d88eull);
    assert(key != shader_build::fingerprint(library, 1));
    assert(key != shader_build::fingerprint(library, 2));
    // Only matching programs move to the front. A different attribute
    // order and a truncated library must still get ordinary preparation.
    const auto original = library.programs;
    const Program candidates[] = {{0, shader_build::fingerprint(library, 1), "changed"},
                                  {1, shader_build::fingerprint(library, 1), "first"},
                                  {2, shader_build::fingerprint(library, 2), "second"},
                                  {3, key, "missing"}};
    assert(shader_build::prioritizeBattle(library, candidates) == 2);
    assert(library.programs[0] == original[1] && library.programs[1] == original[2] &&
           library.programs[2] == original[0]);
    // Unity's name for a file is the MD5 of both stages' text, here of "vf".
    library.programs = original;
    assert(shader_build::unityName(library, 0) == "6abe33f215bcc63cbd8f92c19e7cd537");

    // Radeon's programs: as new ones, for this card, and only what the driver takes.
    static std::vector<std::string> given;
    static bool takes = true;
    static int deleted = 0, errors = 0;
    shader_build::Functions gl{};
    gl.createProgram = []() -> GLuint { return 1; };
    gl.deleteProgram = [](GLuint id) { assert(id == 1); ++deleted; };
    gl.getProgramiv = [](GLuint, GLenum what, GLint *value) { *value = what == GL_LINK_STATUS ? takes : 6; };
    gl.createShader = [](GLenum) -> GLuint { return 1; };
    gl.shaderSource = [](GLuint, GLsizei, const GLchar *const *, const GLint *) {};
    gl.compileShader = gl.deleteShader = [](GLuint) {};
    gl.attachShader = [](GLuint, GLuint) {};
    gl.bindAttribLocation = [](GLuint, GLuint, const GLchar *) {};
    gl.programParameteri = [](GLuint, GLenum, GLint) {};
    gl.linkProgram = [](GLuint) {};
    gl.finish = [] {};
    const auto get = [](auto &function, const char *name) {
        using F = std::decay_t<decltype(function)>;
        if (!std::strcmp(name, "glGetProgramBinary"))
            function = reinterpret_cast<F>(reinterpret_cast<void *>(+[](GLuint, GLsizei, GLsizei *size, GLenum *format, void *out) {
                std::memcpy(out, "binary", *size = 6);
                *format = 7;
            }));
        else if (!std::strcmp(name, "glGetError"))
            function = reinterpret_cast<F>(reinterpret_cast<void *>(+[]() -> GLenum {
                ++errors;
                return GL_INVALID_ENUM;
            }));
        else
            function = reinterpret_cast<F>(reinterpret_cast<void *>(+[](GLuint, GLenum format, const void *data, GLsizei size) {
                assert(format == 7);
                given.emplace_back(static_cast<const char *>(data), size);
            }));
        return true;
    };
    assert(fs::create_directory("temp") && fs::create_directory("temp/reincomp-gl-0123"));
    assert(fs::create_directory("temp/reincomp-gl-nv-0123") && fs::create_directory("temp/other"));
    const fs::path folder = "temp/reincomp-gl-amd-4567";
    const std::string card = "ATI Technologies Inc. | Card | 1";
    // How long a new process takes to load them, in microseconds. The programs are there when it starts.
    static long took = 900;
    static int timings = 0;
    const auto timed = [](const fs::path &at) -> long {
        assert(list(at).size() == 2);  // all there are, and two have the same text
        ++timings;
        return took;
    };
    const auto open = [&](const std::string &driver) {
        auto store = shader_build::completePrograms(library, gl, get, driver, folder, timed);
        deleted = 0;
        return store;
    };
    assert(!open("NVIDIA Corporation | Card | 1").keep && !timings);
    assert(!fs::exists(folder) && fs::exists("temp/reincomp-gl-0123"));
    auto store = open(card);
    assert(timings == 1 && !store.fromSource);
    assert(store.keep && store.empty && store.line.rfind("#define REINCOMP_NEW_", 0) == 0 && store.line.back() == '\n');
    // What an earlier version left for this driver is gone, and nothing else is.
    assert(!fs::exists("temp/reincomp-gl-0123") && fs::exists("temp/reincomp-gl-nv-0123") && fs::exists("temp/other"));
    for (const auto &[name, unused] : list(folder)) assert(DeleteFileW((folder / name).c_str()));
    assert(!store.load(0) && given.empty());
    store.keep(0, 1);
    const auto file = folder / shader_build::unityName(library, 0);
    assert(fs::file_size(file) == 18 && Binary::read(file).format == 7);
    std::ofstream(file) << "short";
    assert(!store.load(0) && given.empty());
    store.keep(0, 1);
    assert(fs::file_size(file) == 18 && Binary::read(file).format == 7);
    // Every run has a line of its own, or the driver's cache would answer.
    Sleep(20);
    auto again = open(card);
    assert(timings == 1);  // once for a card and its driver
    const auto loaded = again.load(0);
    assert(!again.empty && again.line != store.line && loaded == 1 && !deleted && given == std::vector<std::string>{"binary"});
    gl.deleteProgram(loaded);
    takes = false;
    assert(!again.load(0) && deleted == 2 && errors == 1 && !fs::exists(file));
    takes = true;
    again.keep(0, 1);
    const std::string other = "ATI Technologies Inc. | Other | 1";
    took = -1;  // no answer: keep them, and ask at the next start
    std::ofstream(folder / "old") << "of the first card";
    assert(open(other).keep && timings == 2 && !fs::exists(folder / "old"));
    assert(open(other).keep && timings == 3);

    // A card that takes long to load a saved program has no use for them, nor for Unity's own.
    const fs::path mark = program_source::mark(folder);
    const auto unity = [](const wchar_t *company) { return fs::path("temp") / company / L"Nier Reincarnation" / L"UnityShaderCache"; };
    for (const auto company : {L"SQUARE ENIX Co_,Ltd_", L"SQUARE ENIX Co_,Ltd_ (JP)", L"other"}) fs::create_directories(unity(company));
    took = 68314;
    const auto source = open(other);
    assert(timings == 4 && source.fromSource && !source.keep && !source.load && source.line.empty() && !source.empty);
    assert(!fs::exists(folder) && fs::file_size(mark) == other.size() && fs::exists(unity(L"other")));
    assert(!fs::exists(unity(L"SQUARE ENIX Co_,Ltd_")) && !fs::exists(unity(L"SQUARE ENIX Co_,Ltd_ (JP)")));
    assert(open(other).fromSource && timings == 4 && !fs::exists(folder));
    // Then Unity's loads do nothing, and every other function stays as it is.
    const auto real = reinterpret_cast<PROC>(reinterpret_cast<void *>(+[] {}));
    const auto refused = program_source::answer("glProgramBinary", real, folder);
    assert(refused && refused != real);
    reinterpret_cast<void (WINAPI *)(unsigned, unsigned, const void *, int)>(reinterpret_cast<void *>(refused))(1, 7, "binary", 6);
    assert(program_source::answer("glLinkProgram", real, folder) == real && !program_source::answer("glProgramBinary", nullptr, folder));
    assert(program_source::answer("glProgramBinary", real, {}) == real);
    // Another card with the same driver is timed again.
    took = 900;
    assert(open(card).keep && timings == 5 && !fs::exists(mark) && fs::exists(folder));
    assert(program_source::answer("glProgramBinary", real, folder) == real);

    // The timing itself takes only programs that load, and a few of them.
    given.clear();
    for (int i = 0; i < 12; ++i) {
        const uint32_t header[] = {7, 0, 0};
        std::ofstream(folder / (std::string(31, 'e') + "0123456789ab"[i]), std::ios::binary)
            .write(reinterpret_cast<const char *>(header), i == 3 ? 4 : sizeof header) << "binary";
    }
    assert(shader_build::timeLoads(gl, get, folder) >= 0 && given.size() == 8);
    takes = false;
    assert(shader_build::timeLoads(gl, get, folder) == -1);
    std::fclose(library.file);
}
