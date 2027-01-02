#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include "gpu-choice.h"
#include "program-source.h"
#include "registry-file.h"
#include "shader-build-windows.h"
#include "shared-folders.h"
#include "unity-semaphores.h"
#include "script-lookup-windows.h"

// Match the GPU selection exports of Unity's Windows standalone entry point.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance = 1;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR commandLine, int show) {
    if (const wchar_t *library = _wgetenv(L"REINCOMP_BUILD_SHADERS")) {
        gpu_choice::install(std::getenv("REINCOMP_GPU"), NvOptimusEnablement, AmdPowerXpressRequestHighPerformance);
        return shader_build::runOnWindows(library);
    }
    constexpr DWORD search = LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
    // Unity startup can occupy the translated IL2CPP image's range, on Proton
    // and on Windows (the game then stops with exit status 130). Load the guest
    // runtime first so it can reserve both fixed-address images.
    const auto runtime = LoadLibraryExW(L"GuestRuntime.dll", nullptr, search);
    if (!runtime) {
        std::fprintf(stderr, "Could not load GuestRuntime.dll (Windows error %lu)\n", GetLastError());
        return 1;
    }
    if (!shared_folders::install(runtime))
        std::fprintf(stderr, "The game's new folders stay closed to other Windows accounts\n");
    gpu_choice::install(std::getenv("REINCOMP_GPU"), NvOptimusEnablement, AmdPowerXpressRequestHighPerformance);
    auto unity = LoadLibraryExW(L"UnityPlayer.dll", nullptr, search);
    using UnityMain = int (WINAPI *)(HINSTANCE, HINSTANCE, PWSTR, int);
    auto start = unity ? reinterpret_cast<UnityMain>(GetProcAddress(unity, "UnityMain")) : nullptr;
    if (!start) {
        std::fprintf(stderr, "Could not load UnityMain from UnityPlayer.dll (Windows error %lu)\n", GetLastError());
        return 1;
    }
    // Unity's settings go to a file of this installation, not to the registry all of them share.
    registry_file::install(unity);
    if (!script_lookup::install(unity))
        std::fprintf(stderr, "Unity keeps its original script search\n");
    if (!unity_semaphores::install(unity))
        std::fprintf(stderr, "Unity keeps the semaphores of Windows\n");
    if (!program_source::install(unity))
        std::fprintf(stderr, "Unity keeps loading saved shader programs\n");
    return start(instance, previous, commandLine, show);
}
