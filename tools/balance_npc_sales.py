#!/usr/bin/env python3
"""Deterministic NPC sale throughput model for OME balance checks.

Models one Milk Maid with a given capacity, production multiplier and seller
merit (vendor skill + quality). Defaults: threshold 75%, fraction 50%, one jar
per 5 L of capacity, 25% floor for unskilled sellers, +50% skill bonus, 35%
variance, 1 h success cooldown and 2 h failure cooldown.
"""

from __future__ import annotations

import math


def sale_jars(capacity_l: float, reserve_l: float, merit: float,
              step_l: float = 5.0, skill_bonus: float = 0.5,
              skill_floor: float = 0.25, variance: float = 0.35,
              fraction: float = 0.5) -> int:
    base = max(1, math.floor(capacity_l / step_l))
    scale = skill_floor + (1.0 - skill_floor) * merit
    max_jars = max(1, round(base * scale * (1.0 + skill_bonus * merit)))
    desired = max(1, round(reserve_l * fraction))
    jars = min(desired, max_jars)
    # Expected roll is 0.5; high-merit sellers lose less to variance.
    cut = variance * 0.5 * (1.0 - 0.5 * merit)
    return max(1, round(jars * (1.0 - cut)))


def purchase_chance(merit: float) -> float:
    # Base 55%, vendor skill 35 points and quality 12 points at max merit.
    return min(95.0, 55.0 + 47.0 * merit)


def simulate(capacity_l: float, production_mult: float, merit: float,
             days: int = 7, threshold: float = 0.75) -> dict[str, float]:
    reserve = 0.0
    production_per_hour = capacity_l * production_mult / 24.0
    cooldown = 0.0
    sold = 0.0
    sales = 0
    chance = purchase_chance(merit)
    for _ in range(days * 24):
        reserve = min(capacity_l, reserve + production_per_hour)
        cooldown = max(0.0, cooldown - 1.0)
        if cooldown <= 0.0 and reserve + 1e-9 >= capacity_l * threshold:
            if 0.5 < chance / 100.0:  # expected roll, deterministic
                jars = sale_jars(capacity_l, reserve, merit)
                amount = min(reserve, float(jars))
                reserve -= amount
                sold += amount
                sales += 1
                cooldown = 1.0
            else:
                cooldown = 2.0
    return {
        "sold_per_day": sold / days,
        "produced_per_day": capacity_l * production_mult,
        "leftover_l": reserve,
        "sales_per_day": sales / days,
        "chance": chance,
    }


def main() -> None:
    print("NPC sales throughput (7 days, level-25 +25% production)")
    print(f"{'capacity':>9} {'merit':>6} {'chance':>7} {'prod/day':>9} "
          f"{'sold/day':>9} {'sales/day':>10} {'leftover':>9}")
    for capacity in (3, 5, 10, 15, 20, 25, 40, 100):
        for merit in (0.0, 0.5, 1.0):
            r = simulate(float(capacity), 1.25, merit)
            print(f"{capacity:9.0f} {merit:6.2f} {r['chance']:7.1f} "
                  f"{r['produced_per_day']:9.1f} {r['sold_per_day']:9.1f} "
                  f"{r['sales_per_day']:10.2f} {r['leftover_l']:9.1f}")


if __name__ == "__main__":
    main()
