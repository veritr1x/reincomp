#pragma once
// Radeon RX 7000 cards take 50 to 110 ms to load a saved program, and compile
// it once more when it is first drawn (#48, #61). Unity saves every program it
// links and loads it the next time, so each effect stopped the game for that
// long. The same cards link a program from its source in 4 to 12 ms, draws
// included, once the driver has seen it: shader-build-windows.h times the card,
// shows the driver every program, and leaves a mark. With the mark, Unity gets
// no saved program from OpenGL and links from the source, as it does whenever
// a driver refuses one.
#include <windows.h>
#include <cstring>
#include "battle-programs.h"

namespace program_source {
// Beside the folder of saved programs, which such a card has no use for.
inline battle_programs::fs::path mark(battle_programs::fs::path folder) { return folder += L".source"; }

inline decltype(&wglGetProcAddress) find;
inline void WINAPI refuse(unsigned, unsigned, const void *, int) {}  // the program stays without a link

inline PROC answer(LPCSTR name, PROC found, const battle_programs::fs::path &folder) {
    if (!found || folder.empty() || std::strcmp(name, "glProgramBinary") ||
        GetFileAttributesW(mark(folder).c_str()) == INVALID_FILE_ATTRIBUTES) return found;
    std::fputs("Shader programs: linked from their source, which is faster on this card\n", stderr);
    return reinterpret_cast<PROC>(reinterpret_cast<void *>(refuse));
}
// Unity asks for its functions once, with the game's own OpenGL context.
inline PROC WINAPI lookup(LPCSTR name) { return answer(name, find(name), battle_programs::directory()); }

// Takes the place of wglGetProcAddress in the import table of UnityPlayer.dll.
inline bool install(HMODULE unity) {
    const auto base = reinterpret_cast<BYTE *>(unity);
    const auto headers = reinterpret_cast<IMAGE_NT_HEADERS *>(base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
    const auto &imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress) return false;
    for (auto dll = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + imports.VirtualAddress); dll->Name; ++dll) {
        if (!dll->OriginalFirstThunk || _stricmp(reinterpret_cast<const char *>(base + dll->Name), "opengl32.dll")) continue;
        auto name = reinterpret_cast<IMAGE_THUNK_DATA *>(base + dll->OriginalFirstThunk);
        auto slot = reinterpret_cast<IMAGE_THUNK_DATA *>(base + dll->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
            const auto import = reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(base + name->u1.AddressOfData)->Name;
            if (std::strcmp(reinterpret_cast<const char *>(import), "wglGetProcAddress")) continue;
            DWORD protection;
            if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &protection)) return false;
            find = reinterpret_cast<decltype(find)>(reinterpret_cast<void *>(slot->u1.Function));
            slot->u1.Function = reinterpret_cast<ULONG_PTR>(lookup);
            VirtualProtect(slot, sizeof *slot, protection, &protection);
            return true;
        }
    }
    return false;
}
}  // namespace program_source
