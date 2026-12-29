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
    installFrom(from, to);
    assert(!fs::exists(to / id));
    const auto version = [&](uint32_t revision, size_t count) {
        uint32_t words[5]{revision};
        std::ofstream(to / "version", std::ios::binary).write(reinterpret_cast<char *>(words), count * 4);
        installFrom(from, to);
    };
    version(2, 4);
    assert(!fs::exists(to / id));
    version(3, 5);
    assert(!fs::exists(to / id) && next == std::size(profile));
    version(2, 5);
    assert(fs::file_size(to / id) == 8 && !fs::exists(to / profile[1].name));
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
    std::ofstream(from / id) << "different";
    installFrom(from, to);
    assert(fs::file_size(to / id) == 8);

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
    shader_build::prioritizeBattle(library, candidates);
    assert(library.programs[0] == original[1] && library.programs[1] == original[2] &&
           library.programs[2] == original[0]);
    std::fclose(library.file);
}
