"""Check direct AArch64 tail branches into desktop guest hooks before lifting."""
from bisect import bisect_right
import argparse
import json
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[1]
PC = r"GAME_PC(?:64)?\(\s*([78][0-9a-fA-F]{7})\s*\)"
REGISTER = re.compile(r"\bAddGuest(?:DirectEntry|Probe|Override|Redirect)\s*\(\s*([^,]+),")
TABLES = {"absent_sdk_overrides.h", "server_profile.h", "bunker-events.h",
          "real-time-battle.h", "runtime-host.cpp", "game-pages.h"}
# Non-literal arguments expanded below, plus the runtime probe console.
INDIRECT = {"absent_sdk_overrides.h": {"row.entry"}, "server_profile.h": {"o.entry"},
            "bunker-events.h": {"a.address"}, "real-time-battle.h": {"a.address"},
            "runtime-host.cpp": {"e.address", "p.pc"}, "battle-cleanup.h": {"pc"},
            "game_bootstrap.cpp": {"entry"}, "guest_probes.h": {"entry"},
            "movie_player.cpp": {"pc"}, "octo_download.cpp": {"pc"},
            "story-work.h": {"GAME_PC(pc)"}}


def registrations(sources):
    """Literal addresses, named address constants and desktop adapter tables.

    The guest probe console also accepts arbitrary addresses at run time.
    These cannot be enumerated from source.
    """
    constants = {}
    for text in sources.values():
        for name, pc in re.findall(r"\b(\w+)\s*=\s*" + PC, text):
            constants.setdefault(name, set()).add(int(pc, 16))
    entries = set()
    for path, text in sources.items():
        for arg in REGISTER.findall(text):
            arg = arg.strip()
            if m := re.fullmatch(PC, arg):
                entries.add(int(m[1], 16))
            elif re.fullmatch(r"0x[78][0-9a-fA-F]{7}[ULul]*", arg):
                entries.add(int(arg.rstrip("ULul"), 16))
            elif arg in INDIRECT.get(path.name, ()):
                continue
            elif arg.split("::")[-1] in constants:
                entries.update(constants[arg.split("::")[-1]])
            else:
                raise ValueError(f"{path}: cannot check guest hook address {arg!r}")
        if path.name in TABLES:
            entries.update(int(pc, 16) for pc in re.findall(r'\{\s*' + PC + r'\s*,\s*"', text))
        for group in re.findall(r"for\s*\([^:;{}]*:\s*\{([^{}]+)\}\)\s*AddGuestProbe", text.replace("recomp::", "")):
            entries.update(int(pc, 16) for pc in re.findall(PC, group))
        if path.name == "story-work.h":
            entries.update(int(pc, 16) for pc in re.findall(r'\bX\(([0-9a-f]{8}),"', text))
        if path.name in {"movie_player.cpp", "octo_download.cpp"}:
            pattern = r"\b(?:bind<[^;{}]+?>|property)\(\s*" + PC
            entries.update(int(pc, 16) for pc in re.findall(pattern, text))
    return entries


def desktop_hooks(region):
    sources = {}
    for root in ("host", "player/native", "player/linux"):
        for path in (ROOT / root).rglob("*"):
            if path.suffix in {".cpp", ".h"} and "tests" not in path.parts:
                text = path.read_text(encoding="utf-8")
                sources[path] = re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)
    entries = registrations(sources)
    if region == "jp":
        # Some desktop features are Global-only. guest.h checks for a missing
        # Japanese equivalent when compiling an enabled registration.
        header = (ROOT / "game/jp/addresses.h").read_text()
        pairs = re.findall(r"#define REINCOMP_JP_(\w+)\s+([0-9a-f]{8})\b", header)
        return {int(jp, 16) for base, jp in pairs if int(base, 16) in entries}
    return entries


def branches(code, base, heads, hooks):
    """Yield (branch PC, target) only for B imm26 crossing a trace boundary.

    BL and register branches go through dispatch. A back edge to the start
    of the same trace is a loop, not an incoming call to a replaced entry.
    """
    for match in re.finditer(rb"[\x14-\x17]", code):
        pos = match.start() - 3
        if pos < 0 or pos % 4:
            continue
        pc = base + pos
        word, = struct.unpack_from("<I", code, pos)
        target = pc + ((word & 0x1ffffff) - (word & 0x2000000)) * 4
        if target in hooks:
            n = bisect_right(heads, pc)
            if n and heads[n - 1] != target:
                yield pc, target


def incoming(image, bias, heads, hooks):
    if image[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", image, 18)[0] != 183:
        raise ValueError("Expected a little-endian AArch64 ELF")
    table, = struct.unpack_from("<Q", image, 32)
    stride, count = struct.unpack_from("<HH", image, 54)
    for i in range(count):
        kind, flags, offset, va, _, length = struct.unpack_from("<IIQQQQ", image, table+i*stride)
        if kind == 1 and flags & 1:
            if offset+length > len(image):
                raise ValueError("Truncated executable section")
            yield from branches(memoryview(image)[offset:offset+length], bias+va, heads, hooks)


def check(image, region, library="il2cpp", *, report=False):
    game = ROOT / "game"
    folder = game / "jp" if region == "jp" else game
    heads = sorted(int(x, 16) for x in (folder / f"heads-{library}.txt").read_text().split())
    bias = {"il2cpp": 0x80000000, "unity": 0x70000000}[library]
    baseline = json.loads((game / "hook-branches.json").read_text())[region]
    known = {(int(pc, 16), int(target, 16))
             for target, callers in baseline.items() for pc in callers.split()}
    missed = []
    for pc, target in incoming(image, bias, heads, desktop_hooks(region)):
        edge = f"{pc:08x}->{target:08x}"
        if report:
            print(edge, "existing" if (pc, target) in known else "NEW")
        if (pc, target) not in known:
            missed.append(edge)
    if missed:
        raise ValueError(f"{region} {library}: direct branches can skip guest hooks: " +
                         ", ".join(missed) + ". Hook the caller or review the exact edge in game/hook-branches.json.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("region", choices=["global", "jp"])
    parser.add_argument("native", type=Path, help="folder containing the two original ARM64 libraries")
    args = parser.parse_args()
    for lib in ("il2cpp", "unity"):
        check((args.native / f"lib{lib}.so").read_bytes(), args.region, lib, report=True)
