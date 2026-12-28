// The cache folder Octo names by its application, as the player is built: -DREINCOMP_JP tests the Japanese one.
#ifdef REINCOMP_JP
#define APP "201"
#else
#define APP "301"
#endif
#include "../../host/octo_cache_file.h"
#include "../../host/octo_library.h"
#include <cassert>
#include <fstream>

int main(int argc, char **argv) {
  assert(argc == 2);
  namespace fs = std::filesystem;
  fs::create_directories(fs::u8path(argv[1]));
  const auto data = fs::canonical(fs::u8path(argv[1]));
  const auto assets = data / "library", revision = assets / "assets/revisions/0";
  const auto octo = data / "storage/files/octo";
  const auto original = revision / "resources/media.bin";
  const std::string id = "523031", digest = "5d41402abc4b2a76b9719d911017c592"; // hello
  const auto dest = octo / "v1/" APP "/1" / id / digest, scratch = octo / "d" / id;
  fs::create_directories(original.parent_path());
  fs::create_directories(dest.parent_path());
  std::ofstream(data / "octo-library-v1.tsv", std::ios::binary)
      << std::string(64, 'a') << '\n' << id << '\t' << digest << "\tbase\tresources/media.bin\n";
  assert(_wputenv_s(L"REINCOMP_PLAYER_DATA", data.c_str()) == 0);
  assert(_wputenv_s(L"REINCOMP_OCTO_LIBRARY", assets.c_str()) == 0);
  bunker::windows::OctoLibrary library;

  std::ofstream(data / "octo-library-link.tmp") << "interrupted";
  std::ofstream(original) << "wrong";
  std::ofstream(dest) << "hello";
  library.shareDownload(scratch, dest);
  assert(!fs::equivalent(original, dest));
  assert(!fs::exists(data / "octo-library-link.tmp"));
  std::ofstream(original) << "hello";
  std::ofstream(dest) << "local";
  library.shareDownload(scratch, dest);
  assert(!fs::equivalent(original, dest));
  std::ofstream(dest) << "hello";
  auto attributes = GetFileAttributesW(original.c_str());
  assert(SetFileAttributesW(original.c_str(), attributes | FILE_ATTRIBUTE_READONLY));
  library.shareDownload(scratch, dest);
  assert(!fs::equivalent(original, dest));
  assert(SetFileAttributesW(original.c_str(), attributes));
  library.shareDownload(data / "unrelated", dest);
  assert(!fs::equivalent(original, dest));
  library.shareDownload(scratch, dest);
  assert(fs::equivalent(original, dest));
  int fd = bunker::windows::OpenGuestFile(dest, _O_WRONLY | _O_TRUNC, _S_IREAD | _S_IWRITE);
  assert(fd >= 0 && _write(fd, "guest", 5) == 5 && _close(fd) == 0);
  assert(!fs::equivalent(original, dest));
  std::string bytes;
  std::ifstream(original) >> bytes;
  assert(bytes == "hello");

  // A previous import's index stays private to the helper until revalidated.
  bunker::windows::OctoLibrary starting;
  std::ofstream(dest) << "hello";
  auto checking = data / "octo-library-v1.tsv.checking";
  std::ofstream(checking) << "";
  starting.shareDownload(scratch, dest);
  assert(!fs::equivalent(original, dest));
  fs::remove(checking);
  Sleep(1050);
  starting.shareDownload(scratch, dest);
  assert(fs::equivalent(original, dest));

  // The cache folders show the library, and a payload the cache lacks is read from it, on any volume.
  using Provided = bunker::windows::OctoLibrary::Provided;
  using Entries = std::vector<std::pair<std::string, bool>>;
  const auto app = fs::path(octo).make_preferred() / "v1" / APP, object = app / "1" / id, listed = object / digest;
  fs::remove_all(app);
  fs::create_directories(app); // Octo makes this folder itself
  std::ofstream(data / "octo-library-v1.tsv", std::ios::binary | std::ios::app)
      << "523132\t" << std::string(32, 'b') << "\tbase\tresources/absent.bin\n";
  fs::path found;
  Entries entries;
  bunker::windows::OctoLibrary reader;
  assert(reader.list(app, entries) && (entries == Entries{{"1", true}, {"2", true}}));
  assert(reader.list(app / "1", entries) && (entries == Entries{{id, true}}));
  assert(reader.list(object, entries) && (entries == Entries{{digest, false}, {".meta", false}}));
  // A file that left the library after it was indexed: once looked for, its object is gone too.
  assert(reader.list(app / "2", entries) && (entries == Entries{{"523132", true}}));
  assert(reader.list(app / "2" / "523132", entries) && entries.empty());
  assert(reader.list(app / "2", entries) && entries.empty() && !reader.list(app / "2" / "523132", entries));
  assert(reader.provide(app / "2" / "523132", found, false) == Provided::None);
  assert(!reader.list(app / "3", entries) && !reader.list(octo / "d", entries));
  assert(reader.provide(app / "2" / "523032", found, false) == Provided::None); // not in the import
  assert(reader.provide(app.parent_path() / "302" / "1" / id, found, false) == Provided::None);
  assert(reader.provide(app / "1", found, false) == Provided::Cache && fs::is_directory(found));
  assert(reader.provide(object, found, false) == Provided::Cache && fs::is_directory(found));
  assert(reader.provide(object / ".meta", found, true) == Provided::Cache && fs::file_size(found) == 8);
  assert(reader.provide(object / std::string(32, '0'), found, true) == Provided::None); // a modified file
  assert(reader.provide(listed, found, false) == Provided::Library && fs::equivalent(found, original));
  found.clear();
  assert(reader.provide(listed, found, true) == Provided::Library && fs::equivalent(found, original));
  assert(!fs::exists(app / "1")); // nothing was made in the cache

  // Octo moves a stale timeline to t/<id> before downloading a replacement.
  // Only the cache directory may move, even when its shard is virtual too.
  {
    bunker::windows::OctoLibrary evict;
    const auto trash = octo / "t" / id;
    assert(!evict.prepareEviction(object, scratch));
    assert(!evict.prepareEviction(object, octo / "t" / "523032"));
    assert(!evict.prepareEviction(app / "1" / "523131", octo / "t" / "523131"));
    assert(!fs::exists(app / "1"));
    fs::create_directories(trash.parent_path());
    assert(evict.prepareEviction(object, trash) && fs::is_empty(object));
    assert(evict.provide(listed, found, true) == Provided::Library);
    fs::rename(object, trash);
    assert(evict.hide(object) && !evict.hide(object));
    assert(!evict.list(object, entries) && evict.provide(listed, found, true) == Provided::None);
    assert(fs::is_empty(trash) && fs::exists(original) && !fs::exists(object));
  }
  // On restart the new motion has a different digest. A merged directory
  // must expose only one payload, while still supplying missing metadata.
  using Library = bunker::windows::OctoLibrary;
  const std::string replacement(32, '0');
  assert(Library::shadowed({replacement}, digest, false));
  assert(!Library::shadowed({replacement}, ".meta", false));
  assert(Library::shadowed({replacement, ".meta"}, ".meta", false));
  assert(!Library::shadowed({".meta"}, digest, false));
  assert(!Library::shadowed({replacement}, digest, true));

  // The game writes .meta or downloads a modified file: the folder becomes real.
  assert(reader.materialize(object / ".meta") && fs::is_directory(object) && !fs::exists(object / ".meta"));
  assert(reader.materialize(object / ".meta", true) && fs::file_size(object / ".meta") == 8);
  assert(!reader.materialize(app / "2" / "523032" / ".meta"));
  // A folder for an object the library lacks, in a shard it lists.
  assert(!fs::exists(app / "2") && reader.materialize(app / "2" / "523032") && fs::is_directory(app / "2") && !fs::exists(app / "2" / "523032"));
  // The game removes the library's name: it is gone for this run.
  assert(reader.hide(listed) && reader.provide(listed, found, false) == Provided::None);
  assert(!reader.list(object, entries)); // only what is on disk is left
  assert(!reader.hide(object / std::string(32, '0')));
  // The game removes a whole object the library stands in for.
  bunker::windows::OctoLibrary remover;
  assert(remover.hide(object) && !remover.list(object, entries) && remover.list(app / "1", entries) && entries.empty());
  assert(remover.provide(listed, found, false) == Provided::None && !remover.hide(object));

  // The MD5 check is remembered for an unchanged file and repeated for a changed one.
  const auto recorded = fs::file_size(data / "octo-library-verified-v1.tsv");
  assert(recorded > 65 + id.size() + digest.size());
  bunker::windows::OctoLibrary again;
  assert(again.provide(listed, found, true) == Provided::Library);
  assert(fs::file_size(data / "octo-library-verified-v1.tsv") == recorded);
  Sleep(20);
  std::ofstream(original) << "wrong";
  assert(again.provide(listed, found, false) == Provided::Library);
  assert(again.provide(listed, found, true) == Provided::None);
  assert(again.provide(listed, found, false) == Provided::None);
}
