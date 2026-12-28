#pragma once
// The imported library stands in for Octo's cache: the cache folders show
// every file of the library, and a payload the cache lacks is read from the
// matching library file, on any filesystem, so Octo has nothing to download.
//
// Octo fills its own database by listing <cache>/v1/301/<shard>/<object>/
// when it starts, then stats each .meta and payload. So the folders, their
// listings and .meta are answered from the launcher's index in memory; only
// what the game writes becomes a real file, and a real file always wins.
#include "octo_http.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace linux_files {

class OctoLibrary {
    using Clock = std::chrono::steady_clock;
    using Stamp = std::pair<uint64_t, uint64_t>;  // size and modification time
    struct Record {
        std::string name, relative;
        bool android;
        // Octo stats a name many times: the library file is looked up once.
        int resolved = 0;  // 1 found, -1 missing
        std::filesystem::path file;
    };
    std::filesystem::path data_, base_, android_;
    std::unordered_multimap<std::string, Record> records_;
    // Library files whose MD5 was checked, by cache name. Kept across launches.
    std::unordered_map<std::string, Stamp> verified_;
    std::unordered_set<std::string> hidden_, damaged_;  // removed by the game; failed the MD5 check
    std::array<std::vector<std::string>, 16> shards_;  // object ids by their last digit
    std::string signature_, root_;  // root_: the game's spelling of the cache folder
    std::mutex mutex_;
    bool loaded_ = false, awaited_ = false;
    Clock::time_point retryIndexAt_{}, awaitIndexUntil_{};

    static bool hexadecimal(std::string_view s, const char *digits) {
        return !s.empty() && s.find_first_not_of(digits) == s.npos;
    }
    static size_t shardIndex(char digit) { return size_t(digit <= '9' ? digit - '0' : digit - 'A' + 10); }
    static bool payloadName(std::string_view s) {
        return (s.size() == 32 || (s.size() == 36 && s.substr(32) == ".mp4")) &&
               hexadecimal(s.substr(0, 32), "0123456789abcdef");
    }
    std::filesystem::path verifiedPath() const { return data_ / "octo-library-verified-v1.tsv"; }
    void load() {
        namespace fs = std::filesystem;
        std::error_code error;
        if (fs::exists(data_ / "octo-library-v1.tsv.checking", error)) return;
        std::ifstream input(data_ / "octo-library-v1.tsv", std::ios::binary);
        std::string row;
        if (!std::getline(input, row) || row.size() != 64 || !hexadecimal(row, "0123456789abcdef")) return;
        loaded_ = true;
        signature_ = row;
        while (std::getline(input, row)) {
            auto a = row.find('\t'), b = row.find('\t', a + 1), c = row.find('\t', b + 1);
            if (a == row.npos || b == row.npos || c == row.npos) continue;
            auto id = row.substr(0, a), name = row.substr(a + 1, b - a - 1);
            auto label = row.substr(b + 1, c - b - 1), path = row.substr(c + 1);
            if (id.size() < 4 || id.size() > 194 || id.size() % 2 || !hexadecimal(id, "0123456789ABCDEF") ||
                !payloadName(name) || (label != "base" && label != "android") ||
                (path.rfind("assetbundle/", 0) && path.rfind("resources/", 0)) ||
                path.find_first_of("\\\t\r") != path.npos || path.find('\0') != path.npos ||
                path.find("/../") != path.npos) continue;
            if (!records_.count(id)) shards_[shardIndex(id.back())].push_back(id);
            records_.emplace(std::move(id), Record{std::move(name), std::move(path), label == "android"});
        }
        std::ifstream checked(verifiedPath(), std::ios::binary);
        if (std::getline(checked, row) && row == signature_) {
            while (std::getline(checked, row)) {
                auto a = row.find('\t'), b = row.find('\t', a + 1);
                if (a == row.npos || b == row.npos) continue;
                try {
                    verified_[row.substr(0, a)] = {std::stoull(row.substr(a + 1, b - a - 1)), std::stoull(row.substr(b + 1))};
                } catch (const std::exception &) { /* An interrupted last row. */ }
            }
        } else {
            checked.close();
            std::ofstream(verifiedPath(), std::ios::binary | std::ios::trunc) << signature_ << '\n';
        }
    }
    // The launcher starts the player while it checks the index. Wait for
    // that once, so the first scene finds its files.
    void ensureIndex() {
        if (loaded_) return;
        auto now = Clock::now();
        if (now < retryIndexAt_) return;
        load();
        if (!awaited_) {
            awaited_ = true;
            awaitIndexUntil_ = now + std::chrono::seconds(10);
        }
        std::error_code error;
        while (!loaded_ && Clock::now() < awaitIndexUntil_ &&
               std::filesystem::exists(data_ / "octo-library-v1.tsv.checking", error)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            load();
        }
        if (!loaded_) retryIndexAt_ = Clock::now() + std::chrono::seconds(1);
    }
    bool original(Record &entry, std::filesystem::path &file) const {
        namespace fs = std::filesystem;
        if (!entry.resolved) {
            const auto &root = entry.android ? android_ : base_;
            std::error_code error;
            entry.file = fs::canonical(root / entry.relative, error);
            auto relative = error ? fs::path() : entry.file.lexically_relative(root);
            entry.resolved = !relative.empty() && *relative.begin() != ".." && fs::is_regular_file(entry.file, error) ? 1 : -1;
        }
        file = entry.file;
        return entry.resolved > 0;
    }
    static bool stamp(const std::filesystem::path &file, Stamp &value) {
        struct stat st{};
        if (::stat(file.c_str(), &st)) return false;
        value = {uint64_t(st.st_size), uint64_t(st.st_mtim.tv_sec) * 1000000000ULL + uint64_t(st.st_mtim.tv_nsec)};
        return true;
    }
    static bool matches(const std::filesystem::path &file, const std::string &name) {
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        bunker::windows::octo_http::detail::Md5 md5;
        std::vector<char> buffer(256 * 1024);
        do {
            in.read(buffer.data(), std::streamsize(buffer.size()));
            md5.Update(reinterpret_cast<const uint8_t *>(buffer.data()), size_t(in.gcount()));
        } while (in);
        return in.eof() && !in.bad() && md5.HexDigest() == name.substr(0, 32);
    }
    // The cache is Unity's <persistent data>/octo, which the game names one way.
    bool cacheFolder(std::string_view folder) {
        constexpr std::string_view leaf = "/octo";
        if (!root_.empty()) return folder == root_;
        if (folder.size() <= leaf.size() || folder.front() != '/' || folder.substr(folder.size() - leaf.size()) != leaf ||
            folder.find("/../") != folder.npos) return false;
        root_ = folder;
        return true;
    }

