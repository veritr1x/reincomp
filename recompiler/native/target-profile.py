"""Reduce one or more Windows training histograms to guarded call predictions.

    python recompiler/native/target-profile.py OUT.json RUN.bin [...]
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import json
import struct


def predictions(files, entries, minimum=1000):
    counts = defaultdict(Counter)
    for file in files:
        data = file.read_bytes()
        if len(data) != 16 * (1 << 19):
            raise ValueError(f"Invalid target histogram size in {file}")
        for site, pc, count in struct.iter_unpack("<QII", data):
            if count and site and pc:
                counts[site][pc] += count
    rows = []
    for site, targets in sorted(counts.items()):
        pc = max(sorted(targets), key=targets.get)
        hits = targets[pc]
        if site >> 32 in entries and pc in entries and hits >= minimum and hits * 10 >= sum(targets.values()) * 9:
            # A hint only. tune checks the actual address before using it.
            rows.append([site >> 32, site & 0xffffffff, pc])
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("runs", nargs="+", type=Path)
    args = parser.parse_args()
    game = Path(__file__).resolve().parents[2] / "game"
    entries = {int(pc, 16) for lib in ("unity", "il2cpp") for pc in (game / f"heads-{lib}.txt").read_text().split()}
    rows = predictions(args.runs, entries)
    if not rows:
        parser.error("No frequently repeated targets")
    text = "[\n" + ",\n".join(json.dumps(row) for row in rows) + "\n]\n"
    args.out.write_bytes(text.encode("ascii"))
    print(len(rows), "guarded predictions")
