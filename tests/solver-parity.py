import argparse
import ctypes
import functools
import itertools
import json
import math
from pathlib import Path
import random
import re
import subprocess
import sys
import time

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import kcd2_dice as oracle

ORDINARY = oracle.ORDINARY
BADGES = (
    "none", "fortune", "wedding", "swap", "transmute", "resurrection", "might", "bird-king",
    "doppelganger", "warlord", "emperor", "tyche", "cut", "gallows", "eye", "headstart", "defence",
)
IDS = (31, 11, 72, 16, 95, 4, 701)
TOLERANCE = 1e-10
FIXTURES = ROOT / "tests" / "fixtures"


def invoke(exe, operation, body, full=(ORDINARY,) * 6, extra=ORDINARY, *, target=1500,
           me=0, rival=0, badge="none", tier=3, special=0, mode=0, cancelled=False, measure=False, profile=False):
    profiles = [tuple(w) if len(w) == 7 else (0, *w) for w in (*full, extra)]
    tokens = [operation, target, me, rival, BADGES.index(badge), tier, special, mode, int(cancelled)]
    for number, profile in zip(IDS, profiles):
        tokens.extend((number, *profile))
    tokens.extend(body)
    command = " ".join(map(str, tokens)) + "\n"
    if not measure:
        process = subprocess.run([exe], input=command, text=True, capture_output=True, timeout=180)
        assert process.returncode in (0, 2), process.stderr
        if profile:
            print(process.stderr, end="", file=sys.stderr)
        return json.loads(process.stdout)
    with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, text=True) as process:
        stdout, stderr = process.communicate(command, timeout=180)
        assert process.returncode in (0, 2), stderr
        result = json.loads(stdout)
        if isinstance(result, list):
            result = {"sequence": result}
        if sys.platform == "win32":
            class Counters(ctypes.Structure):
                _fields_ = [("size", ctypes.c_uint32), ("faults", ctypes.c_uint32)] + [
                    (name, ctypes.c_size_t) for name in
                    ("peak_rss", "rss", "peak_paged", "paged", "peak_nonpaged", "nonpaged",
                     "commit", "peak_commit")
                ]
            counters = Counters()
            counters.size = ctypes.sizeof(counters)
            get_memory = ctypes.WinDLL("psapi").GetProcessMemoryInfo
            get_memory.argtypes = [ctypes.c_void_p, ctypes.POINTER(Counters), ctypes.c_uint32]
            if get_memory(int(process._handle), ctypes.byref(counters), counters.size):
                result["peak_rss_bytes"] = counters.peak_rss
                result["peak_commit_bytes"] = counters.peak_commit
        return result


def same(a, b):
    if a is None or b is None:
        assert a is b, (a, b)
    else:
        assert math.isclose(a, b, rel_tol=0, abs_tol=TOLERANCE), (a, b)


def action_key(action, roll_ids):
    label = action.label
    if label == "Потеря хода":
        return 0, ()
    if "Resurrection" in label:
        return 7, ()
    if label.startswith("Превратить"):
        match = re.fullmatch(r"Превратить кость (\d+) в (\d+)", label)
        return 8, (roll_ids[int(match[1]) - 1],)
    inside = re.search(r"\[(.*?)\]", label)[1]
    ids = tuple(roll_ids[int(item.split("=")[0]) - 1] for item in inside.split(", "))
    if label.startswith("Применить"):
        return 9, ids
    if "Warlord" in label:
        return 3, ids
    if "удвоить" in label:
        return (5 if "бросить" in label else 4), ids
    if "добавить" in label:
        return 6, ids
    return (2 if "бросить" in label else 1), ids


def expected_action_details(action, kind, reference, roll, positions, turn):
    label = action.label
    if kind == 0:
        return 0, 0, False, None
    if kind == 8:
        return None, 0, False, int(label.rsplit(" ", 1)[-1])
    if kind == 9:
        return None, len(positions), False, None
    if kind == 7:
        return turn, len(roll), False, None
    if kind in (1, 3, 4):
        return int(re.search(r"записать (\d+)", label)[1]), 0, False, None
    points = reference.score(tuple(sorted(roll[index][1] for index in positions)))
    return (turn + points * (2 if kind == 5 else 1),
            int(re.search(r"бросить (\d+)", label)[1]), len(positions) == len(roll), None)


def payload(faces, slots):
    return [len(faces), *itertools.chain.from_iterable((IDS[i], f) for i, f in zip(slots, faces))]