    // A name below <cache>/v1/301: 0 that folder, 1 a shard, 2 an object, 3 a file in one.
    struct Name { int depth = -1; std::string shard, id, file; };
    // Octo names the folder by its application: 301 is Global, 201 Japanese.
#ifdef REINCOMP_JP
    static constexpr const char *App = "/v1/201";
#else
    static constexpr const char *App = "/v1/301";
#endif
    bool parse(const char *path, Name &name) {
        constexpr std::string_view marker = App;
        if (data_.empty() || !path) return false;
        std::string_view text(path);
        while (text.size() > 1 && text.back() == '/') text.remove_suffix(1);
        const auto at = text.find(marker);
        if (at == text.npos || !cacheFolder(text.substr(0, at))) return false;
        auto rest = text.substr(at + marker.size());
        std::string_view parts[3];
        int depth = 0;
        while (!rest.empty()) {
            if (rest.front() != '/' || depth == 3) return false;
            rest.remove_prefix(1);
            parts[depth] = rest.substr(0, rest.find('/'));
            if (parts[depth].empty() || parts[depth] == "." || parts[depth] == "..") return false;
            rest.remove_prefix(parts[depth++].size());
        }
        name.depth = depth;
        name.shard = parts[0];
        name.id = parts[1];
        name.file = parts[2];
        if (depth >= 1 && (name.shard.size() != 1 || !hexadecimal(name.shard, "0123456789ABCDEF"))) return false;
        if (depth >= 2 && (!hexadecimal(name.id, "0123456789ABCDEF") || name.id.back() != name.shard[0])) return false;
        return depth < 3 || name.file == ".meta" || payloadName(name.file);
    }
    // The library file behind a payload name, unless the game removed that name.
    bool payload(const Name &name, std::filesystem::path &file) {
        if (hidden_.count(name.id) || hidden_.count(name.id + "/" + name.file) || damaged_.count(name.id + "/" + name.file)) return false;
        auto range = records_.equal_range(name.id);
        for (auto it = range.first; it != range.second; ++it)
            if (it->second.name == name.file && original(it->second, file)) return true;
        return false;
    }
    // The object has a payload to show. The index lists only files the library
    // held when it was written, so this looks at no file: Octo lists whole
    // shards when it starts. An object with nothing to show has no folder
    // here, because Octo removes a cache folder it finds empty.
    bool present(const std::string &id) const {
        if (hidden_.count(id)) return false;
        auto range = records_.equal_range(id);
        for (auto it = range.first; it != range.second; ++it) {
            const auto key = id + "/" + it->second.name;
            if (it->second.resolved >= 0 && !hidden_.count(key) && !damaged_.count(key)) return true;
        }
        return false;
    }
    // What the index holds for a name; with file, the library file of a payload.
    bool known(const Name &name, std::filesystem::path *file = nullptr) {
        ensureIndex();
        if (!loaded_) return false;
        if (name.depth == 0) return true;
        if (name.depth == 1) return !shards_[shardIndex(name.shard[0])].empty();
        if (name.depth == 2) return present(name.id);
        if (name.file == ".meta") return !hidden_.count(name.id + "/.meta") && present(name.id);
        std::filesystem::path found;
        if (!payload(name, found)) return false;
        if (file) *file = std::move(found);
        return true;
    }
    // .meta is a little-endian DateTime.ToBinary() access time in UTC.
    static uint64_t metaTicks() {
        const auto unix_ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count() / 100;
        return (621355968000000000ULL + uint64_t(unix_ticks)) | 1ULL << 62;
    }

public:
    OctoLibrary() {
        namespace fs = std::filesystem;
        const char *data = std::getenv("REINCOMP_PLAYER_DATA"), *library = std::getenv("REINCOMP_OCTO_LIBRARY");
        if (!data || !*data || !library || !*library) return;
        std::error_code error;
        auto canonical = fs::canonical(data, error);
        if (error) return;
        auto revision = fs::weakly_canonical(fs::path(library) / "assets/revisions/0", error);
        if (error) return;
        data_ = std::move(canonical);
        base_ = revision;
        android_ = revision / "android";
    }
    // Each call answers for a name the real filesystem does not hold.

