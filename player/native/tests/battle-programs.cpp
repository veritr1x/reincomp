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
    assert(!shader_build::completePrograms(library, gl, get, "NVIDIA Corporation | Card | 1", folder).keep);
    assert(!fs::exists(folder) && fs::exists("temp/reincomp-gl-0123"));
    auto store = shader_build::completePrograms(library, gl, get, card, folder);
    assert(store.keep && store.empty && store.line.rfind("#define REINCOMP_NEW_", 0) == 0 && store.line.back() == '\n');
    // What an earlier version left for this driver is gone, and nothing else is.
    assert(!fs::exists("temp/reincomp-gl-0123") && fs::exists("temp/reincomp-gl-nv-0123") && fs::exists("temp/other"));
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
    auto again = shader_build::completePrograms(library, gl, get, card, folder);
    const auto loaded = again.load(0);
    assert(!again.empty && again.line != store.line && loaded == 1 && !deleted && given == std::vector<std::string>{"binary"});
    gl.deleteProgram(loaded);
    takes = false;
    assert(!again.load(0) && deleted == 2 && errors == 1 && !fs::exists(file));
    takes = true;
    again.keep(0, 1);
    assert(shader_build::completePrograms(library, gl, get, "ATI Technologies Inc. | Other | 1", folder).keep && !fs::exists(file));
    std::fclose(library.file);
}
