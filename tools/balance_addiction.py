#!/usr/bin/env python3
"""Milk addiction pacing model for OME balance checks.

Defaults: 15 L per level, gain multiplier 1.1, 5 percentage points/day decay.
One "dose" is one litre of the given fluid (potency from economy.fluids).
"""

from __future__ import annotations

FLUIDS = {
    "milk": 1.0,
    "dense": 3.0,
    "futa milk": 1.5,
    "futa semen": 0.75,
    "semen": 0.5,
}


def days_to(threshold: float, liters_per_day: float, potency: float,
            liters_per_level: float = 15.0, gain_mult: float = 1.1,
            decay_per_day: float = 5.0, cap: float = 100.0) -> int | None:
    addiction = 0.0
    gain = (liters_per_day / liters_per_level) * potency * gain_mult * 100.0
    for day in range(1, 366):
        addiction = min(cap, addiction + gain - decay_per_day)
        if addiction <= 0.0:
            addiction = 0.0
        if addiction + 1e-9 >= threshold:
            return day
    return None


def main() -> None:
    print("Milk addiction (15 L/level, gain 1.1, decay 5%/day)")
    print(f"{'fluid':>11} {'L/day':>6} {'gain/day':>9} "
          f"{'75%':>6} {'100%':>6}")
    for name, potency in FLUIDS.items():
        for liters in (0.5, 1.0, 2.0, 3.0, 5.0):
            gain = (liters / 15.0) * potency * 1.1 * 100.0
            d75 = days_to(75.0, liters, potency)
            d100 = days_to(100.0, liters, potency)
            print(f"{name:>11} {liters:6.1f} {gain:9.2f} "
                  f"{str(d75) if d75 else '-':>6} "
                  f"{str(d100) if d100 else '-':>6}")


if __name__ == "__main__":
    main()
