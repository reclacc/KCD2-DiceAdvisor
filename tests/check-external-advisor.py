"""Exercise the external advisor with fixtures and an append-only journal."""
from datetime import datetime, timezone
import json
from pathlib import Path
import statistics
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "integration"))
from external_advisor import Stream, run

PID = 42


def utc():
    return datetime.now(timezone.utc).isoformat()


def row(event, **fields):
    return {"event": event, "pid": PID, "utc": utc(), **fields}


def fixture(version):
    return json.loads((ROOT / "tests/fixtures" / f"probe-1d-{version}-regression.json").read_text())["events"]


def ready_pair():
    rows = fixture("v6")
    first = next(x for x in rows if x["event"] == "dice_snapshot")
    diagnostic = next(x for x in rows if x["event"] == "dice_diagnostic_snapshot")
    return first, diagnostic


def parser_tests():
    for version in ("v5", "v6", "v7", "v8"):
        stream = Stream((PID, 0))
        stream.consume(row("load_begin"))
        stream.consume(row("load_game"))
        accepted = 0
        for event in fixture(version):
            stream.consume(row(**event))
            accepted += stream.candidate is not None
        assert bool(accepted) == (version == "v6")
    stream = Stream((PID, 0))
    first, diagnostic = ready_pair()
    for event in [row("load_begin"), row("load_game"), row("dice_session_start", session=1),
                  row(**first), row(**diagnostic)]:
        stream.consume(event)
    assert stream.candidate
    original = stream.candidate
    stream.consume(row(**{**diagnostic, "diagnostic_revision": 2}))
    assert stream.candidate is original
    for event in [row("load_game"), row(**diagnostic), None, row(**first)]:
        stream.consume(event)
        assert not stream.candidate


def append_test(exe, path):
    stop = threading.Event()
    emitted = []
    pid = [(PID, 0)]
    def emit(event):
        emitted.append(event)

    def serve():
        run(exe, path, emit, 2, process_provider=lambda: pid[0], stopped=stop.is_set)

    path.touch()
    thread = threading.Thread(target=serve)
    thread.start()

    def write(event):
        with path.open("ab") as file:
            file.write(json.dumps(event).encode() + b"\n")

    def wait_for(predicate):
        deadline = time.monotonic() + 4
        while not predicate() and time.monotonic() < deadline:
            time.sleep(0.005)
        assert predicate(), emitted[-5:]

    def ready():
        return [e for e in emitted if e["status"] == "ready"]

    first, diagnostic = ready_pair()
    try:
        # Split the opening line while the follower is running.
        header = json.dumps(row("load_begin")).encode()
        with path.open("ab") as file:
            file.write(header[:12])
            file.flush()
            time.sleep(0.05)
            file.write(header[12:] + b"\n")
        write(row("load_game"))
        write(row("dice_session_start", session=1))
        for rev in range(1, 21):
            frame = {**first, "revision": rev}
            frame["dice"] = [dict(d) for d in frame["dice"]]
            frame["dice"][0]["state"] = rev % 2
            write(row(**frame))
            write(row(**{**diagnostic, "base_revision": rev, "diagnostic_revision": rev}))
            time.sleep(0.018)
        wait_for(lambda: any(e["snapshot_key"][-1] == 20 for e in ready()))
        assert any(e.get("supersede_ack_ms") is not None for e in emitted)
        for label in ("rolling", "player_turn"):
            write(row(**{**first, "revision": 21 + (label == "player_turn"),
                         "ready_to_select": False, "phase": label, "active_player": 1}))
            write(row(**{**diagnostic, "base_revision": 21 + (label == "player_turn"),
                         "diagnostic_revision": 21 + (label == "player_turn")}))
        wait_for(lambda: emitted[-1]["status"] == "waiting")
        write(row("dice_session_end", session=1))
        write(row("load_game"))
        wait_for(lambda: emitted[-1]["reason"] == "load_game")
        other = path.with_suffix(".new")
        other.write_bytes(b"{broken}\n")
        other.replace(path)
        wait_for(lambda: emitted[-1]["reason"] == "invalid_jsonl")
        pid[0] = None
        wait_for(lambda: emitted[-1]["reason"] == "waiting_for_game")
        pid[0] = (43, 0)
        for item in [row("load_begin"), row("load_game"), row("dice_session_start", session=1),
                     row(**first), row(**diagnostic)]:
            write({**item, "pid": 43})
        wait_for(lambda: ready()[-1]["snapshot_key"][0] == 43)
        wait_for(lambda: emitted[-1]["reason"] == "observation_expired")
        # Publication order is checked against the most recent consumed key.
        latest = None
        for event in emitted:
            if event["status"] == "calculating":
                latest = event["snapshot_key"]
            elif event["status"] == "ready":
                assert event["snapshot_key"] == latest
            else:
                latest = None
        samples = [e["timings"] for e in ready()]
        print(json.dumps({"results": len(samples),
                          "host_start_ms": emitted[0]["host_start_ms"],
                          "max_ms": {k: max(x[k] for x in samples) for k in samples[0]},
                          "median_ms": {k: statistics.median(x[k] for x in samples) for k in samples[0]},
                          "compute_ms": [e["result"]["elapsed_ms"] for e in ready()],
                          "discarded": max(e["result"]["discarded"] for e in ready()),
                          "stop_to_discard_ms": [e["result"]["last_stop_to_discard_ms"] for e in ready()
                                                 if e["result"]["last_stop_to_discard_ms"] is not None],
                          "cancel_ack_ms": [e["cancel_ack_ms"] for e in emitted if "cancel_ack_ms" in e],
                          "supersede_ack_ms": [e["supersede_ack_ms"] for e in emitted
                                              if e.get("supersede_ack_ms") is not None]}))
    finally:
        stop.set()
        thread.join()


