"""Replay anonymized 1D data through the offline adapter and sample Windows peak RSS."""
import argparse
from collections import Counter
import ctypes
import json
import math
from pathlib import Path
import statistics
import subprocess
import sys


FIXTURES = Path(__file__).with_name("fixtures")


def plan(version):
    fixture = json.loads((FIXTURES / f"probe-1d-{version}-regression.json").read_text(encoding="utf-8"))
    lines, expected = [], []
    last = None
    rolling = False
    for event in fixture["events"]:
        kind = event["event"]
        if kind == "dice_session_start":
            lines += ["start", "roll"]
            last, rolling = None, False
        elif kind == "dice_session_end":
            lines.append("end")
        elif kind == "dice_snapshot":
            if event["phase"] == "rolling" and not rolling and last is not None:
                lines.append("roll")
            if event["phase"] in ("rolling", "player_turn"):
                rolling = event["phase"] == "rolling"
            last = event
        elif kind == "dice_diagnostic_snapshot":
            assert last and last["revision"] == event["base_revision"] and last["session"] == event["session"]
            ready = (last["phase"], last["active_player"], last["input_state"], last["ready_to_select"]) == (
                "player_turn", 0, 5, True) and last["dice"] is not None
            equipped = [b["equipped"]["value"] for b in event["badges"]]
            effects = 1 if equipped == [False, False] else 3 if all(x is not None for x in equipped) else 0
            status = 0 if not ready or effects == 0 else 1 if effects == 3 else 4
            cursor = event["hud"]["highlighted_die_id"]["value"]
            fields = ["state", int(ready), effects, last["target"] or 0, *last["scores"], last["turn_points"][0],
                      -1 if cursor is None else cursor]
            for i, d in enumerate(last["dice"] or [None] * 6):
                fields.extend((d["id"], d["state"], d["face"], 0, *d["side_weights"])
                              if d is not None else (i, 0, 0, *([0] * 7)))
            lines.append(" ".join(map(str, fields)))
            expected.append((status, event["session"], event["base_revision"]))
    return lines, expected


def measure_peak(process):
    if sys.platform != "win32":
        return None

    class Memory(ctypes.Structure):
        _fields_ = [("size", ctypes.c_uint32), ("faults", ctypes.c_uint32)] + [
            (key, ctypes.c_size_t) for key in
            ("peak_rss", "rss", "peak_paged", "paged", "peak_nonpaged", "nonpaged", "commit", "peak_commit")]
    memory = Memory()
    memory.size = ctypes.sizeof(memory)
    read = ctypes.WinDLL("psapi").GetProcessMemoryInfo
    read.argtypes = [ctypes.c_void_p, ctypes.POINTER(Memory), ctypes.c_uint32]
    if not read(int(process._handle), ctypes.byref(memory), memory.size):
        raise ctypes.WinError()
    return memory.peak_rss


def run(executable, rounds, jsonl):
    v5, labels5 = plan("v5")
    v6, labels6 = plan("v6")
    script = ("\n".join([*v5, "load", *v6, "load"]) + "\n") * rounds
    labels = [*labels5, *labels6] * rounds
    with subprocess.Popen([str(executable), "--jsonl" if jsonl else "--replay"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, text=True) as process:
        stdout, stderr = process.communicate(script, timeout=300)
        assert process.returncode == 0, stderr
        peak = measure_peak(process)
    if jsonl:
        events = [json.loads(row) for row in stdout.splitlines()]
        by_kind = Counter(e["event"] for e in events)
        assert all(by_kind[name] for name in ("solver_request", "solver_result", "solver_incomplete", "solver_unsupported"))
        requests = {tuple(e["key"].values()) for e in events if e["event"] == "solver_request"}
        for event in events:
            if event["event"] == "solver_result":
                assert tuple(event["key"].values()) in requests
                assert event["metric"] == "race_utility" and event["depth"] == 3
                assert len(event["alternatives"]) <= 3
                assert all(a["native_action_available"] is None
                           for a in [event["recommendation"], *event["alternatives"]])
        assert sum(by_kind.values()) == len({(e["event"], tuple(e["key"].values())) for e in events})
        print(stdout, end="")
        return
    observed = [row.split() for row in stdout.splitlines()]
    assert len(labels) == len(observed)
    last = None
    timings = []
    for label, row in zip(labels, observed, strict=True):
        status, game, roll, math_revision, cursor = map(int, row[:5])
        elapsed = float(row[5])
        queued, entries, _, estimated_bytes = map(int, row[6:])
        assert status == label[0], (row, label)
        assert entries <= 450_000 and estimated_bytes <= 48 * 1024 * 1024
        identity = game, roll, math_revision
        if status == 4 and (last is None or identity != last[:3]):
            timings.append(elapsed)
        if last and identity == last[:3] and cursor != last[3]:
            assert queued == last[4], "cursor-only recalculation"
        last = (*identity, cursor, queued)
    timings.sort()
    print(json.dumps({"rounds": rounds, "snapshots": len(labels),
                      "status_counts": Counter(int(row[0]) for row in observed),
                      "calculations": int(observed[-1][6]),
                      "latency_median_ms": statistics.median(timings),
                      "latency_p95_ms": timings[math.ceil(0.95 * len(timings)) - 1],
                      "latency_max_ms": timings[-1],
                      "max_cache_entries": max(int(row[7]) for row in observed),
                      "max_cache_hits": max(int(row[8]) for row in observed),
                      "max_estimated_cache_bytes": max(int(row[9]) for row in observed),
                      "peak_rss_bytes": peak}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--rounds", default=1, type=int)
    parser.add_argument("--jsonl", action="store_true")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    run(args.executable.resolve(), args.rounds, args.jsonl)
