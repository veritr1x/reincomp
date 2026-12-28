#pragma once

#include <array>
#include <windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bunker::windows {

// The imported library stands in for Octo's cache: the cache folders show
// every file of the library, and a payload the cache lacks is read from the
// matching library file, on any volume, so Octo has nothing to download.
//
// Octo finds a payload by listing <cache>/v1/301/<shard>/<object>/, then
// stats and opens .meta and the payload. So those folders, their listings
// and .meta are answered from the launcher's index in memory; only what the
// game writes becomes a real file, and a real file always wins.
// Files the library does not hold still come from the local asset server, and
// those completed downloads are candidates for sharing with the library.
class OctoLibrary {
  struct Record {
    std::string name, relative;
    bool android;
    // Octo stats a name many times: the library file is looked up once.
    int resolved = 0;  // 1 found, -1 missing
    std::filesystem::path file;
  };
  // A name below <cache>/v1/301: 0 that folder, 1 a shard, 2 an object, 3 a file in one.
  struct Name { int depth = -1; std::string shard, id, file; };
  // Octo names the folder by its application: 301 is Global, 201 Japanese.
#ifdef REINCOMP_JP
  static constexpr const char *App = "201";
#else
  static constexpr const char *App = "301";
#endif
  using Stamp = std::pair<uint64_t, uint64_t>;  // size and last write time
  std::filesystem::path data_, library_, app_, base_, android_, meta_;
  std::unordered_multimap<std::string, Record> records_;
  // Library files whose MD5 was checked, by cache name. Kept across launches.
  std::unordered_map<std::string, Stamp> verified_;
  std::unordered_set<std::string> hidden_, damaged_;  // removed by the game; failed the MD5 check
  std::array<std::vector<std::string>, 16> shards_;  // object ids by their last digit
  std::string signature_;
  std::mutex mutex_;
  bool loaded_ = false;
  ULONGLONG retryIndexAt_ = 0, awaitIndexUntil_ = 0;

  static bool hexadecimal(const std::string &s, const char *digits) {
    return !s.empty() && s.find_first_not_of(digits) == s.npos;
  }
  static size_t shardIndex(char digit) { return size_t(digit <= '9' ? digit - '0' : digit - 'A' + 10); }
  static bool payloadName(const std::string &s) {
    return (s.size() == 32 || (s.size() == 36 && s.compare(32, 4, ".mp4") == 0)) &&
           hexadecimal(s.substr(0, 32), "0123456789abcdef");
  }
  void load() {
    if (std::filesystem::exists(data_ / "octo-library-v1.tsv.checking")) return;
    // The launcher holds the per-install cache lock throughout play. Recover
    // the single staging link if the previous player exited mid-publication.
    DeleteFileW((data_ / "octo-library-link.tmp").c_str());
    auto revision = library_ / "assets/revisions/0";
    base_ = std::filesystem::weakly_canonical(revision);
    android_ = std::filesystem::weakly_canonical(revision / "android");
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
          path.find_first_of("\\:\t\r") != path.npos || path.find('\0') != path.npos ||
          path.find("/../") != path.npos) continue;
      if (!records_.count(id)) shards_[shardIndex(id.back())].push_back(id);
      records_.emplace(std::move(id), Record{std::move(name), std::move(path), label == "android"});
    }
    // Every .meta the index stands in for reads as this one file: Octo's
    // little-endian DateTime.ToBinary() access time in UTC.
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(meta_.c_str(), GetFileExInfoStandard, &info) || info.nFileSizeLow != 8) {
      FILETIME now;
      GetSystemTimeAsFileTime(&now);
      const uint64_t ticks = ((uint64_t(now.dwHighDateTime) << 32 | now.dwLowDateTime) + 504911232000000000ULL) | 1ULL << 62;
      std::ofstream(meta_, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char *>(&ticks), sizeof(ticks));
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
  std::filesystem::path verifiedPath() const { return data_ / "octo-library-verified-v1.tsv"; }
  // The launcher starts the player while it checks the index. Lookups for
  // the virtual cache wait for that once, so the first scene finds its files.
  void ensureIndex(bool wait) {
    if (loaded_) return;
    auto now = GetTickCount64();
    if (now < retryIndexAt_) return;
    load();
    if (wait && !awaitIndexUntil_) awaitIndexUntil_ = now + 10000;
    while (!loaded_ && wait && GetTickCount64() < awaitIndexUntil_ &&
           std::filesystem::exists(data_ / "octo-library-v1.tsv.checking")) {
      Sleep(50);
      load();
    }
    if (!loaded_) retryIndexAt_ = GetTickCount64() + 1000;
  }
  bool original(Record &entry, std::filesystem::path &file) const {
    namespace fs = std::filesystem;
    if (!entry.resolved) {
      const auto &root = entry.android ? android_ : base_;
      std::error_code error;
      entry.file = fs::canonical(root / fs::u8path(entry.relative), error);
      auto relative = error ? fs::path() : entry.file.lexically_relative(root);
      entry.resolved = !relative.empty() && *relative.begin() != L".." && fs::is_regular_file(entry.file, error) ? 1 : -1;
    }
    file = entry.file;
    return entry.resolved > 0;
  }
  bool parse(const std::filesystem::path &host, Name &name) const {
    if (app_.empty()) return false;
    const auto &text = host.native(), &root = app_.native();
    if (text.size() < root.size() || text.compare(0, root.size(), root)) return false;
    std::wstring_view rest(text);
    rest.remove_prefix(root.size());
    std::string parts[3];
    int depth = 0;
    while (!rest.empty()) {
      if (rest.front() != L'\\' || depth == 3) return false;
      rest.remove_prefix(1);
      const auto part = rest.substr(0, rest.find(L'\\'));
      if (part.empty() || part == L"." || part == L"..") return false;
      for (wchar_t c : part) {
        if (c < 0x21 || c > 0x7e) return false;
        parts[depth] += char(c);
      }
      rest.remove_prefix(part.size());
      ++depth;
    }
    name = {depth, parts[0], parts[1], parts[2]};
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
    ensureIndex(true);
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
  static bool stamp(const std::filesystem::path &file, Stamp &value) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info)) return false;
    value = {uint64_t(info.nFileSizeHigh) << 32 | info.nFileSizeLow,
             uint64_t(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime};
    return true;
  }
  static bool matches(const std::filesystem::path &file, const std::string &name) {
    struct Hash {
      BCRYPT_ALG_HANDLE algorithm = nullptr;
      BCRYPT_HASH_HANDLE hash = nullptr;
      ~Hash() {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
      }
    } state;
    if (BCryptOpenAlgorithmProvider(&state.algorithm, BCRYPT_MD5_ALGORITHM, nullptr, 0) < 0 ||
        BCryptCreateHash(state.algorithm, &state.hash, nullptr, 0, nullptr, 0, 0) < 0) return false;
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::array<unsigned char, 64 * 1024> buffer;
    do {
      in.read(reinterpret_cast<char *>(buffer.data()), buffer.size());
      if (BCryptHashData(state.hash, buffer.data(), static_cast<ULONG>(in.gcount()), 0) < 0) return false;
    } while (in);
    std::array<unsigned char, 16> hash;
    if (!in.eof() || in.bad() || BCryptFinishHash(state.hash, hash.data(), hash.size(), 0) < 0) return false;
    constexpr char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < hash.size(); ++i)
      if (name[2*i] != digits[hash[i] >> 4] || name[2*i + 1] != digits[hash[i] & 15]) return false;
    return true;
  }
