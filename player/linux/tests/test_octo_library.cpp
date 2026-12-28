// g++ -std=c++17 -pthread -I host -I runtime -I third_party/remill-include player/linux/tests/test_octo_library.cpp
// The Linux player shows the imported library in Octo's cache folders and
// reads a payload the cache lacks from the library file (octo_library.h):
// no link or copy, so the library can be on any filesystem.
// The cache folder Octo names by its application, as the player is built: -DREINCOMP_JP tests the Japanese one.
#ifdef REINCOMP_JP
#define APP "201"
#else
#define APP "301"
#endif
#include "../octo_library.h"
#include <algorithm>
#include <cassert>
#include <fcntl.h>

int main() {
    namespace fs = std::filesystem;
    using Entries = std::vector<std::pair<std::string, bool>>;
    char pattern[] = "/tmp/octo-library-XXXXXX";
    const fs::path data = fs::canonical(mkdtemp(pattern));
    const auto library = data / "library", revision = library / "assets/revisions/0";
    const auto octo = data / "unity/octo"; // Unity's persistent data, apart from the launcher's
    const auto original = revision / "resources/media.bin";
    const std::string id = "523031", digest = "5d41402abc4b2a76b9719d911017c592"; // hello
    const auto app = octo / "v1/" APP, object = app / "1" / id, dest = object / digest;
    fs::create_directories(original.parent_path());
    fs::create_directories(app); // Octo makes this folder itself
    std::ofstream(original) << "hello";
    std::ofstream(data / "octo-library-v1.tsv")
        << std::string(64, 'a') << '\n' << id << '\t' << digest << "\tbase\tresources/media.bin\n"
        << "523132\t" << std::string(32, 'b') << "\tbase\tresources/absent.bin\n";
    setenv("REINCOMP_PLAYER_DATA", data.c_str(), 1);
    setenv("REINCOMP_OCTO_LIBRARY", library.c_str(), 1);

    linux_files::OctoLibrary cache;
    struct stat st{};
    Entries entries;
    bool real = false;
    auto names = [&](const fs::path &folder) {
        std::vector<std::string> out;
        if (!cache.list(folder.c_str(), entries, real)) return out;
        for (auto &entry : entries) out.push_back(entry.first + (entry.second ? "/" : ""));
        std::sort(out.begin(), out.end());
        return out;
    };
    // Octo lists the folders when it starts: the library's files are in them.
    assert((names(app) == std::vector<std::string>{"1/", "2/"}) && real);
    assert((names(app / "1") == std::vector<std::string>{id + "/"}) && !real);
    assert((names(object) == std::vector<std::string>{".meta", digest}) && !real);
    assert(names(app / "2" / "523132").empty()); // listed in the index, absent from the library
    assert(!cache.list((app / "3").c_str(), entries, real) && !cache.list((octo / "d").c_str(), entries, real));
    assert(!cache.list((data / "elsewhere/octo/v1/" APP).c_str(), entries, real));
    assert(cache.stat((app / "1").c_str(), st) && S_ISDIR(st.st_mode));
    assert(cache.stat((object.string() + "/").c_str(), st) && S_ISDIR(st.st_mode));
    assert(cache.stat((object / ".meta").c_str(), st) && S_ISREG(st.st_mode) && st.st_size == 8);
    assert(cache.stat(dest.c_str(), st) && S_ISREG(st.st_mode) && st.st_size == 5);
    assert(!cache.stat((object / std::string(32, '0')).c_str(), st)); // a modified file
    assert(!cache.stat((app / "2/523032").c_str(), st) && !cache.stat((app / "2/523132" / std::string(32, 'b')).c_str(), st));
    assert(!fs::exists(app / "1")); // nothing was made on disk

    char bytes[16];
    int fd = cache.open((object / ".meta").c_str(), O_RDONLY);
    assert(fd >= 0 && read(fd, bytes, sizeof(bytes)) == 8 && close(fd) == 0);
    fd = cache.open(dest.c_str(), O_RDONLY);
    assert(fd >= 0 && read(fd, bytes, sizeof(bytes)) == 5 && !memcmp(bytes, "hello", 5) && close(fd) == 0);
    assert(cache.open((object / std::string(32, '0')).c_str(), O_RDONLY) < 0);

    // A mod can replace an object even if the shard has never existed on disk.
    const auto trash = octo / "t" / id;
    {
        linux_files::OctoLibrary evict;
        assert(!evict.evict(object.c_str(), (octo / "t/523132").c_str()));
        assert(!fs::exists(object));
        // Missing destination parent: keep the original visible for a retry.
        assert(evict.evict(object.c_str(), trash.c_str()) == -1);
        assert(evict.stat(dest.c_str(), st));
        fs::create_directories(trash.parent_path());
        assert(evict.evict(object.c_str(), trash.c_str()) == 0);
        assert(fs::is_empty(trash) && !fs::exists(object) && fs::exists(original));
        assert(!evict.stat(object.c_str(), st) && !evict.stat(dest.c_str(), st));
        fs::remove(trash);
    }

    // On the next launch the downloaded version must shadow the original.
    assert(cache.materialize((object / ".meta").c_str()) && fs::is_directory(object) && !fs::exists(dest));
    assert(!cache.materialize((app / "2/523032/.meta").c_str()));
    std::ofstream(object / std::string(32, '0')) << "modified";
    assert((names(object) == std::vector<std::string>{".meta", std::string(32, '0')}) && real);
    assert(cache.materialize((object / ".meta").c_str(), true));
    assert((names(object) == std::vector<std::string>{".meta", std::string(32, '0')}) && real);
    // The game removes the library's name: it is gone for this run.
    assert(cache.hide(dest.c_str()) && !cache.stat(dest.c_str(), st) && cache.open(dest.c_str(), O_RDONLY) < 0);
    assert(names(object).empty()); // only what is on disk is left: an ordinary listing
    assert(!cache.hide((object / std::string(32, '0')).c_str()));

    linux_files::OctoLibrary revert;
    assert(revert.evict(object.c_str(), trash.c_str()) == 0);
    assert(fs::file_size(trash / std::string(32, '0')) == 8 && fs::file_size(original) == 5);
    assert(!revert.stat(dest.c_str(), st));

    // The MD5 check is remembered for an unchanged file and repeated for a changed one.
    const auto recorded = fs::file_size(data / "octo-library-verified-v1.tsv");
    assert(recorded > 65 + id.size() + digest.size());
    linux_files::OctoLibrary again;
    assert((fd = again.open(dest.c_str(), O_RDONLY)) >= 0 && close(fd) == 0);
    assert(fs::file_size(data / "octo-library-verified-v1.tsv") == recorded);
    std::ofstream(original) << "wrong!";
    assert(again.stat(dest.c_str(), st) && again.open(dest.c_str(), O_RDONLY) < 0 && !again.stat(dest.c_str(), st));

    // Until the launcher has checked the index, lookups wait for it.
    std::ofstream(data / "octo-library-v1.tsv.checking") << "";
    linux_files::OctoLibrary starting;
    std::thread launcher([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        std::ofstream(original) << "hello";
        fs::remove(data / "octo-library-v1.tsv.checking");
    });
    assert((fd = starting.open(dest.c_str(), O_RDONLY)) >= 0 && close(fd) == 0);
    launcher.join();
    fs::remove_all(data);
}