def paced_v8(exe, journal, path):
    from external_advisor import epoch
    pid = 11828
    stop = threading.Event()
    emitted = []
    rows = [json.loads(line) for line in journal.read_text(encoding="utf-8-sig").splitlines()]
    rows = [r for r in rows if r["pid"] == pid]
    initial = next(r for r in rows if r["event"] == "load_begin")
    load = next(r for r in rows if r["event"] == "load_game")
    kept = [initial, load, load, *(r for r in rows if r.get("session") == 2 and
            r["event"] in ("dice_session_start", "dice_snapshot", "dice_diagnostic_snapshot") and
            r.get("base_revision", r.get("revision", 0)) <= 16)]
    path.touch()
    thread = threading.Thread(target=lambda: run(exe, path, emitted.append, 8,
                              process_provider=lambda: (pid, 0), stopped=stop.is_set))
    thread.start()
    try:
        # Keep the actual time gaps around the selected last die, scoring and
        # restoration of the hot-dice pool. Fast-forward prerequired history.
        previous = None
        for r in kept:
            rev = r.get("base_revision", r.get("revision", 0))
            when = epoch(r["utc"])
            if rev >= 12 and previous is not None:
                time.sleep(when - previous)
            previous = when if rev >= 12 else None
            with path.open("ab") as file:
                file.write(json.dumps({**r, "utc": utc()}).encode() + b"\n")
        deadline = time.monotonic() + 4
        while not any(e["status"] == "ready" and e["snapshot_key"][-1] == 16 for e in emitted):
            assert time.monotonic() < deadline, emitted[-10:]
            time.sleep(0.01)
        assert any(e["status"] == "ready" and e["snapshot_key"][-1] == 12 and
                   e["result"]["recommendation"]["hot_dice"] for e in emitted)
        assert not any(e["status"] == "ready" and e["snapshot_key"][-1] in (14, 15) for e in emitted)
        print(json.dumps({"paced_v8": [{"revision": e["snapshot_key"][-1],
                 "compute_ms": e["result"]["elapsed_ms"], **e["timings"]}
                for e in emitted if e["status"] == "ready"]}))
    finally:
        stop.set()
        thread.join()


if __name__ == "__main__":
    parser_tests()
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
        host = Path(sys.argv[1]).resolve()
        append_test(host, Path(directory) / "probe.jsonl")
        if len(sys.argv) > 2:
            paced_v8(host, Path(sys.argv[2]), Path(directory) / "paced.jsonl")
