"""Read-only external console advisor for the v8 JSONL transport."""
import argparse
import ctypes
from ctypes import wintypes as w
from datetime import datetime
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from historical import MAX_LINE, supported


def epoch(value):
    return datetime.fromisoformat(value.replace("Z", "+00:00")).timestamp()


def running_game():
    class Entry(ctypes.Structure):
        _fields_ = [("size", w.DWORD), ("usage", w.DWORD), ("pid", w.DWORD),
                    ("heap", ctypes.c_size_t), ("module", w.DWORD), ("threads", w.DWORD),
                    ("parent", w.DWORD), ("priority", w.LONG), ("flags", w.DWORD),
                    ("name", w.WCHAR * 260)]

    api = ctypes.WinDLL("kernel32", use_last_error=True)
    signatures = {
        "CreateToolhelp32Snapshot": (w.HANDLE, (w.DWORD, w.DWORD)),
        "Process32FirstW": (w.BOOL, (w.HANDLE, ctypes.POINTER(Entry))),
        "Process32NextW": (w.BOOL, (w.HANDLE, ctypes.POINTER(Entry))),
        "OpenProcess": (w.HANDLE, (w.DWORD, w.BOOL, w.DWORD)),
        "GetProcessTimes": (w.BOOL, (w.HANDLE,) + (ctypes.POINTER(w.FILETIME),) * 4),
        "CloseHandle": (w.BOOL, (w.HANDLE,)),
    }
    for name, (result, args) in signatures.items():
        fn = getattr(api, name)
        fn.restype, fn.argtypes = result, args
    handle = api.CreateToolhelp32Snapshot(2, 0)
    if handle == ctypes.c_void_p(-1).value:
        return None
    games = []
    try:
        entry = Entry()
        entry.size = ctypes.sizeof(entry)
        more = api.Process32FirstW(handle, ctypes.byref(entry))
        while more:
            if entry.name.lower() == "kingdomcome.exe":
                process = api.OpenProcess(0x1000, False, entry.pid)
                if process:
                    try:
                        times = [w.FILETIME() for _ in range(4)]
                        if api.GetProcessTimes(process, *(ctypes.byref(t) for t in times)):
                            birth = times[0].dwHighDateTime << 32 | times[0].dwLowDateTime
                            if not times[1].dwHighDateTime and not times[1].dwLowDateTime:
                                games.append((entry.pid, birth / 10_000_000 - 11644473600))
                    finally:
                        api.CloseHandle(process)
            more = api.Process32NextW(handle, ctypes.byref(entry))
    finally:
        api.CloseHandle(handle)
    return games[0] if len(games) == 1 else None


class Tail:
    def __init__(self, path):
        self.path = path
        self.close()

    def close(self):
        self.identity = None
        self.offset = 0
        self.anchor = b""

    def batch(self):
        # Release the handle between polls so Windows can rotate the journal.
        with self.path.open("rb") as file:
            stat = os.fstat(file.fileno())
            identity = (stat.st_dev, stat.st_ino)
            reset = identity != self.identity or stat.st_size < self.offset
            if not reset:
                file.seek(self.offset - len(self.anchor))
                reset = file.read(len(self.anchor)) != self.anchor
            if reset:
                self.close()
                self.identity = identity
            file.seek(self.offset)
            rows = []
            for _ in range(512):
                raw = file.readline(MAX_LINE + 1)
                if len(raw) > MAX_LINE:
                    self.close()
                    raise ValueError(f"oversized JSONL row at {file.tell() - len(raw)}")
                if not raw.endswith(b"\n"):
                    break
                self.offset = file.tell()
                self.anchor = raw[-96:]
                try:
                    rows.append(json.loads(raw.decode("utf-8-sig")))
                except (UnicodeError, json.JSONDecodeError):
                    rows.append(None)
            return reset, rows, bool(raw)


