"""Summarize Switch presentation times, including frame pacing and stalls.

Examples:
    python switch/tools/frame_times.py debug.log --last 30
    python switch/tools/frame_times.py debug.log --from-present 3001 --to-present 6601
"""

from __future__ import annotations

import argparse
import math
from pathlib import Path


def windows(lines):
    for line in lines:
        if "[present] " not in line:
            continue
        fields = dict(item.split("=", 1) for item in line.split("[present] ", 1)[1].split() if "=" in item)
        try:
            row = {k: int(fields[k]) for k in ("n", "swaps", "over20")}
            row.update({k: float(fields[k]) for k in ("ms", "p50", "p95", "p99", "max")})
        except (KeyError, ValueError):
            continue  # possible partial last line while the game is running
        if not all(math.isfinite(v) and v >= 0 for v in row.values()):
            continue
        if row["ms"] > 0 and row["swaps"] > 0 and row["over20"] <= row["swaps"]:
            yield row


def summarize(samples):
    if not samples:
        raise ValueError("No complete [present] windows selected")
    for prev, curr in zip(samples, samples[1:]):
        if prev["n"] != curr["n"] - curr["swaps"]:
            raise ValueError("Present counts are discontinuous. Select a range from a single run.")
    swaps = sum(s["swaps"] for s in samples)
    seconds = sum(s["ms"] for s in samples) / 1000
    return {
        "start": samples[0]["n"] - samples[0]["swaps"],
        "end": samples[-1]["n"],
        "seconds": seconds,
        "swaps": swaps,
        "fps": swaps / seconds,
        "min_window_fps": min(s["swaps"] * 1000 / s["ms"] for s in samples),
        "max_window_p95": max(s["p95"] for s in samples),
        "max_window_p99": max(s["p99"] for s in samples),
        "max_ms": max(s["max"] for s in samples),
        "over20": sum(s["over20"] for s in samples),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--from-present", type=int, default=0, help="exclude windows starting earlier")
    parser.add_argument("--to-present", type=int, help="exclude windows ending later")
    parser.add_argument("--last", type=int, help="take the last N complete windows")
    args = parser.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as log:
        rows = [s for s in windows(log) if s["n"] - s["swaps"] >= args.from_present
                and (args.to_present is None or s["n"] <= args.to_present)]
    if args.last is not None:
        if not 1 <= args.last <= len(rows):
            parser.error(f"Requested {args.last} windows, found {len(rows)}")
        rows = rows[-args.last:]
    try:
        summary = summarize(rows)
    except ValueError as exc:
        parser.error(str(exc))
    print(("{swaps} intervals ({start} to {end}) in {seconds:.3f} s, "
           "{fps:.2f} FPS, slowest window {min_window_fps:.2f} FPS\n"
           "Worst window p95 {max_window_p95:.2f} ms, p99 {max_window_p99:.2f} ms, "
           "longest frame {max_ms:.2f} ms, {over20} intervals over 20 ms").format(**summary))


if __name__ == "__main__":
    main()
