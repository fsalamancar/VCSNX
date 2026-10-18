"""Compile times of the translated units from two Ninja logs (fps stage 3, stdlib only).

Usage: python3 -I tools/ninja_unit_times.py <classic .ninja_log> <fast .ninja_log>
For each generated_unit_XXXX.cpp.o (Mac) or generated_unit_XXXX.o (Switch) it keeps the last build's duration,
then prints both sums, the fast/classic ratio and the five slowest fast units next to their classic times.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

UNIT = re.compile(r"generated_unit_(\d{4})(?:\.cpp)?\.o$")  # Mac: .cpp.o, Switch: .o


def unit_times(text: str) -> dict[str, int]:
    """Milliseconds per unit, the last build of each."""
    times: dict[str, int] = {}
    for line in text.splitlines():
        if line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) < 4:
            continue
        match = UNIT.search(parts[3])
        if match:
            times[match[1]] = int(parts[1]) - int(parts[0])
    return times


def summary(classic: dict[str, int], fast: dict[str, int]) -> str:
    classic_sum, fast_sum = sum(classic.values()), sum(fast.values())
    lines = [f"classic: units={len(classic)} sum={classic_sum / 1000:.1f} s",
             f"fast: units={len(fast)} sum={fast_sum / 1000:.1f} s",
             f"ratio={fast_sum / classic_sum:.2f}" if classic_sum else "ratio=n/a"]
    for unit, ms in sorted(fast.items(), key=lambda item: -item[1])[:5]:
        lines.append(f"{unit} fast={ms / 1000:.1f} s classic={classic.get(unit, 0) / 1000:.1f} s")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Compare translated-unit compile times of two Ninja logs.")
    parser.add_argument("classic", type=Path)
    parser.add_argument("fast", type=Path)
    args = parser.parse_args(argv)
    print(summary(unit_times(args.classic.read_text()), unit_times(args.fast.read_text())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
