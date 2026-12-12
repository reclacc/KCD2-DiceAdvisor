"""Run identical cold/warm and changing-roll workloads on an arbitrary solver CLI."""
import argparse
import json
import math
from pathlib import Path
import runpy
import statistics
import time

here = Path(__file__).resolve().parent
suite = runpy.run_path(str(here / "solver-parity.py"))
invoke, payload, oracle = (suite[name] for name in ("invoke", "payload", "oracle"))
ordinary = oracle.ORDINARY
weighted, wagoner, shrinking, devil = (
    oracle.weights(name) for name in ("weighted", "wagoner", "shrinking", "devil")
)
SIDES = ((1, 5, 1, 5, 1, 5), (1, 2, 3, 5, 3, 6), (6, 6, 1, 4, 5, 6),
         (5, 1, 4, 3, 2, 5), (1, 1, 1, 5, 6, 6), (4, 1, 2, 5, 5, 6))


def summary(values):
    ordered = sorted(values)
    return {
        "median_ms": statistics.median(values),
        "p95_ms": ordered[math.ceil(0.95 * len(values)) - 1],
        "max_ms": ordered[-1],
        "n": len(values),
    }


def fixtures():
    one_c = json.loads((here / "fixtures/probe-1c-mixed-dice.json").read_text(encoding="utf-8"))
    candidates = [s for i, s in enumerate(one_c["snapshots"]) if i in (0, 5, 8, 17, 20)]
    one_d = json.loads((here / "fixtures/probe-1d-v5-regression.json").read_text(encoding="utf-8"))
    candidates += [
        e for e in one_d["events"]
        if e["event"] == "dice_snapshot" and (e["session"], e["revision"]) in ((1, 6), (1, 8), (4, 1))
    ]
    full = [tuple(d["side_weights"]) for d in sorted(candidates[0]["dice"], key=lambda d: d["id"])]
    requests = []
    for s in candidates:
        assert all(tuple(d["side_weights"]) == full[d["id"]] for d in s["dice"])
        remaining = [d for d in s["dice"] if d["state"] != 2]
        requests.append((s["scores"][0], s["scores"][1], s["turn_points"][0],
                         [d["face"] for d in remaining], [d["id"] for d in remaining]))
    return full, requests


def run(exe, repeats, selected):
    distinct = distinct_profiles()
    cases = [
        ("ordinary", [ordinary] * 6, {}, 0, (1, 2, 3, 5)),
        ("current", [wagoner, shrinking, *([ordinary] * 4)], {}, 0, (1, 2, 3, 5)),
        ("same-special", [weighted] * 3 + [ordinary] * 3, {}, 0, (1, 2, 3, 5)),
        ("three-special", [wagoner, shrinking, weighted, *([ordinary] * 3)], {}, 0, (1, 2, 3)),
        ("distinct", distinct, {}, 0, (1, 2)),
        ("joker", [devil, *distinct[1:]], {}, 0, (1, 2)),
        ("current-finish", [wagoner, shrinking, *([ordinary] * 4)], {"mode": 1}, 0, (1, 2, 3, 5)),
        ("fortune", [ordinary] * 6, {"badge": "fortune"}, 1, (1, 2)),
        ("might", [ordinary] * 6, {"badge": "might", "tier": 1}, 1, (1, 2)),
        ("warlord-finish", [wagoner, shrinking, *([ordinary] * 4)], {"badge": "warlord", "mode": 1},
         1, (1, 2, 3)),
    ]
    for name, full, modifiers, charges, depths in cases:
        if selected and name != selected:
            continue
        for depth in depths:
            faces = SIDES[0] if name != "joker" else (0, *SIDES[0][1:])
            if name == "ordinary":
                faces = (1, 5, 5, 5, 5, 5)
            extra = devil if name == "might" else ordinary
            params = dict(target=3000, rival=2300, **modifiers)
            ranks = [invoke(exe, "rank", [*payload(faces, range(6)), 0, charges, depth, 0, 3, 0],
                            full, extra, measure=True, **params) for _ in range(repeats)]
            # Keep expensive modes short, but still measure different rolls.
            seq_count = 3 if name in ("fortune", "distinct", "joker") else len(SIDES)
            rolls = list(SIDES[:seq_count])
            if name == "joker":
                rolls = [(0, *r[1:]) for r in rolls]
            requests = [(0, 2300, 0, r, range(6)) for r in rolls]
            seq = sequence(exe, full, extra, requests, charges, depth, params)
            record = {
                "case": name, "depth": depth, "rules": params, "charges": charges,
                "profiles": full, "extra": extra, "initial_faces": faces, "sequence_faces": rolls,
                "cold": summary([r["measurements"][0]["ms"] for r in ranks]),
                "repeat": summary([m["ms"] for r in ranks for m in r["measurements"][1:]]),
                "different_rolls": summary([m["ms"] for m in seq["sequence"]]),
                "peak_rss_rank_bytes": max(r.get("peak_rss_bytes", 0) for r in ranks),
                "peak_rss_sequence_bytes": seq.get("peak_rss_bytes"),
                "cold_stats": ranks[-1]["measurements"][0],
                "sequence_stats": [without_actions(m) for m in seq["sequence"]],
                "signature": [[a["kind"], a["ids"], a["value"]] for a in ranks[0]["actions"]],
            }
            print(json.dumps(record), flush=True)
    if not selected:
        run_fixtures(exe)


