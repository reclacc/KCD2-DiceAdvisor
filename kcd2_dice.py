#!/usr/bin/env python3
"""Калькулятор решений для костей KCD2. Python 3.10+, без зависимостей.

Справочники:
https://inara.cz/kingdom-come-2/items-dice/
https://kcd2.org/en/post/kcd2-dice
https://www.dualshockers.com/kingdom-come-deliverance-2-sheep-among-wolves-task-guide/

Проценты справочника округлены. Для точных весов конкретной версии игры
передайте собственные веса граней через --dice.
"""
import argparse
from collections import Counter
from dataclasses import dataclass
from functools import cache
from itertools import combinations
from math import isfinite


# Вес 0-й позиции соответствует джокеру, остальные позиции — граням 1–6.
ORDINARY = (0, 1, 1, 1, 1, 1, 1)
DICE = {
    "ordinary": ORDINARY,
    "devil": (1, 0, 1, 1, 1, 1, 1),
    "aranka": (6, 1, 6, 1, 6, 1),
    "cautious": (5, 3, 2, 3, 5, 3),
    "ci": (1, 1, 1, 1, 1, 2),
    "fer": (1, 1, 1, 1, 1, 2),
    "lu": (1, 1, 1, 1, 1, 2),
    "misfortune": (1, 5, 5, 5, 5, 1),
    "even": (1, 4, 1, 4, 1, 4),
    "favourable": (6, 0, 1, 1, 6, 4),
    "greasy": (3, 2, 3, 2, 3, 4),
    "grimy": (1, 5, 1, 1, 7, 1),
    "grozav": (1, 10, 1, 1, 1, 1),
    "heavenly": (7, 2, 2, 2, 2, 4),
    "holy-trinity": (4, 5, 7, 1, 1, 1),
    "hugo": ORDINARY,
    "king": (4, 6, 7, 8, 4, 3),
    "lousy": (2, 3, 2, 3, 7, 3),
    "lucky": (6, 1, 2, 3, 4, 6),
    "mathematician": (4, 5, 6, 7, 1, 1),
    "molar": ORDINARY,
    "monk": (8, 8, 1, 1, 1, 1),
    "mother-of-pearl": (3, 1, 1, 1, 3, 3),
    "odd": (4, 1, 4, 1, 4, 1),
    "painted": (3, 1, 1, 1, 6, 3),
    "painter": (1, 3, 2, 2, 2, 1),
    "pie": (6, 1, 3, 3, 0, 0),
    "premolar": ORDINARY,
    "sad-greaser": (6, 6, 1, 1, 6, 3),
    "antiochus": (3, 1, 6, 1, 1, 3),
    "shrinking": (2, 1, 1, 1, 1, 3),
    "stephen": ORDINARY,
    "strip": (4, 2, 2, 2, 3, 3),
    "tengri": (2, 1, 1, 1, 1, 1),
    "trinity": (2, 1, 4, 1, 2, 1),
    "unbalanced": (3, 4, 1, 1, 2, 1),
    "unlucky": (1, 3, 2, 2, 2, 1),
    "wagoner": (1, 5, 6, 2, 2, 2),
    "weighted": (10, 1, 1, 1, 1, 1),
    "wisdom": ORDINARY,
}
BADGES = (
    "none", "fortune", "wedding", "swap", "transmute", "resurrection",
    "might", "bird-king", "doppelganger", "warlord", "emperor", "tyche",
    "cut", "gallows", "eye", "headstart", "defence",
)
FORMATIONS = {"cut": (3, 5), "gallows": (4, 5, 6), "eye": (1, 3, 5)}


def weights(value, early=False):
    found = (EARLY_DICE.get(value.lower()) if early else None) or DICE.get(value.lower())
    if found is None:
        found = tuple(map(float, value.split(":")))
    if len(found) == 6:
        found = (0, *found)
    if len(found) != 7 or not all(isfinite(x) and x >= 0 for x in found) or not any(found):
        raise ValueError("Укажите имя кости или 6/7 неотрицательных весов через ':'.")
    return found


# Изменённые в патче 1.3 распределения по ранней таблице.
EARLY_DICE = {
    "antiochus": (0, 0, 1, 0, 0, 0),
    "painted": (3, 1, 1, 1, 7, 3),
    "holy-trinity": (4, 5, 10, 1, 1, 1),
    "trinity": (2, 1, 9, 1, 2, 1),
    **dict.fromkeys(("lu", "ci", "fer"), (3, 3, 3, 3, 3, 8)),
}