class Stream:
    def __init__(self, process):
        self.process = process
        self.launch = self.session = self.frame = self.candidate = None
        self.generation = self.revision = self.diag = self.last_session = 0
        self.game = 0
        self.reason = "waiting_for_snapshot"

    def revoke(self, reason):
        self.candidate = None
        self.reason = reason

    def consume(self, row):
        if not isinstance(row, dict):
            self.session = self.frame = None
            self.revoke("invalid_jsonl")
            return
        if row.get("pid") != self.process[0]:
            return
        try:
            self.consume_row(row)
        except (KeyError, ValueError, TypeError, IndexError, OverflowError):
            self.session = self.frame = None
            self.revoke("invalid_record")

    def consume_row(self, row):
        kind = row["event"]
        if kind == "load_begin":
            self.launch = row["utc"] if epoch(row["utc"]) >= self.process[1] - 0.001 else None
            self.generation = self.last_session = 0
            self.session = self.frame = None
            self.game += 1
            self.revoke("new_launch")
        elif self.launch is None:
            return
        elif (kind in ("load_game", "dice_session_end", "dice_monitor_enqueue_failed",
                       "dice_transition_source_unavailable") or "disabled" in kind):
            self.generation += kind == "load_game"
            self.game += 1
            self.session = self.frame = None
            self.revoke(kind)
        elif kind == "dice_hook_thread" and row.get("reason") in {
            "overlap_or_invalidation_before_copy", "overlap_or_invalidation_during_copy",
            "copy_not_stable", "invalid_active_layout",
        }:
            self.frame = None
            self.revoke("observation_unstable")
        elif kind == "dice_session_start":
            if row["session"] <= self.last_session:
                self.session = self.frame = None
                self.revoke("session_order_error")
                return
            self.last_session = row["session"]
            self.session, self.frame = row["session"], None
            self.revision = self.diag = 0
            self.game += 1
            self.revoke("new_session")
        elif kind == "dice_snapshot" and self.session is not None:
            self.revoke("waiting_for_diagnostic")
            if row["session"] != self.session or row["revision"] != self.revision + 1:
                self.session = self.frame = None
                self.revoke("base_revision_gap")
            else:
                self.revision += 1
                self.frame = row
                self.frame_read_at = time.time()
        elif kind == "dice_diagnostic_snapshot" and self.session is not None:
            if (self.frame is None or row["session"] != self.session or
                    row["base_revision"] != self.revision or row["diagnostic_revision"] != self.diag + 1 or
                    row["generation"] != self.generation or row["utc"] < self.frame["utc"]):
                self.session = self.frame = None
                self.revoke("diagnostic_revision_gap")
                return
            self.diag += 1

            if not self.frame.get("ready_to_select"):
                self.revoke("waiting_for_ready_turn")
            elif not supported(self.frame, row["badges"]):
                self.revoke("unsupported_snapshot")
            elif self.candidate is None:
                key = (self.process[0], self.launch, self.generation, self.session, self.revision)
                self.candidate = key, self.frame, self.frame_read_at, time.time()


class Host:
    def __init__(self, exe):
        start = time.perf_counter()
        self.proc = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     encoding="ascii", text=True,
                                     creationflags=getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))
        if self.proc.stdout.readline().strip() != "{}":
            raise RuntimeError("standalone host failed to initialize")
        self.start_ms = (time.perf_counter() - start) * 1000

    def ask(self, fields):
        self.proc.stdin.write(" ".join(map(str, fields)) + "\n")
        self.proc.stdin.flush()
        return json.loads(self.proc.stdout.readline())

    def close(self):
        self.proc.stdin.close()
        self.proc.wait()  # EOF triggers cooperative stop and join outside the game.
        self.proc.stdout.close()


class Advisor:
    def __init__(self, host, emit, ttl):
        self.host, self.emit, self.ttl = host, emit, ttl
        self.key = self.revision = self.reason = None
        self.game = 0

    def status(self, name, reason, **fields):
        marker = name, reason
        if marker != self.reason or fields:
            self.reason = marker
            self.emit({"status": name, "scope": "latest_observed", "currently_applicable": None,
                       "reason": reason, **fields})

    def clear(self, reason, drop_cache=False):
        had_calculation = self.revision is not None
        if self.key is not None or drop_cache:
            start = time.perf_counter()
            self.host.ask(("clear", 0 if drop_cache else self.game))
            self.cancel_ms = (time.perf_counter() - start) * 1000
        self.key = self.revision = None
        self.status("unsupported" if reason == "unsupported_snapshot" else "waiting", reason,
                    **({"cancel_ack_ms": self.cancel_ms} if had_calculation else {}))

    def sync(self, stream, game):
        candidate = stream.candidate
        if not candidate:
            self.clear(stream.reason, game != self.game)
            self.game = game
            return
        key, frame, read_at, diagnostic_at = candidate
        if not -0.1 <= time.time() - epoch(frame["utc"]) <= self.ttl:
            self.clear("observation_expired")
            return
        if self.key == key:
            return
        start = time.perf_counter()
        fields = ["submit", game, frame["target"], *frame["scores"], frame["turn_points"][0]]
        for d in frame["dice"]:
            fields.extend((d["id"], d["face"], d["state"], 0, *d["side_weights"]))
        prepared = time.perf_counter()
        self.game = game
        replacing = self.revision is not None
        self.revision = self.host.ask(fields)["revision"]
        self.submitted = prepared
        self.timings = {"base_read_ms": (read_at - epoch(frame["utc"])) * 1000,
                        "pair_read_ms": (diagnostic_at - read_at) * 1000,
                        "prepare_ms": (prepared - start) * 1000,
                        "submit_ack_ms": (time.perf_counter() - prepared) * 1000}
        self.key = key
        self.status("calculating", "snapshot_received", snapshot_key=key,
                    supersede_ack_ms=self.timings["submit_ack_ms"] if replacing else None)

    def poll(self):
        return self.host.ask(("poll",)) if self.revision is not None else {}

    def publish(self, event, stream):
        if (not event or self.revision is None or not stream.candidate or
                event["key"]["math_revision"] != self.revision or stream.candidate[0] != self.key):
            return
        epoch_capture = epoch(stream.candidate[1]["utc"])
        if time.time() - epoch_capture > self.ttl:
            self.clear("observation_expired")
            return
        self.revision = None
        result = {k: v for k, v in event.items() if k != "key"}
        self.status("ready" if event["event"] == "solver_result" else "unsupported", event["reason"],
                    snapshot_key=self.key, capture_utc=stream.candidate[1]["utc"], freshness_limit_s=self.ttl, result=result,
                    timings={**self.timings, "end_to_end_ms": (time.time() - epoch_capture) * 1000,
                             "return_overhead_ms": max(0, (time.perf_counter() - self.submitted) * 1000 - event["elapsed_ms"])})


