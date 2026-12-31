"""Summarize one or more Windows REINCOMP_PROFILE_SCRIPTS runs as CSV."""
import argparse
from bisect import bisect_right
from collections import defaultdict
import csv
import json
from pathlib import Path
import sys


def rows(path, width):
    with path.open() as source:
        for line in source:
            # A forced QA shutdown can leave a partial final buffer.
            if line.startswith("#") or not line.endswith("\n"):
                continue
            fields = line.split()
            if len(fields) != width:
                raise ValueError(f"Malformed row in {path}: {line}")
            yield fields


def summarize(folder):
    trace = folder / "script-lookup.tsv"
    with trace.open() as source:
        mode = next(source).split()[1]
    if mode not in {"cache=0", "cache=1"}:
        raise ValueError(f"Invalid script lookup header in {trace}")
    calls = [(float(t), float(ms), int(hit), int(found))
             for t, ms, hit, found in rows(trace, 4)]
    if not calls:
        raise ValueError(f"No complete calls in {trace}")
    frames = folder / "frame-cpu.tsv"
    times = [float(row[1]) for row in rows(frames, 8)] if frames.exists() else []
    markers = folder / "run.json"
    phases = {"recorded": (-float("inf"), float("inf"))}
    if markers.exists():
        m = json.loads(markers.read_text())
        if max(t for t, *_ in calls) < m["result_done"]:
            raise ValueError(f"Trace ends before result_done in {folder}")
        phases = {"run": (m["launch"], m["result_done"]),
                  "loading": (m["start_quest"], m["start_wave"]),
                  "wave": (m["start_wave"], m["finish_wave"])}
    for phase, (start, end) in phases.items():
        samples = [(t, ms, hit, found) for t, ms, hit, found in calls if start <= t < end]
        if not samples:
            raise ValueError(f"No samples in {folder}, {phase}")
        per_frame = defaultdict(float)
        for t, ms, _, _ in samples:
            frame = bisect_right(times, t)
            if 0 < frame < len(times):
                per_frame[frame] += ms
        yield dict(run=folder.name, cache=int(mode[-1]), phase=phase, calls=len(samples),
                   hits=sum(hit for _, _, hit, _ in samples),
                   found=sum(found for _, _, _, found in samples),
                   lookup_ms=round(sum(ms for _, ms, _, _ in samples), 3),
                   busiest_frame_ms=round(max(per_frame.values()), 3) if per_frame else "")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    results = [row for folder in parser.parse_args().folders for row in summarize(folder)]
    writer = csv.DictWriter(sys.stdout, results[0], lineterminator="\n")
    writer.writeheader()
    writer.writerows(results)
