#pragma once
// The folders the game makes can be opened by everyone who can open the folder they are in.
//
// The game's file code (CreatePrivateDirectory in host/filesystem.cpp) gives each new folder to the
// current Windows account alone, as Android does for an app. But an installation can outlive that
// account: after Windows is installed again, or with the disk in another computer, no one could
// open the downloads. GuestRuntime.dll, which holds that code, takes hours to build and is taken from
// the previous release when it can be, so its call is pointed here instead.
#include <windows.h>
#include "unity-semaphores.h"

namespace shared_folders {
inline BOOL (WINAPI *create)(LPCWSTR, LPSECURITY_ATTRIBUTES) = CreateDirectoryW;
inline BOOL WINAPI createShared(LPCWSTR path, LPSECURITY_ATTRIBUTES) { return create(path, nullptr); }

// Call this before the game starts. RUNTIME keeps making private folders if it is not as expected.
inline bool install(HMODULE runtime) {
    const auto slot = unity_semaphores::importSlot(runtime, "CreateDirectoryW");
    DWORD protection;
    if (!slot || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &protection)) return false;
    create = reinterpret_cast<decltype(create)>(*slot);
    *slot = reinterpret_cast<void *>(createShared);
    VirtualProtect(slot, sizeof *slot, protection, &protection);
    return true;
}
}