    bool stat(const char *path, struct stat &out) noexcept {
        try {
            std::lock_guard lock(mutex_);
            Name name;
            std::filesystem::path file;
            if (!parse(path, name) || !known(name, &file)) return false;
            if (name.depth == 3 && name.file != ".meta") return ::stat(file.c_str(), &out) == 0 && out.st_size > 0;
            // A folder or .meta that exists in the index only: shaped after the cache folder.
            if (::stat(root_.c_str(), &out)) return false;
            out.st_ino = std::hash<std::string_view>{}(path) | 1;
            if (name.depth == 3) {
                out.st_mode = S_IFREG | 0644;
                out.st_nlink = 1;
                out.st_size = 8;
                out.st_blocks = 8;
            }
            return true;
        } catch (const std::exception &) { return false; }
    }
    // The library file behind a payload name, its MD5 checked against that
    // name. Unity's own loaders open files without the game's libc, so they
    // are handed this path.
    bool resolve(const char *path, std::string &library) noexcept {
        try {
            Name name;
            std::filesystem::path file;
            std::string key;
            Stamp now{};
            {
                std::lock_guard lock(mutex_);
                if (!parse(path, name) || name.depth != 3 || name.file == ".meta" || !known(name, &file)) return false;
                key = name.id + "/" + name.file;
                if (!stamp(file, now) || !now.first) return false;
                auto checked = verified_.find(key);
                if (checked != verified_.end() && checked->second == now) {
                    library = file.string();
                    return true;
                }
            }
            // Hash outside the lock: other threads keep probing the cache meanwhile.
            const bool intact = matches(file, name.file);
            std::lock_guard lock(mutex_);
            if (!intact) {
                damaged_.insert(key);
                std::fprintf(stderr, "Octo library: %s differs from its catalog entry; the asset server supplies it\n", file.c_str());
                return false;
            }
            verified_[key] = now;
            std::ofstream(verifiedPath(), std::ios::binary | std::ios::app) << key << '\t' << now.first << '\t' << now.second << '\n';
            library = file.string();
            return true;
        } catch (const std::exception &) { return false; }
    }
    // A read-only descriptor: the checked library file, or an 8-byte .meta.
    // -1 when the name is not the library's.
    int open(const char *path, int flags) noexcept {
        try {
            {
                std::lock_guard lock(mutex_);
                Name name;
                if (!parse(path, name) || name.depth != 3 || !known(name)) return -1;
                if (name.file == ".meta") {
                    int fd = ::memfd_create("octo-meta", (flags & O_CLOEXEC) ? MFD_CLOEXEC : 0);
                    const uint64_t ticks = metaTicks();
                    if (fd >= 0 && (::write(fd, &ticks, sizeof(ticks)) != sizeof(ticks) || ::lseek(fd, 0, SEEK_SET))) {
                        ::close(fd);
                        fd = -1;
                    }
                    return fd;
                }
            }
            std::string library;
            return resolve(path, library) ? ::open(library.c_str(), flags) : -1;
        } catch (const std::exception &) { return -1; }
    }
    // The game writes below a folder that exists in the index only: make it.
    // With meta, also the .meta it is about to open without creating.
    bool materialize(const char *path, bool meta = false) noexcept {
        try {
            std::lock_guard lock(mutex_);
            Name name;
            if (!parse(path, name) || name.depth < 2) return false;
            const bool file = name.depth == 3;
            name.depth = file ? 2 : 1;
            if (!known(name)) return false;
            auto folder = std::filesystem::path(root_) / std::string_view(App).substr(1) / name.shard;
            if (file) folder /= name.id;
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            if (error) return false;
            if (meta && file && name.file == ".meta" && !hidden_.count(name.id + "/.meta") && !std::filesystem::exists(folder / ".meta", error)) {
                const uint64_t ticks = metaTicks();
                std::ofstream(folder / ".meta", std::ios::binary).write(reinterpret_cast<const char *>(&ticks), sizeof(ticks));
            }
            return true;
        } catch (const std::exception &) { return false; }
    }
    // Octo moves stale objects to t/<id> before it downloads a replacement.
    // A virtual folder has no files to move. Give it an empty directory so
    // rename can succeed, then hide the old library entry for this session.
    std::optional<int> evict(const char *source, const char *dest) noexcept {
        namespace fs = std::filesystem;
        try {
            std::lock_guard lock(mutex_);
            Name name;
            if (!dest || !parse(source, name) || name.depth != 2 ||
                fs::path(dest) != fs::path(root_) / "t" / name.id || !known(name))
                return std::nullopt;
            fs::create_directories(source);
            auto entry = hidden_.insert(name.id);
            int result = ::rename(source, dest);
            if (result != 0) hidden_.erase(entry.first);
            return result;
        } catch (const std::exception &) { return std::nullopt; }
    }
    // The game removes a name the library provides: gone until the next start.
    bool hide(const char *path) noexcept {
        try {
            std::lock_guard lock(mutex_);
            Name name;
            if (!parse(path, name) || name.depth != 3 || !known(name)) return false;
            hidden_.insert(name.id + "/" + name.file);
            return true;
        } catch (const std::exception &) { return false; }
    }
    // The names of a cache folder with the library's among them. real says
    // whether the folder also exists on disk. False: not one of those folders.
    bool list(const char *path, std::vector<std::pair<std::string, bool>> &entries, bool &real) noexcept {
        namespace fs = std::filesystem;
        try {
            std::lock_guard lock(mutex_);
            Name name;
            if (!parse(path, name) || name.depth > 2 || !known(name)) return false;
            std::unordered_set<std::string> seen;
            std::error_code error;
            entries.clear();
            real = false;
            for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
                real = true;
                auto leaf = it->path().filename().string();
                entries.emplace_back(leaf, it->is_directory(error));
                seen.insert(std::move(leaf));
            }
            real = real || fs::is_directory(path, error);
            auto add = [&](const std::string &leaf, bool directory) {
                if (!seen.count(leaf)) entries.emplace_back(leaf, directory);
            };
            if (name.depth == 0) {
                for (size_t i = 0; i < shards_.size(); ++i)
                    if (!shards_[i].empty()) add(std::string(1, "0123456789ABCDEF"[i]), true);
            } else if (name.depth == 1) {
                for (const auto &id : shards_[shardIndex(name.shard[0])])
                    if (present(id)) add(id, true);
            } else if (std::any_of(seen.begin(), seen.end(), payloadName)) {
                // Octo rejects folders with two payloads. A private download
                // takes precedence even if its digest differs from the import.
                if (!hidden_.count(name.id + "/.meta")) add(".meta", false);
            } else {
                Name file = name;
                file.depth = 3;
                bool any = false;
                auto range = records_.equal_range(name.id);
                for (auto it = range.first; it != range.second; ++it) {
                    file.file = it->second.name;
                    fs::path found;
                    if (!seen.count(file.file) && payload(file, found)) {
                        add(file.file, false);
                        seen.insert(file.file);
                        any = true;
                    }
                }
                if (any && !hidden_.count(name.id + "/.meta")) add(".meta", false);
            }
            return true;
        } catch (const std::exception &) { return false; }
    }
};

inline OctoLibrary &octoLibrary() {
    static OctoLibrary library;
    return library;
}
}
