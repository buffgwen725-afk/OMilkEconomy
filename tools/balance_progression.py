#!/usr/bin/env python3
"""Balance progression check for the internal Milk Maid level system.

The formulas mirror Engine.cpp, Bloodline.cpp and NpcTree.cpp. It is a
design/QA helper, not a runtime dependency.
"""

from __future__ import annotations

import argparse
import math
from dataclasses import dataclass


@dataclass(frozen=True)
class Curve:
    base_liters: float = 5.0
    growth_percent: float = 10.0
    units_per_liter: int = 100
    base_capacity_units: int = 300
    gain_units_per_liter: float = 1.58
    level_production_percent: float = 1.0
    level_quality_percent: float = 0.5
    max_level_bonus: int = 50

    @property
    def growth(self) -> float:
        return 1.0 + self.growth_percent / 100.0


def level_marks(curve: Curve, base_liters: float, multiplier: float,
                target: int = 25, max_days: int = 5000) -> dict[int, int]:
    lifetime_liters = 0.0
    progress = 0.0
    level = 0
    days = 0
    marks: dict[int, int] = {}
    while level < target and days < max_days:
        capacity = curve.base_capacity_units + lifetime_liters * curve.gain_units_per_liter
        daily_liters = capacity / curve.units_per_liter
        level_bonus = 1.0 + min(level, curve.max_level_bonus) * curve.level_production_percent / 100.0
        produced = daily_liters * multiplier * level_bonus
        lifetime_liters += produced
        progress += produced
        days += 1
        while level < target:
            cost = base_liters * (curve.growth ** level)
            if progress >= cost:
                progress -= cost
                level += 1
                marks[level] = days
            else:
                break
    return marks


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--growth", type=float, default=15.0)
    parser.add_argument("--npc-multiplier", type=float, default=1.25)
    args = parser.parse_args()

    curve = Curve(growth_percent=args.growth)
    print(f"player milk level curve (base 5 L, growth {args.growth:.1f}%)")
    for label, multiplier in (("no traits", 1.0), ("+25% production", 1.25),
                              ("+50% production", 1.50), ("+100% production", 2.0)):
        marks = level_marks(curve, curve.base_liters, multiplier)
        print(f"  {label:>18}: " + ", ".join(
            f"L{k}={marks.get(k, '-')}d" for k in (1, 5, 10, 15, 20, 25)))

    npc_base = curve.base_liters * args.npc_multiplier
    print(f"\nNPC tree curve (base {npc_base:.2f} L, growth {args.growth:.1f}%)")
    for label, multiplier in (("no traits", 1.0), ("+50% production", 1.50)):
        marks = level_marks(curve, npc_base, multiplier)
        print(f"  {label:>18}: " + ", ".join(
            f"L{k}={marks.get(k, '-')}d" for k in (1, 5, 10, 15, 20, 25)))

    print("\npassive checkpoints")
    for level in (5, 10, 15, 20, 25, 50):
        prod = 1.0 + min(level, curve.max_level_bonus) * curve.level_production_percent / 100.0
        qual = 1.0 + min(level, curve.max_level_bonus) * curve.level_quality_percent / 100.0
        print(f"  level {level:>2}: production x{prod:.2f}, quality x{qual:.3f}")


if __name__ == "__main__":
    main()
