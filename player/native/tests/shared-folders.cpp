// A folder that a module asks Windows to make for one account alone takes the permissions of its parent instead.
// This program stands for the module, which calls Windows through its import table like GuestRuntime.dll.
#include "../shared-folders.h"
#include <aclapi.h>
#include <sddl.h>
#include <cassert>
#include <cstdio>
#include <string>

// Reads the import table at each call, as a function of the game does. In one function the compiler reads it once.
[[gnu::noinline]] static BOOL make(const std::wstring &path, SECURITY_ATTRIBUTES *owner) { return CreateDirectoryW(path.c_str(), owner); }

static bool inherits(const std::wstring &path) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    assert(GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr, &descriptor) == ERROR_SUCCESS);
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision;
    assert(GetSecurityDescriptorControl(descriptor, &control, &revision));
    LocalFree(descriptor);
    return !(control & SE_DACL_PROTECTED);
}

int wmain(int, wchar_t **argv) {
    const std::wstring root = argv[1];
    assert(CreateDirectoryW(root.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);
    DWORD flags = 0;
    wchar_t volume[MAX_PATH];
    assert(GetVolumePathNameW(root.c_str(), volume, MAX_PATH) && GetVolumeInformationW(volume, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0));
    SECURITY_ATTRIBUTES owner{sizeof owner, nullptr, FALSE};
    // The permissions that host/filesystem.cpp asks for, with the folder's owner for the account.
    assert(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;OW)", SDDL_REVISION_1, &owner.lpSecurityDescriptor, nullptr));
    const bool permissions = flags & FILE_PERSISTENT_ACLS; // not on exFAT
    assert(make(root + L"\\before", &owner));
    assert(!permissions || !inherits(root + L"\\before"));
    assert(shared_folders::install(GetModuleHandleW(nullptr)));
    assert(make(root + L"\\after", &owner));
    assert(inherits(root + L"\\after"));
    // What Windows answers reaches the game as before.
    assert(!make(root + L"\\after", &owner) && GetLastError() == ERROR_ALREADY_EXISTS);
    assert(!make(root + L"\\none\\inner", &owner) && GetLastError() == ERROR_PATH_NOT_FOUND);
    LocalFree(owner.lpSecurityDescriptor);
    std::puts("shared-folders: ok");
    return 0;
}