def run(executable, path, emit, ttl, process_provider=running_game, stopped=lambda: False, tick=0.01):
    host = Host(executable)
    emit({"status": "waiting", "scope": "latest_observed", "currently_applicable": None,
          "reason": "host_started", "host_start_ms": host.start_ms})
    tail = Tail(path)
    process = stream = None
    check_process = 0
    generation = 0
    advisor = Advisor(host, emit, ttl)

    def ingest():
        nonlocal stream, generation
        try:
            reset, rows, backlog = tail.batch()
        except (OSError, ValueError):
            advisor.clear("journal_unavailable_or_invalid", stream is not None)
            tail.close()
            stream = None
            return False
        if reset or stream is None:
            advisor.clear("journal_reset", True)
            stream = Stream(process)
            generation += 1
        for row in rows:
            stream.consume(row)
        if backlog:
            advisor.clear("catching_up")
            return False
        advisor.sync(stream, generation * 10**9 + stream.game)
        return True

    try:
        while not stopped():
            if time.monotonic() >= check_process:
                actual = process_provider()
                check_process = time.monotonic() + 0.2
                if actual != process:
                    advisor.clear("process_changed", True)
                    tail.close()
                    process, stream = actual, None
            if process and ingest():
                event = advisor.poll()
                if event and ingest():
                    advisor.publish(event, stream)
            elif not process:
                advisor.clear("waiting_for_game")
            time.sleep(tick)
    finally:
        advisor.status("waiting", "advisor_stopped")
        tail.close()
        host.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    root = Path(__file__).resolve().parents[1]
    parser.add_argument("--host", type=Path, default=root / "build/external-advisor/Release/dice_advisor_host.exe")
    parser.add_argument("--journal", type=Path)
    parser.add_argument("--ttl", type=float, default=8)
    parser.add_argument("--jsonl", action="store_true")
    args = parser.parse_args()
    if not 0 < args.ttl <= 60:
        parser.error("--ttl must be between 0 and 60 seconds")
    journal = args.journal
    if journal is None:
        game = Path(json.loads((root / "local.json").read_text(encoding="utf-8-sig"))["gameRoot"])
        journal = game / "Mods/kcd2_dice_advisor/KCSE/Plugins/kcd2_dice_advisor.jsonl"

    def emit(event):
        if args.jsonl:
            print(json.dumps(event), flush=True)
            return
        action = event.get("result", {}).get("recommendation")
        text = f'{event["status"]}: {event["reason"]}'
        if action:
            dice = ", ".join(f'{d["id"]}={d["face"]}' for d in action["dice"])
            risk = action["bust_probability"]
            risk_text = "" if risk is None else f", bust {risk:.1%}"
            text = (f'Latest observed only | {action["action"]} [{dice}], '
                    f'+{action["combination_points"]} points{risk_text}')
        if sys.stdout.isatty():
            sys.stdout.write("\r" + text.ljust(110))
            sys.stdout.flush()
        else:
            print(text, flush=True)

    try:
        run(args.host.resolve(), journal, emit, args.ttl)
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
