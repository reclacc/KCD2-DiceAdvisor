"""Replay v8's four ready rolls and compare C++, Python, and observed scoring."""
import argparse
import json
from pathlib import Path
import runpy

ROOT = Path(__file__).parent
PARITY = runpy.run_path(str(ROOT / "solver-parity.py"))


def replay(executable):
    fixture = json.loads((ROOT / "fixtures/probe-1d-v8-regression.json").read_text(encoding="utf-8"))
    frames = {e["revision"]: e for e in fixture["events"]
              if e.get("session") == 2 and e["event"] == "dice_snapshot"}
    ids = PARITY["IDS"]
    oracle = PARITY["oracle"]
    results = []
    for ready, credit in zip(fixture["winning_ready_revisions"], fixture["winning_credit_revisions"], strict=True):
        frame = frames[ready]
        dice = frame["dice"]
        available = [d for d in dice if d["state"] != 2]
        faces = [d["face"] for d in available]
        slots = [d["id"] for d in available]
        full = [d["side_weights"] for d in dice]
        turn = frame["turn_points"][0]
        rules = dict(target=frame["target"], me=frame["scores"][0], rival=frame["scores"][1])
        PARITY["case"](executable, faces, slots=slots, full=full, turn=turn, depth=3, **rules)
        body = PARITY["payload"](faces, slots)
        ranked = PARITY["invoke"](executable, "rank", [*body, turn, 0, 3, 0, 1, 0], full, **rules)

        def action(row):
            choice = [ids.index(i) for i in row["ids"]]
            return {"action": ("bust", "bank", "roll")[row["kind"]], "ids": choice,
                    "faces": [dice[i]["face"] for i in choice],
                    "selection_points": row["points"] - turn if row["points"] is not None else None,
                    "turn_total": row["points"], "bust_probability": row["bust"], "race_utility": row["value"]}

        selected = [d for d in frames[credit-1]["dice"] if d["state"] == 1]
        weights = [(0, *w) for w in full]
        model = oracle.Solver(weights, rules["target"] - rules["me"], rules["target"] - rules["rival"],
                              "none", 3, 0, (0, *oracle.ORDINARY), "race")
        model_credit = model.score(tuple(sorted(d["face"] for d in selected)))
        actual_credit = frames[credit]["turn_points"][0] - turn
        assert model_credit == actual_credit
        results.append({"ready_revision": ready, "credit_revision": credit, "target": frame["target"],
                        "choice_in_game": [d["id"] for d in selected], "game_credit": actual_credit,
                        "game_turn_total": frames[credit]["turn_points"][0],
                        "recommendation": action(ranked["actions"][0]),
                        "alternatives": [action(a) for a in ranked["actions"][1:4]]})
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    print(json.dumps(replay(str(args.executable.resolve())), indent=2))
