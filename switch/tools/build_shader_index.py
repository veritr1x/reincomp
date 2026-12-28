"""Build an offset index for user-supplied 3.7.1 data, using the desktop asset tools.

This is a developer step. The Switch release carries only file locations,
sizes, checksums and vertex channel masks. No shader text or binaries leave
the player's files. To check a revised asset set, pass --scan for a full
inventory. By default read only the files selected by the previous build.
"""
from __future__ import annotations

import argparse
import gc
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import zipfile
import zlib

import lz4.block
import UnityPy

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "player/native"))
from shader_library import FIRST, PROGRAM, attributes, options, unmask, unused

CHANNELS = [b"in_POSITION0", b"in_NORMAL0", b"in_TANGENT0", b"in_COLOR0",
            *(f"in_TEXCOORD{i}".encode("ascii") for i in range(5))]


def player_file(archive, name):
    path = "assets/bin/Data/" + name
    if path in archive.NameToInfo:
        return archive.read(path)
    parts = []
    while (part := f"{path}.split{len(parts)}") in archive.NameToInfo:
        parts.append(archive.read(part))
    if not parts:
        raise FileNotFoundError(name)
    return b"".join(parts)


def source_key(text):
    return hashlib.sha256(text).digest()


def record(shader):
    """Yield compressed ranges and offsets within the expanded GLES programs."""
    data = shader.read_typetree()
    raw = shader.get_raw_data()
    if shader.type.name == "ComputeShader":
        for variant in data["variants"]:
            if variant["targetRenderer"] != 11:
                continue
            for kernel in variant["kernels"]:
                code = bytes(kernel["code"])
                if b"#version" not in code:
                    continue
                at = code.index(b"#version")
                text = code[at:].rstrip(b"\0")
                yield raw.index(code), code, 0, [((source_key(text),), 0, 3, (at, len(text), 0, 0))]
        return
    if 9 not in data["platforms"]:
        return
    platform = data["platforms"].index(9)
    blob = bytes(data["compressedBlob"])
    start = raw.index(blob)
    name = data["m_ParsedForm"]["m_Name"]
    for offset, size, length in zip(*(data[field][platform] for field in
                                      ("offsets", "compressedLengths", "decompressedLengths")), strict=True):
        if not size or not length:
            continue
        packed = blob[offset:offset + size]
        chunk = lz4.block.decompress(packed, uncompressed_size=length)
        records = []
        for match in PROGRAM.finditer(chunk):
            names = attributes(match[1]).split()
            mask = sum(1 << CHANNELS.index(n) for n in names)
            if [ch for i, ch in enumerate(CHANNELS) if mask & (1 << i)] != names:
                raise ValueError("Unexpected attribute order")
            # GLES graphics shaders are submitted at the context's version.
            # Compute shaders retain their original version and final LF.
            texts = [re.sub(rb"\A#version 3[012]0 es", b"#version 320 es", part.rstrip())
                     for part in match.groups()]
            ends = (match.start(1), len(texts[0]), match.start(2), len(texts[1]))
            priority = 0 if unused(name, options(chunk, match.start())) else 1 + name.startswith(FIRST)
            records.append((tuple(map(source_key, texts)), mask, priority, ends))
        if records:
            yield start + offset, packed, length, records


def chunks(files):
    seen = set()
    for k, (path, data) in enumerate(files):
        if not (k % 48):
            gc.collect()
        for obj in UnityPy.load(data).objects:
            if obj.type.name not in ("Shader", "ComputeShader"):
                continue
            identity = source_key(obj.get_raw_data())
            if identity in seen:
                continue
            seen.add(identity)
            member = "" if path.startswith("player/") else obj.assets_file.name
            for offset, packed, size, items in record(obj):
                yield path, member, obj.byte_start + offset, len(packed), zlib.crc32(packed), size, items


def build(blocks, first):
    """Deduplicate complete programs, keeping source order inside each compressed block."""
    kept = {}
    groups = {}
    for path, member, offset, size, crc, expanded, items in blocks:
        for key, mask, priority, span in items:
            identity = key, mask
            if identity in kept:
                continue
            kept[identity] = True
            if source_key(b"".join(key))[:12].hex() in first:
                priority = 4
            group = priority, path, member, offset, size, crc, expanded
            groups.setdefault(group, []).append((*span, mask))
    plan = bytearray(struct.pack("<8sII", b"NXGLES01", len(kept), len(groups)))
    names = set()
    for (tier, path, member, offset, size, crc, expanded), items in sorted(groups.items(), key=lambda g: -g[0][0]):
        if size > 2 << 20 or expanded > 32 << 20:
            raise ValueError("Block exceeds runtime bounds")
        names.add(path)
        request = json.dumps(dict(op="shader", bundle=path, folder=member, offset=offset, size=size),
                             separators=(",", ":")).encode("ascii")
        plan += struct.pack("<HHIIII", len(request), len(items), size, expanded, crc, tier)
        plan += request
        for entry in items:
            plan += struct.pack("<5I", *entry)
    print(f"{len(kept)} unique programs in {len(groups)} groups, {len(names)} files")
    return bytes(plan), names


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundles", type=Path)
    parser.add_argument("global_apk", type=Path)
    parser.add_argument("jp_apk", type=Path)
    parser.add_argument("--scan", action="store_true")
    parser.add_argument("--out", type=Path, default=HERE / "shaders")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    files = (HERE / "shaders/files.txt").read_text(encoding="utf-8").splitlines()
    first = set((HERE / "shaders/startup.txt").read_text(encoding="ascii").splitlines())
    bundles = [n for n in files if not n.startswith("player/")]
    if args.scan:
        bundles = [p.relative_to(args.bundles).as_posix() for p in args.bundles.rglob("*.assetbundle")]
    bundles.sort(key=lambda n: ((args.bundles / n).stat().st_size, n))
    shared = list(chunks((n, unmask((args.bundles / n).read_bytes(), n)) for n in bundles))
    sources = set()
    for region, apk in (("global", args.global_apk), ("jp", args.jp_apk)):
        with zipfile.ZipFile(apk) as z:
            members = [(n, n[7:]) for n in files if n.startswith("player/")]
            player = list(chunks((n, player_file(z, member)) for n, member in members))
        plan, selected = build(player + shared, first)
        sources.update(selected)
        (args.out / (region + ".idx.z")).write_bytes(zlib.compress(plan, 9))
    (args.out / "files.txt").write_bytes(("\n".join(sorted(sources)) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main()
