// Optional Windows training object for build/portable_native.mjs --record-targets.
// A bounded histogram of (call site, target PC). Only the training executable
// references this symbol. Use a fresh file for each process.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>

namespace {
struct Bucket {
  alignas(8) volatile LONG64 site;
  volatile LONG target;
  volatile LONG count;
};
static_assert(sizeof(Bucket) == 16);
constexpr uint32_t capacity = 1 << 19;

Bucket *openTable() {
  wchar_t path[1024];
  const DWORD size = GetEnvironmentVariableW(L"REINCOMP_TARGET_COUNTS", path, 1024);
  if (!size || size >= 1024) return nullptr;
  HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return nullptr;
  HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, capacity * sizeof(Bucket), nullptr);
  CloseHandle(file);
  if (!map) return nullptr;
  auto *data = static_cast<Bucket *>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0));
  CloseHandle(map);
  return data; // The mapping lives until this training process exits.
}
}

extern "C" void __bunker_record_target(uint64_t site, uint64_t target) {
  static auto *table = openTable();
  if (!table || !target || target > UINT32_MAX) return;
  uint64_t hash = (site ^ (target * 0x9e3779b97f4a7c15ull)) * 0xbf58476d1ce4e5b9ull;
  const uint32_t slot = hash >> 45;
  for (uint32_t i = 0; i < 32; ++i) {
    Bucket &b = table[(slot + i) & (capacity - 1)];
    auto key = InterlockedCompareExchange64(&b.site, LONG64(site), 0);
    if (key && uint64_t(key) != site) continue;
    auto pc = InterlockedCompareExchange(&b.target, LONG(target), 0);
    if (pc && uint32_t(pc) != target) continue;
    InterlockedIncrement(&b.count);
    return;
  }
}