public:
  OctoLibrary() {
    const auto data = _wgetenv(L"REINCOMP_PLAYER_DATA"), library = _wgetenv(L"REINCOMP_OCTO_LIBRARY");
    if (library && *library && data && *data) {
      std::error_code error;
      data_ = std::filesystem::canonical(data, error);
      if (error) return;
      library_ = library;
      app_ = data_ / "storage" / "files" / "octo" / "v1" / App;
      meta_ = data_ / "octo-library-meta.bin";
    }
  }
  enum class Provided { None, Cache, Library };
  // host is a name the cache lacks on disk; file is what to look at instead.
  // Cache: a folder or .meta the index stands in for. Library: the library
  // file of a payload. With opening, its MD5 was checked against the name.
  Provided provide(const std::filesystem::path &host, std::filesystem::path &file, bool opening) noexcept {
    namespace fs = std::filesystem;
    try {
      Name name;
      fs::path found;
      std::string key;
      Stamp now{};
      {
        std::lock_guard lock(mutex_);
        if (!parse(host, name) || !name.depth || !known(name, &found)) return Provided::None;
        if (name.depth < 3 || name.file == ".meta") {
          file = name.depth < 3 ? app_ : meta_;  // any folder, the one .meta
          return Provided::Cache;
        }
        key = name.id + "/" + name.file;
        if (!stamp(found, now) || !now.first) return Provided::None;
        auto checked = verified_.find(key);
        if (!opening || (checked != verified_.end() && checked->second == now)) {
          file = std::move(found);
          return Provided::Library;
        }
      }
      // Hash outside the lock: other threads keep probing the cache meanwhile.
      const bool intact = matches(found, name.file);
      std::lock_guard lock(mutex_);
      if (!intact) {
        damaged_.insert(key);
        std::fprintf(stderr, "Octo library: %s differs from its catalog entry; the asset server supplies it\n",
                     found.u8string().c_str());
        return Provided::None;
      }
      verified_[key] = now;
      std::ofstream(verifiedPath(), std::ios::binary | std::ios::app) << key << '\t' << now.first << '\t' << now.second << '\n';
      file = std::move(found);
      return Provided::Library;
    } catch (const std::exception &) { return Provided::None; }
  }
  // The game writes below a folder the index stands in for: make it. With
  // meta, also the .meta it is about to open without creating.
  bool materialize(const std::filesystem::path &host, bool meta = false) noexcept {
    namespace fs = std::filesystem;
    try {
      std::lock_guard lock(mutex_);
      Name name;
      if (!parse(host, name) || name.depth < 2) return false;
      Name folder = name;
      folder.depth = name.depth - 1;
      if (!known(folder)) return false;
      std::error_code error;
      fs::create_directories(host.parent_path(), error);
      if (error) return false;
      if (meta && name.file == ".meta" && !hidden_.count(name.id + "/.meta") && !fs::exists(host, error))
        CopyFileW(meta_.c_str(), host.c_str(), TRUE);
      return true;
    } catch (const std::exception &) { return false; }
  }
  // Octo accepts one payload and .meta per object. A download can have a
  // different digest from the import (for example a changed story motion).
  static bool shadowed(const std::unordered_set<std::string> &disk, const std::string &name, bool folder) {
    if (disk.count(name)) return true;
    if (!folder && payloadName(name))
      for (const auto &leaf : disk) if (payloadName(leaf)) return true;
    return false;
  }
  // Octo evicts an object by moving its folder into the deletion queue t/<id>.
  // Give a virtual object a real directory for that move. Only cache files
  // belong in the queue, so the imported payload stays where it is.
  bool prepareEviction(const std::filesystem::path &source, const std::filesystem::path &dest) noexcept {
    try {
      Name name;
      if (!parse(source, name) || name.depth != 2 ||
          dest != app_.parent_path().parent_path() / "t" / name.id) return false;
      std::lock_guard lock(mutex_);
      if (!known(name)) return false;
      std::filesystem::create_directories(source);
      return true;
    } catch (const std::exception &) { return false; }
  }
  // The game removes a name the index stands in for: gone until the next start.
  bool hide(const std::filesystem::path &host) noexcept {
    try {
      std::lock_guard lock(mutex_);
      Name name;
      if (!parse(host, name) || name.depth < 2 || !known(name)) return false;
      hidden_.insert(name.depth == 2 ? name.id : name.id + "/" + name.file);  // a whole object, or one file of it
      return true;
    } catch (const std::exception &) { return false; }
  }
  // The library's names in a cache folder, each with whether it is a folder.
  // False: not one of those folders. The caller adds the names on disk.
  bool list(const std::filesystem::path &host, std::vector<std::pair<std::string, bool>> &entries) noexcept {
    try {
      std::lock_guard lock(mutex_);
      Name name;
      if (!parse(host, name) || name.depth > 2 || !known(name)) return false;
      entries.clear();
      if (name.depth == 0) {
        for (size_t i = 0; i < shards_.size(); ++i)
          if (!shards_[i].empty()) entries.emplace_back(std::string(1, "0123456789ABCDEF"[i]), true);
      } else if (name.depth == 1) {
        for (const auto &id : shards_[shardIndex(name.shard[0])])
          if (present(id)) entries.emplace_back(id, true);
      } else {
        Name file = name;
        file.depth = 3;
        std::unordered_set<std::string> seen;
        auto range = records_.equal_range(name.id);
        for (auto it = range.first; it != range.second; ++it) {
          file.file = it->second.name;
          std::filesystem::path found;
          if (seen.insert(file.file).second && payload(file, found)) entries.emplace_back(file.file, false);
        }
        if (!entries.empty() && !hidden_.count(name.id + "/.meta")) entries.emplace_back(".meta", false);
      }
      return true;
    } catch (const std::exception &) { return false; }
  }
  // Called following a successful rename, under the guest namespace's exclusive lock.
  void shareDownload(const std::filesystem::path &source, const std::filesystem::path &dest) noexcept {
    namespace fs = std::filesystem;
    if (app_.empty()) return;
    try {
      auto object = dest.parent_path(), shard = object.parent_path();
      if (shard.parent_path() != app_) return;
      auto octo = app_.parent_path().parent_path();
      if (source.parent_path() != octo / "d" && source.parent_path() != octo / "t") return;
      auto id = object.filename().u8string(), name = dest.filename().u8string();
      if (id.empty() || shard.filename() != id.substr(id.size()-1) || !payloadName(name)) return;
      std::lock_guard lock(mutex_);
      ensureIndex(false);
      auto range = records_.equal_range(id);
      for (auto it = range.first; it != range.second; ++it) {
        const auto &entry = it->second;
        if (entry.name != name) continue;
        fs::path original;
        if (!this->original(it->second, original)) continue;
        if (GetFileAttributesW(original.c_str()) & FILE_ATTRIBUTE_READONLY) continue;
        auto stage = data_ / "octo-library-link.tmp";
        if (!CreateHardLinkW(stage.c_str(), original.c_str(), nullptr)) continue;
        struct Cleanup { const fs::path &path; ~Cleanup() { DeleteFileW(path.c_str()); } } cleanup{stage};
        if (matches(stage, name) && matches(dest, name) &&
            MoveFileExW(stage.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
      }
    } catch (const std::exception &) { /* Keep the original completed download. */ }
  }
};
}