def loadout(specs):
    names = []
    for spec in specs:
        name, separator, count_text = spec.lower().partition("x")
        # Некоторые названия или будущие пользовательские имена могут содержать x.
        if separator and count_text.isdecimal():
            count = int(count_text)
        else:
            name, count = spec.lower(), 1
        if not 1 <= count <= 6 or len(names) + count > 6:
            raise ValueError("В наборе может быть не больше шести костей, количество каждого типа — от 1 до 6.")
        names.extend([name] * count)
    return names + ["ordinary"] * (6 - len(names))


def subsets(size, low=1, high=None):
    for count in range(low, min(size, size if high is None else high) + 1):
        yield from combinations(range(size), count)


@dataclass(frozen=True)
class Action:
    label: str
    value: float
    bust: float | None = None


class Solver:
    def __init__(self, full, gap, rival_gap, badge, tier, special, extra, mode):
        self.full = tuple(sorted(full))
        self.gap = gap
        self.rival_gap = rival_gap
        self.badge = badge
        self.tier = tier
        self.extra = extra
        self.mode = mode
        patterns = [(100, (1,)), (50, (5,)), (500, (1, 2, 3, 4, 5)),
                    (750, (2, 3, 4, 5, 6)), (1500, (1, 2, 3, 4, 5, 6))]
        if badge in FORMATIONS:
            patterns.append((special, FORMATIONS[badge]))
        for face in range(1, 7):
            base = 1000 if face == 1 else face * 100
            if (badge, face) == ("emperor", 1):
                base *= 3
            if (badge, face) == ("tyche", 6):
                base *= 2
            for count in range(3, 8):
                patterns.append((base * 2 ** (count - 3), (face,) * count))
        self.patterns = patterns

    @cache
    def score(self, faces):
        """Максимальные очки разбиения, в котором участвует каждая выбранная кость."""
        if not faces:
            return 0
        if faces[0] == 0:
            return self.score_with_wildcards(faces)
        best = -1
        for points, pattern in self.patterns:
            if len(pattern) > len(faces):
                continue
            remaining = list(faces)
            for face in pattern:
                if face in remaining:
                    remaining.remove(face)
                else:
                    break
            else:
                tail = self.score(tuple(remaining))
                if tail >= 0:
                    best = max(best, points + tail)
        return best

    def score_with_wildcards(self, faces):
        best = -1
        groups = {}
        for indices in subsets(len(faces)):
            if faces[indices[-1]] == 0:
                continue
            group = tuple(faces[i] for i in indices)
            groups[group] = tuple(face for i, face in enumerate(faces) if i not in indices)
        for group, remaining in groups.items():
            tail = self.score(remaining)
            if tail < 0:
                continue
            natural = Counter(face for face in group if face)
            for points, pattern in self.patterns:
                if len(pattern) == len(group) and not (natural - Counter(pattern)):
                    best = max(best, points + tail)
        return best

    @cache
    def holds(self, roll):
        """roll содержит пары (веса кости, грань); позиции имеют отдельные номера."""
        best = {}
        for indices in subsets(len(roll)):
            points = self.score(tuple(sorted(roll[i][1] for i in indices)))
            if points <= 0:
                continue
            pool = tuple(sorted(die for i, (die, _) in enumerate(roll) if i not in indices))
            if pool not in best or points > best[pool][0]:
                best[pool] = points, indices
        return tuple((pool, points, indices) for pool, (points, indices) in best.items())

    @cache
    def outcomes(self, pool):
        if not pool:
            return (((), 1.0),)
        previous, die = pool[:-1], pool[-1]
        total = sum(die)
        distribution = {}
        for roll, probability in self.outcomes(previous):
            for face, weight in enumerate(die):
                if weight:
                    updated = tuple(sorted((*roll, (die, face))))
                    distribution[updated] = distribution.get(updated, 0.0) + probability * weight / total
        return tuple(distribution.items())

    @cache
    def bust(self, pool):
        return sum(p for roll, p in self.outcomes(pool) if not self.holds(roll))

    def bank_value(self, points):
        if points >= self.gap:
            return 1.0
        if self.mode == "finish":
            return 0.0
        # Сокращение отставания полезно; ценность победы сразу растёт,
        # когда сопернику осталось мало очков.
        left = self.gap - points
        return self.rival_gap / (self.rival_gap + left + 350)

    @cache
    def future(self, pool, points, charges, depth):
        return sum(p * self.value(roll, points, charges, depth)
                   for roll, p in self.outcomes(pool))

    @cache
    def value(self, roll, points, charges, depth):
        return max(action.value for action in self.actions(roll, points, charges, depth))

    def actions(self, roll, points, charges, depth):
        options = self.holds(roll)
        if not options:
            yield Action("Потеря хода", self.bank_value(0), 1.0)
        for left, score, indices in options:
            pool = left or self.full
            kept = ", ".join(f"{i + 1}={roll[i][1] or '*'}" for i in indices)
            total = points + score
            yield Action(f"Оставить [{kept}], записать {total} и передать ход",
                         self.bank_value(total))
            if depth and total < self.gap:
                yield Action(f"Оставить [{kept}] (+{score}), бросить {len(pool)} костей",
                             self.future(pool, total, charges, depth - 1), self.bust(pool))
            if charges and self.badge == "warlord":
                boosted = total * (4, 5, 6, 8)[self.tier] // 4
                yield Action(f"Оставить [{kept}], применить Warlord и записать {boosted}",
                             self.bank_value(boosted))
            if charges and self.badge == "doppelganger":
                doubled = points + 2 * score
                yield Action(f"Оставить [{kept}], удвоить бросок и записать {doubled}",
                             self.bank_value(doubled))
                if depth and doubled < self.gap:
                    yield Action(f"Оставить [{kept}], удвоить бросок и бросить {len(pool)} костей",
                                 self.future(pool, doubled, charges - 1, depth - 1), self.bust(pool))
            if depth and charges and self.badge in ("might", "bird-king") and total < self.gap:
                larger = tuple(sorted((*pool, self.extra)))
                yield Action(f"Оставить [{kept}], добавить кость и бросить {len(larger)} костей",
                             self.future(larger, total, charges - 1, depth - 1), self.bust(larger))

        if not charges:
            return
        if self.badge == "resurrection" and not options:
            pool = tuple(sorted(die for die, _ in roll))
            yield Action("Применить Resurrection: перебросить неудачный бросок",
                         self.future(pool, points, charges - 1, depth), self.bust(pool))
        if self.badge == "transmute":
            replacement = (0, 3, 5, 1)[self.tier]
            for i, (die, face) in enumerate(roll):
                if face != replacement:
                    edited = tuple(sorted((*roll[:i], (die, replacement), *roll[i + 1:])))
                    yield Action(f"Превратить кость {i + 1} в {replacement}",
                                 self.value(edited, points, charges - 1, depth))
        if self.badge in ("fortune", "swap", "wedding"):
            high = 3 if self.badge == "wedding" else self.tier
            if self.badge == "swap":
                high = 2 if self.tier == 3 else 1
            low = 2 if self.badge == "swap" and self.tier == 3 else 1
            for indices in subsets(len(roll), low, high):
                if self.badge == "swap" and len({roll[i][1] for i in indices}) > 1:
                    continue
                keep = tuple(entry for i, entry in enumerate(roll) if i not in indices)
                pool = tuple(sorted(roll[i][0] for i in indices))
                value = risk = 0.0
                for new, probability in self.outcomes(pool):
                    edited = tuple(sorted((*keep, *new)))
                    value += probability * self.value(edited, points, charges - 1, depth)
                    if not self.holds(edited):
                        risk += probability
                positions = ", ".join(str(i + 1) for i in indices)
                yield Action(f"Применить значок и перебросить кости [{positions}]", value, risk)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("roll", nargs="*", help="выпавшие грани слева направо, * или 0 = джокер")
    parser.add_argument("--target", type=int, default=1500, help="цель партии (по умолчанию 1500)")
    parser.add_argument("--me", type=int, default=0, help="уже записанные очки Индржиха")
    parser.add_argument("--rival", type=int, default=0, help="уже записанные очки соперника")
    parser.add_argument("--turn", type=int, default=0, help="очки текущего хода до этого броска")
    parser.add_argument("--dice", nargs="+", default=[],
                        help="типы костей, например weightedx2 devil; пустые места заполняются обычными")
    parser.add_argument("--early-dice", action="store_true", help="веса отдельных костей до патча 1.3")
    parser.add_argument("--list-dice", action="store_true", help="показать коды костей и вероятности граней")
    parser.add_argument("--slots", nargs="+", type=int, help="номера оставшихся костей из --dice; 7 — дополнительная")
    parser.add_argument("--extra", default="ordinary", help="тип дополнительной кости")
    parser.add_argument("--badge", choices=BADGES, default="none")
    parser.add_argument("--tier", choices=[1, 2, 3], type=int, default=3, help="1 — олово, 2 — серебро, 3 — золото")
    parser.add_argument("--charges", type=int, help="сколько применений осталось")
    parser.add_argument("--special-score", type=int, help="очки за Cut, Gallows или Eye из подсказки игры")
    parser.add_argument("--cancelled", action="store_true", help="эффект вашего значка отменён защитой")
    parser.add_argument("--depth", type=int, help="глубина перебросов после текущего; по умолчанию 5, со значком 2")
    parser.add_argument("--mode", choices=["race", "finish"], default="race",
                        help="race: учитывать счёт обоих; finish: максимизировать шанс выиграть этим ходом")
    parser.add_argument("--top", type=int, default=5)
    args = parser.parse_args()
    if args.list_dice:
        print("Тип                   *       1       2       3       4       5       6")
        for name in sorted(DICE):
            die = weights(name, args.early_dice)
            print(f"{name:18}" + "".join(f"{weight / sum(die):8.1%}" for weight in die))
        return
    if not args.roll:
        parser.error("Укажите выпавшие грани или используйте --list-dice.")
    try:
        names = loadout(args.dice)
        full = tuple(weights(name, args.early_dice) for name in names)
        extra = weights(args.extra, args.early_dice)
        slots = args.slots or list(range(1, len(args.roll) + 1))
        faces = [0 if item == "*" else int(item) for item in args.roll]
        if len(slots) != len(faces) or len(set(slots)) != len(slots) or any(not 1 <= i <= 7 for i in slots):
            raise ValueError("--slots должен содержать один уникальный номер 1–7 на каждую грань.")
        if any(not 0 <= f <= 6 for f in faces):
            raise ValueError("Грани: числа 1–6, * или 0.")
        if not 0 <= args.me < args.target or not 0 <= args.rival < args.target or args.turn < 0:
            raise ValueError("Проверьте цель партии и записанные очки.")
        if args.top < 1:
            raise ValueError("--top должен быть положительным.")
        badge = "none" if args.cancelled else args.badge
        if badge in FORMATIONS and (args.special_score is None or args.special_score <= 0):
            raise ValueError("Введите очки за особую комбинацию из игры в --special-score.")
        fixed_tier = {"cut": 1, "gallows": 2, "eye": 3, "emperor": 3, "tyche": 3,
                      "bird-king": 2, "wedding": 3}
        tier = fixed_tier.get(badge, args.tier)
        if badge == "swap" and tier == 1:
            raise ValueError("У Swap-out есть только серебряный и золотой варианты.")
        active = {"fortune", "swap", "wedding", "transmute", "resurrection", "might",
                  "bird-king", "doppelganger", "warlord"}
        max_charges = (tier if badge in {"resurrection", "might", "doppelganger"}
                       else 2 if badge == "bird-king" else int(badge in active))
        charges = args.charges if args.charges is not None else max_charges
        depth = args.depth if args.depth is not None else (2 if charges else 5)
        if not 0 <= charges <= max_charges or not 0 <= depth <= 30:
            raise ValueError("Недопустимый остаток применений значка или глубина (0–30).")
    except ValueError as error:
        parser.error(str(error))

    if len(faces) < 6 and args.slots is None and len(set(full)) > 1:
        parser.error("Для неполного броска смешанного набора передайте --slots.")
    roll = tuple(((full + (extra,))[slot - 1], face) for slot, face in zip(slots, faces))
    solver = Solver(full, args.target - args.me, args.target - args.rival,
                    badge, tier, args.special_score, extra, args.mode)
    if badge == "headstart":
        print("Учтите стартовый бонус в уже записанных очках --me или --rival.")
    print("Набор: " + ", ".join(f"{i}={name}" for i, name in enumerate(names, 1)))
    print("Кости в текущем броске: " + ", ".join(
        f"{i}={face or '*'} (слот {slot})" for i, (face, slot) in enumerate(zip(faces, slots), 1)
    ))
    actions = sorted(solver.actions(roll, args.turn, charges, depth),
                     key=lambda action: action.value, reverse=True)
    for i, action in enumerate(actions[:args.top], 1):
        metric = (f"победа этим ходом {action.value:.2%}" if args.mode == "finish"
                  else f"оценка хода {action.value:.4f}")
        risk = "" if action.bust is None else f", бросок без очков {action.bust:.2%}"
        print(f"{i}. {action.label} ({metric}{risk})")


if __name__ == "__main__":
    main()
