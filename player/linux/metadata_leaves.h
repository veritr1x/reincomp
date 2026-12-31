#pragma once
// metadata_accessors.py resolves each getter's field offset and width at
// build time. Read exactly that width, including for unaligned fields.
#include <cstdint>
#include <cstring>

namespace metadata_leaves {
template <unsigned Width> inline uint64_t read(uintptr_t object, unsigned offset) {
    static_assert(Width == 0 || Width == 1 || Width == 2 || Width == 4 || Width == 8);
    const uintptr_t address = object + offset;
    if constexpr (!Width) return address;
    uint64_t value = 0;
    std::memcpy(&value, reinterpret_cast<const void *>(address), Width);
    return value;
}
}