def case(exe, faces, *, slots=None, full=(ORDINARY,) * 6, extra=ORDINARY,
         turn=0, charges=0, depth=1, **rules):
    slots = list(range(len(faces))) if slots is None else slots
    values = tuple(tuple(w) if len(w) == 7 else (0, *w) for w in (*full, extra))
    roll = tuple((values[i], f) for i, f in zip(slots, faces))
    ids = tuple(IDS[i] for i in slots)
    chosen = "none" if rules.get("cancelled") else rules.get("badge", "none")
    tiers = {"cut": 1, "gallows": 2, "eye": 3, "emperor": 3, "tyche": 3, "bird-king": 2, "wedding": 3}
    target = rules.get("target", 1500)
    reference = oracle.Solver(values[:6], target - rules.get("me", 0), target - rules.get("rival", 0),
                              chosen, tiers.get(chosen, rules.get("tier", 3)), rules.get("special"),
                              values[6], "finish" if rules.get("mode") else "race")
    body = payload(faces, slots)
    if charges == -1:
        if chosen in ("resurrection", "might", "doppelganger"):
            actual_charges = reference.tier
        elif chosen == "bird-king":
            actual_charges = 2
        else:
            actual_charges = int(chosen in ("fortune", "swap", "wedding", "transmute", "warlord"))
    else:
        actual_charges = charges
    actual_depth = (2 if actual_charges else 5) if depth == -1 else depth
    expected_holds = [
        [points, [ids[i] for i in keep], [list(w) for w in left]]
        for left, points, keep in reference.holds(roll)
    ]
    assert invoke(exe, "holds", body, full, extra, **rules) == expected_holds
    actions = invoke(exe, "rank", [*body, turn, charges, depth, 0, 2, 0], full, extra, **rules)
    assert len(actions["measurements"]) == 2
    expected = sorted(reference.actions(roll, turn, actual_charges, actual_depth),
                      key=lambda action: action.value, reverse=True)
    actual = actions["actions"]
    assert len(actual) == len(expected)
    # Match the entire set and its numeric comparisons, not only the best action.
    keys = [(a["kind"], tuple(a["ids"])) for a in actual]
    expected_keys = [action_key(a, ids) for a in expected]
    assert len(set(keys)) == len(keys) and set(keys) == set(expected_keys), (keys, expected_keys)
    lookup = dict(zip(expected_keys, expected))
    for action, key in zip(actual, keys):
        target_action = lookup[key]
        same(action["value"], target_action.value)
        same(action["bust"], target_action.bust)
        detail = expected_action_details(target_action, key[0], reference, roll,
                                         [ids.index(i) for i in key[1]], turn)
        assert (action["points"], action["next"], action["hot"], action["replacement"]) == detail
    assert keys[0] in {key for key, a in lookup.items() if expected[0].value - a.value <= TOLERANCE}
    for actual_row, expected_row in zip(actual, expected):
        same(actual_row["value"], expected_row.value)
    # For exact equal numeric values, stable sorting must preserve generation order.
    emitted = list(reference.actions(roll, turn, actual_charges, actual_depth))
    order = {action_key(a, ids): i for i, a in enumerate(emitted)}
    for index in range(1, len(actual)):
        if actual[index]["value"] == actual[index - 1]["value"] and lookup[keys[index]].value == lookup[keys[index - 1]].value:
            assert order[keys[index - 1]] < order[keys[index]]
    for cached in (reference.score, reference.holds, reference.outcomes, reference.bust, reference.future, reference.value):
        cached.cache_clear()


def fixtures(exe):
    mixed = json.loads((FIXTURES / "probe-1c-mixed-dice.json").read_text(encoding="utf-8"))
    for name in ("mixed_initial_roll", "non_scoring_single_six_selected", "partial_reroll_ready",
                 "straight_selected", "hot_dice_ready"):
        snapshot = mixed["snapshots"][mixed["cases_zero_based"][name]]
        all_dice = sorted(snapshot["dice"], key=lambda d: d["id"])
        active = [d for d in all_dice if d["state"] != 2]
        case(exe, [d["face"] for d in active], slots=[d["id"] for d in active],
             full=[d["side_weights"] for d in all_dice], turn=snapshot["turn_points"][0],
             target=snapshot["target"], depth=1)
    badge = json.loads((FIXTURES / "probe-1d-v5-regression.json").read_text(encoding="utf-8"))
    snaps = [e for e in badge["events"] if e["event"] == "dice_snapshot"]
    for s, revision in ((1, 6), (1, 8), (4, 1)):
        snapshot = next(e for e in snaps if e["session"] == s and e["revision"] == revision)
        all_dice = sorted(snapshot["dice"], key=lambda d: d["id"])
        active = [d for d in all_dice if d["state"] != 2]
        case(exe, [d["face"] for d in active], slots=[d["id"] for d in active],
             full=[d["side_weights"] for d in all_dice], turn=snapshot["turn_points"][0],
             me=snapshot["scores"][0], rival=snapshot["scores"][1], target=snapshot["target"],
             badge="headstart" if s == 4 else "none", depth=1)
    assert oracle.Solver((ORDINARY,) * 6, 1500, 1500, "none", 3, None, ORDINARY, "race").score((6, 6, 6)) == 600