def run_fixtures(exe):
    full, requests = fixtures()
    for depth in (1, 2, 3, 5):
        seq = sequence(exe, full, ordinary, requests, 0, depth, dict(target=2000))
        print(json.dumps({"case": "runtime-fixtures", "depth": depth,
                          "rules": {"target": 2000, "mode": "race", "badge": "none"},
                          "fixture_context": "isolated math workload, including recorded Headstart score",
                          "profiles": full, "requests": requests,
                          "different_rolls": summary([m["ms"] for m in seq["sequence"]]),
                          "peak_rss_sequence_bytes": seq.get("peak_rss_bytes"),
                          "sequence_stats": [without_actions(m) for m in seq["sequence"]]}), flush=True)


def without_actions(measurement):
    return {k: v for k, v in measurement.items() if k != "actions"}


def sequence(exe, full, extra, requests, charges, depth, params):
    tokens = [len(requests)]
    for me, rival, turn, faces, slots in requests:
        tokens.extend((me, rival, turn, charges, depth, *payload(faces, slots)))
    return invoke(exe, "sequence", tokens, full, extra, measure=True, **params)


def distinct_profiles():
    return [oracle.weights(name) for name in
            ("weighted", "lucky", "wagoner", "shrinking", "aranka", "ordinary")]


def profile_baseline(exe):
    cases = (
        ("current", [wagoner, shrinking, *([ordinary] * 4)], 3, 0, "none"),
        ("distinct", distinct_profiles(), 2, 0, "none"),
        ("fortune", [ordinary] * 6, 2, 1, "fortune"),
    )
    for name, profiles, depth, charges, badge in cases:
        print(name, flush=True)
        result = invoke(exe, "rank", [*payload(SIDES[0], range(6)), 0, charges, depth, 0, 1, 0],
                        profiles, target=3000, rival=2300, badge=badge, profile=True)
        print(json.dumps(result["measurements"][0]), flush=True)


def cancellation(exe, repeats):
    series = []
    elapsed = []
    for _ in range(repeats):
        start = time.perf_counter()
        result = invoke(exe, "rank", [*payload(SIDES[0], range(6)), 0, 0, 5, 0, 1, 20],
                        distinct_profiles(), target=3000, measure=True)
        assert result["interrupted"] == "cancelled"
        series.append(result["reaction_ms"])
        elapsed.append((time.perf_counter() - start) * 1000)
    print(json.dumps({"reaction": summary(series), "process_wall": summary(elapsed)}))


def prepare_baseline_cli(destination):
    """Add the benchmark protocol to an extracted baseline without changing its solver."""
    cli = (here.parent / "solver/cli.cpp").read_text(encoding="utf-8")
    old = "            solver.setRecordedScores(player, opponent);"
    assert cli.count(old) == 1
    cli = cli.replace(old, """            if (rules.playerScore != player || rules.opponentScore != opponent) {
                rules.playerScore = player;
                rules.opponentScore = opponent;
                solver = Solver(full, extra, rules);
            }""")
    (destination / "cli.cpp").write_text(cli, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path, nargs="?")
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--only-fixtures", action="store_true")
    parser.add_argument("--case", choices=("ordinary", "current", "same-special", "three-special",
                                           "distinct", "joker", "current-finish", "fortune",
                                           "might", "warlord-finish"))
    parser.add_argument("--prepare-baseline-cli", type=Path)
    parser.add_argument("--profile-baseline", action="store_true")
    parser.add_argument("--cancellation", action="store_true")
    args = parser.parse_args()
    if args.prepare_baseline_cli:
        prepare_baseline_cli(args.prepare_baseline_cli)
        raise SystemExit(0)
    if not args.executable or args.repeats < 1:
        parser.error("executable and a positive repeat count are required")
    if args.profile_baseline:
        profile_baseline(str(args.executable.resolve()))
    elif args.cancellation:
        cancellation(str(args.executable.resolve()), args.repeats)
    elif args.only_fixtures:
        run_fixtures(str(args.executable.resolve()))
    else:
        run(str(args.executable.resolve()), args.repeats, args.case)
