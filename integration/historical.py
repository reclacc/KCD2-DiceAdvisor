"""Calculate mathematical results for recorded probe snapshots in a separate process."""
import argparse
import json
import math
from pathlib import Path
import signal
import subprocess
import time


MAX_LINE = 64 * 1024
ABSENT_SOURCES = {"empty_typed_badge_item", "player_badge_handle"}
ACTION = {0: "bust", 1: "bank", 2: "roll"}


def records(file, follow, stopped):
    while not stopped():
        offset = file.tell()
        line = file.readline(MAX_LINE + 1)
        if len(line) > MAX_LINE:
            raise ValueError(f"probe record exceeds {MAX_LINE} bytes at offset {offset}")
        if line.endswith(b"\n") or (line and not follow):
            try:
                yield json.loads(line.decode("utf-8-sig"))
            except (UnicodeError, json.JSONDecodeError):
                yield None  # Discard any unmatched base record after corrupt input.
        elif not follow:
            return
        else:
            file.seek(offset)
            time.sleep(0.1)


def supported(frame, badges):
    if (frame["phase"], frame["active_player"], frame["input_state"], frame["ready_to_select"]) != (
            "player_turn", 0, 5, True):
        return False
    if [b["player_index"] for b in badges] != [0, 1]:
        return False
    for badge in badges:
        equipped = badge["equipped"]
        if (equipped["status"] != "observed" or equipped["value"] is not False or
                equipped["source"] not in ABSENT_SOURCES):
            return False
    dice = frame["dice"]
    if not dice or [d["id"] for d in dice] != list(range(6)):
        return False
    for die in dice:
        weights = die["side_weights"]
        if (die["joker_side"] is not False or die["state"] not in (0, 1, 2) or
                not 1 <= die["face"] <= 6 or not weights or len(weights) != 6 or
                any(not math.isfinite(w) or w < 0 for w in weights) or sum(weights) <= 0):
            return False
    return (any(d["state"] != 2 for d in dice) and 0 < frame["target"] <= 100000
            and all(0 <= score < frame["target"] for score in frame["scores"])
            and all(0 <= points <= 1_000_000_000 for points in frame["turn_points"]))


def ready_records(rows, pid):
    launch, session, pending = None, None, None
    generation = revision = diagnostic = 0
    for event in rows:
        if not isinstance(event, dict):
            launch = session = pending = None
            continue
        if event.get("pid") != pid:
            continue
        kind = event.get("event", "")
        if kind == "load_begin":
            launch, session, pending = event["utc"], None, None
            generation = 0
        elif launch is None:
            continue
        elif kind == "load_game":
            generation += 1
            session = pending = None
        elif kind == "dice_session_start":
            session, pending, revision, diagnostic = event["session"], None, 0, 0
        elif kind == "dice_session_end" or "disabled" in kind:
            session = pending = None
        elif kind == "dice_snapshot" and session == event["session"]:
            pending = None
            if event["revision"] != revision + 1:
                session = None
                continue
            revision = event["revision"]
            pending = event
        elif kind == "dice_diagnostic_snapshot" and session == event["session"]:
            if event["diagnostic_revision"] != diagnostic + 1:
                session = pending = None
                continue
            diagnostic = event["diagnostic_revision"]
            if pending is None:
                continue
            if (event["base_revision"] != pending["revision"] or event["generation"] != generation or
                    event["utc"] < pending["utc"]):
                session = pending = None
                continue
            frame, pending = pending, None
            if supported(frame, event["badges"]):
                key = {"pid": pid, "launch_utc": launch, "generation": generation, "session": session,
                       "base_revision": frame["revision"], "diagnostic_revision": diagnostic,
                       "capture_utc": frame["utc"]}
                yield key, frame


def calculate(executable, key, frame, budget, cache_bytes=48 * 1024 * 1024):
    dice = frame["dice"]
    active = [d for d in dice if d["state"] != 2]
    turn = frame["turn_points"][0]
    tokens = ["rank_bounded", frame["target"], *frame["scores"], 0, 3, 0, 0, 0]
    for die in dice:
        tokens.extend((die["id"], 0, *die["side_weights"]))
    tokens.extend((6, 0, 1, 1, 1, 1, 1, 1))
    tokens.append(len(active))
    for die in active:
        tokens.extend((die["id"], die["face"]))
    tokens.extend((turn, 0, 3, budget, 1, 0, 450_000, cache_bytes))
    # Cancellation of the follower closes admission. The bounded active solver
    # process finishes normally; it does not share the game's console group.
    launch = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if hasattr(
        subprocess, "CREATE_NEW_PROCESS_GROUP") else {"start_new_session": True}
    proc = subprocess.run([str(executable)], input=" ".join(map(str, tokens)) + "\n",
                          capture_output=True, text=True, **launch)
    if proc.returncode not in (0, 2):
        raise RuntimeError(f"standalone solver failed with status {proc.returncode}: {proc.stderr.strip()}")
    result = json.loads(proc.stdout)
    event = {"event": "historical_dice_calculation", "snapshot_key": key, "scope": "historical_only",
             "currently_applicable": None, "native_action_available": None, "depth": 3,
             "metric": "race_utility", "status": "incomplete" if proc.returncode else "completed"}
    if proc.returncode:
        event["reason"] = result["interrupted"]
        return event
    choices = []
    for action in result["actions"][:4]:
        ids = action["ids"]
        choices.append({"action": ACTION[action["kind"]], "ids": ids, "faces": [dice[i]["face"] for i in ids],
                        "selection_points": action["points"] - turn if action["kind"] else None,
                        "turn_total": action["points"], "risk": action["bust"] if action["kind"] == 2 else None,
                        "race_utility": action["value"]})
    event["ranked_options"] = choices
    event["measurement"] = result["measurements"][0]
    return event


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("journal", type=Path)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--budget", type=int, default=10_000_000)
    parser.add_argument("--follow", action="store_true", help="wait for newly appended historical records")
    args = parser.parse_args()
    if args.pid <= 0 or not 1 <= args.budget < 2**64:
        parser.error("PID and budget must be positive and within range")
    cancelled = False

    def stop_run(*_):
        nonlocal cancelled
        cancelled = True

    signal.signal(signal.SIGINT, stop_run)
    with args.journal.open("rb") as file:
        for key, frame in ready_records(records(file, args.follow, lambda: cancelled), args.pid):
            event = calculate(args.executable.resolve(), key, frame, args.budget)
            if cancelled:
                break
            print(json.dumps(event, allow_nan=False), flush=True)


if __name__ == "__main__":
    main()