def parity(exe):
    scores = list(itertools.chain.from_iterable(itertools.combinations_with_replacement(range(7), n)
                                                for n in range(8)))
    for badge in ("none", "cut", "gallows", "eye", "emperor", "tyche"):
        ref = oracle.Solver((ORDINARY,) * 6, 1500, 1500, badge, 3, 350, ORDINARY, "race")
        results = invoke(exe, "score", [len(scores), *itertools.chain.from_iterable((len(s), *s) for s in scores)],
                         badge=badge, special=350)
        assert results == [ref.score(s) for s in scores]
        ref.score.cache_clear()
    print(f"Exhaustive score parity: {len(scores) * 6} combinations/rule sets")

    full = [ORDINARY, oracle.weights("wagoner"), oracle.weights("shrinking"),
            oracle.weights("devil"), oracle.weights("pie"), ORDINARY]
    ref = oracle.Solver(full, 1500, 1500, "none", 3, None, ORDINARY, "race")
    pools = [(), (0,), (0, 5), (1, 2, 3, 4), tuple(range(6))]
    for slots in pools:
        pool = tuple(sorted(full[i] for i in slots))
        actual = invoke(exe, "outcomes", [len(slots), *(IDS[i] for i in slots)], full)
        expected = ref.outcomes(pool)
        assert len(actual) == len(expected)
        same(math.fsum(p for p, _ in actual), 1)
        for (prob, roll), (expected_roll, expected_prob) in zip(actual, expected):
            assert roll == [[list(w), face] for w, face in expected_roll]
            same(prob, expected_prob)
        same(invoke(exe, "bust", [len(slots), *(IDS[i] for i in slots)], full), ref.bust(pool))
    for cached in (ref.score, ref.holds, ref.outcomes, ref.bust):
        cached.cache_clear()
    print(f"Outcome order, profiles, probabilities and bust parity: {len(pools)} pools")

    case(exe, [1, 2, 3, 4, 5, 6], target=5000, depth=1)
    case(exe, [1, 1, 4, 2, 5, 6], full=full, target=2100, me=1900, rival=1800, mode=1)
    case(exe, [0, 5, 5, 1], slots=[3, 1, 2, 0], full=full, rival=1499, depth=2)
    case(exe, [6, 6, 6, 4], slots=[4, 3, 2, 0], full=full, rival=200, depth=2)
    case(exe, [1, 5, 4], slots=[6, 2, 4], full=full, extra=oracle.weights("devil"), depth=1)
    case(exe, [6, 2, 2], target=500, charges=-1, depth=-1)
    case(exe, [1, 2], target=100, depth=30)
    for badge in BADGES:
        case(exe, [5, 6, 6] if badge != "resurrection" else [2, 3, 6],
             slots=[4, 2, 0], full=full, badge=badge, tier=3, charges=-1, special=350,
             depth=1, turn=50, target=1000, rival=550, extra=oracle.weights("devil"))
    for tier in (1, 2, 3):
        case(exe, [5, 2, 2], badge="transmute", tier=tier, depth=1, charges=1)
        case(exe, [5, 1, 2], badge="warlord", tier=tier, depth=1, charges=1, turn=51)
    case(exe, [5, 6, 6], badge="swap", tier=2, charges=1)
    case(exe, [5, 6, 6], badge="swap", tier=1, charges=-1, cancelled=True)
    rng = random.Random(15693)
    for index in range(45):
        profiles = [(0, 1, *(rng.randrange(4) for _ in range(5))) for _ in range(6)]
        slots = rng.sample(range(6), rng.randint(1, 6))
        case(exe, [rng.randrange(7) for _ in slots], slots=slots, full=profiles, depth=index % 2,
             me=rng.randrange(1500), rival=rng.randrange(1500), turn=(index % 10) * 50,
             mode=index % 2)
    fixtures(exe)
    print("Holds and every ranked action: fixed, all Python badges, 45 seeded and 8 runtime cases")

    body = payload([1, 5, 5, 5, 5, 5], range(6))
    assert invoke(exe, "rank", [*body, 0, 0, 5, 10, 1, 0]) == {"interrupted": "budget"}
    cancellation = invoke(exe, "rank", [*body, 0, 0, 5, 0, 1, 5])
    assert cancellation["interrupted"] == "cancelled"
    assert cancellation["reaction_ms"] >= 0
    cache_isolation(exe)
    print("Work budget and asynchronous cancellation passed")


