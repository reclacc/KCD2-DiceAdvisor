"""Exercise the process-external probe follower on accepted and incomplete evidence."""
import argparse
from copy import deepcopy
import io
import json
from pathlib import Path
import runpy
from unittest.mock import patch

ROOT = Path(__file__).parent
HISTORY = runpy.run_path(str(ROOT.parent / "integration/historical.py"))
RUN = {"pid": 42, "utc": "fixture"}
LAUNCH = {**RUN, "event": "load_begin"}
LOAD = {**RUN, "event": "load_game"}


def source(version):
    fixture = json.loads((ROOT / "fixtures" / f"probe-1d-{version}-regression.json").read_text(encoding="utf-8"))
    return [LAUNCH, LOAD, *({**RUN, **row} for row in fixture["events"])]


def paired(rows):
    return list(HISTORY["ready_records"](rows, RUN["pid"]))


def check_follow():
    stream = io.BytesIO(b'{"event":')
    stopped = False

    def append_line(_):
        nonlocal stopped
        if stream.getbuffer().nbytes == len(b'{"event":'):
            position = stream.tell()
            stream.seek(0, 2)
            stream.write(b'"load_begin"}\n')
            stream.seek(position)
        else:
            stopped = True

    with patch.object(HISTORY["time"], "sleep", append_line):
        assert list(HISTORY["records"](stream, True, lambda: stopped)) == [{"event": "load_begin"}]
    try:
        list(HISTORY["records"](io.BytesIO(b"x" * (64 * 1024 + 1)), False, lambda: False))
    except ValueError:
        pass
    else:
        raise AssertionError("unbounded record accepted")


def check(executable, logs):
    check_follow()
    assert paired(source("v5")) == []  # unknown or equipped
    v6 = source("v6")
    eligible = paired(v6)
    assert eligible and {key["session"] for key, _ in eligible} == {1, 3}
    assert len({(key["session"], key["base_revision"]) for key, _ in eligible}) == len(eligible)
    # v7/v8 compact fixtures omit live badge evidence. Matching dice alone must
    # never create authority to calculate a no-badge result.
    assert paired(source("v7")) == []
    assert paired(source("v8")) == []
    prefix = v6[:5]
    assert prefix[-2]["event"] == "dice_snapshot" and prefix[-1]["event"] == "dice_diagnostic_snapshot"
    assert len(paired(prefix)) == 1
    for disruption in (
        LOAD, {**RUN, "event": "dice_session_end", "session": 1}, None,
    ):
        assert paired([*prefix[:-1], disruption, prefix[-1]]) == []
    stale = deepcopy(prefix)
    stale[-1]["generation"] = 2
    assert paired(stale) == []
    misplaced = deepcopy(prefix)
    misplaced[-1]["pid"] = 43
    assert paired(misplaced) == []

    key, frame = eligible[0]
    completed = HISTORY["calculate"](executable, key, frame, 10_000_000)
    assert completed["snapshot_key"] == key and completed["status"] == "completed"
    assert completed["currently_applicable"] is None and completed["native_action_available"] is None
    limited = HISTORY["calculate"](executable, key, frame, 1)
    assert limited["status"] == "incomplete" and "ranked_options" not in limited

    capped = HISTORY["calculate"](executable, key, frame, 10_000_000, cache_bytes=1024)
    assert capped["reason"] == "cache_limit" and "ranked_options" not in capped

    if logs:
        with logs.open("rb") as file:
            actual = list(HISTORY["ready_records"](HISTORY["records"](file, False, lambda: False), 11828))
        assert len(actual) == 23
        winning = [key["base_revision"] for key, _ in actual if key["session"] == 2]
        assert all(revision in winning for revision in (1, 8, 12, 16))
    print("Historical replay v5-v8, PID/generation/session matches, cancellation boundaries and budget passed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--v8-log", type=Path)
    args = parser.parse_args()
    check(args.executable.resolve(), args.v8_log)