def cache_isolation(exe):
    full = [oracle.weights("wagoner"), oracle.weights("shrinking"), *(ORDINARY,) * 4]
    # The first two dice share a face, but the hold IDs and residual profiles differ.
    first = ([5, 5, 1, 6], [0, 1, 2, 3])
    permuted = ([5, 5, 1, 6], [1, 0, 2, 3])
    rules = dict(target=1200, badge="fortune", tier=1)
    requests = [
        (0, 0, 0, 1, 1, first), (0, 0, 0, 1, 1, permuted),
        (600, 0, 200, 1, 1, first), (600, 1100, 200, 1, 1, first),
        (600, 1100, 200, 0, 1, first), (600, 1100, 200, 0, 0, first),
        (0, 0, 0, 1, 1, first),
    ]
    tokens = [len(requests)]
    for me, rival, turn, charges, depth, (faces, slots) in requests:
        tokens.extend((me, rival, turn, charges, depth, *payload(faces, slots)))
    sequence = invoke(exe, "sequence", tokens, full, **rules)
    for warm, (me, rival, turn, charges, depth, (faces, slots)) in zip(sequence, requests, strict=True):
        fresh = invoke(exe, "rank", [*payload(faces, slots), turn, charges, depth, 0, 1, 0],
                       full, me=me, rival=rival, **rules)
        assert warm["actions"] == fresh["actions"]
    assert sequence[1]["cache_hits"] > 0
    assert sequence[3]["cache_hits"] > 0
    case(exe, first[0], slots=first[1], full=full, charges=1, **rules)
    for changed_full, params in [
        ([*reversed(full[:2]), *full[2:]], rules),
        (full, {**rules, "target": 2000}),
        (full, {**rules, "badge": "warlord"}),
        (full, {**rules, "mode": 1}),
    ]:
        case(exe, first[0], slots=first[1], full=changed_full, charges=1, **params)
    print("Cache isolation: ID permutations, weights, effects, target, mode, score, depth, charges")


def benchmark(exe):
    distinct = [oracle.weights(n) for n in ("weighted", "lucky", "wagoner", "shrinking", "aranka", "ordinary")]
    scenarios = [
        ("ordinary", (ORDINARY,) * 6, [1, 5, 5, 5, 5, 5], {}, 0, ORDINARY, (0, 1, 2, 3, 5)),
        ("distinct", distinct, [1, 5, 1, 5, 1, 5], {}, 0, ORDINARY, (0, 1, 2)),
        ("joker", [oracle.weights("devil")] + distinct[1:], [0, 5, 1, 5, 1, 5], {}, 0, ORDINARY, (1, 2)),
        ("fortune", (ORDINARY,) * 6, [1, 5, 1, 5, 1, 5], {"badge": "fortune"}, 1, ORDINARY, (0, 1, 2)),
        ("might", (ORDINARY,) * 6, [1, 5, 1, 5, 1, 5], {"badge": "might", "tier": 1}, 1,
         oracle.weights("devil"), (1, 2)),
    ]
    for name, full, faces, rules, charges, extra, depths in scenarios:
        for depth in depths:
            result = invoke(exe, "rank", [*payload(faces, range(6)), 0, charges, depth, 0, 3, 0],
                            full, extra, measure=True, target=3000, rival=2300, **rules)
            del result["actions"]
            print(json.dumps({"case": name, "depth": depth, **result}))
    wall = time.perf_counter()
    outcome = invoke(exe, "rank", [*payload([1, 5, 1, 5, 1, 5], range(6)), 0, 0, 5, 0, 1, 20],
                     distinct, measure=True, target=3000)
    assert outcome.get("interrupted") == "cancelled"
    print(json.dumps({"case": "cancel_20ms", "process_wall_ms": (time.perf_counter() - wall) * 1000, **outcome}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Compare standalone C++ and the unmodified Python oracle")
    parser.add_argument("executable", type=Path)
    parser.add_argument("--benchmark", action="store_true")
    args = parser.parse_args()
    (benchmark if args.benchmark else parity)(str(args.executable.resolve()))
