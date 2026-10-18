"""Names the functions in a Switch vcsnx_profile.txt (VCSNX_PROFILE, platform/switch/thread_profiler.hpp).

Each sample line is "<count> <pc> <return address>", module-relative: "r+0x..." in the runtime (build/switch/bin/
vcsnx.elf), "g+0x..." in vcs_game.so. Prints, per thread, the functions by self time and their main callers.
The ELF files must be the ones of the build that ran (keep a copy beside the profile).
Usage: python3 -I tools/profile_report.py <vcsnx_profile.txt> <vcsnx.elf> <vcs_game.so> [--top N]
"""
import argparse
import bisect
import re
import subprocess
import sys
from collections import Counter, defaultdict
from dataclasses import dataclass, field

NM = "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm"
OUTSIDE = "[outside the runtime and the game]"
UNKNOWN = "[no symbol]"


def parse_nm(text: str) -> list[tuple[int, str]]:
    """`nm -n -C` output -> sorted (address, name) of the text symbols."""
    table = []
    for line in text.splitlines():
        m = re.match(r"^([0-9a-fA-F]+) ([tTwW]) (.+)$", line)
        if m:
            table.append((int(m.group(1), 16), m.group(3)))
    table.sort()
    return table


def lookup(table: list[tuple[int, str]], address: int) -> str | None:
    """The function containing `address`: the closest text symbol at or below it."""
    i = bisect.bisect_right(table, (address, "￿")) - 1
    return table[i][1] if i >= 0 else None


@dataclass
class ThreadProfile:
    name: str
    samples: int
    lines: list[tuple[int, str, int, str, int]] = field(default_factory=list)


def _where(text: str) -> tuple[str, int]:
    m = re.match(r"^([rg])\+0x([0-9a-f]+)$", text)
    return (m.group(1), int(m.group(2), 16)) if m else ("?", int(text, 16))


def parse_profile(text: str) -> list[ThreadProfile]:
    threads: list[ThreadProfile] = []
    in_thread = False
    for line in text.splitlines():
        if m := re.match(r"^thread (\S+) samples (\d+)$", line):
            threads.append(ThreadProfile(m.group(1), int(m.group(2))))
            in_thread = True
        elif line.startswith("stacks "):
            in_thread = False
        elif in_thread and (m := re.match(r"^(\d+) (\S+) (\S+)$", line)):
            pc_tag, pc = _where(m.group(2))
            lr_tag, lr = _where(m.group(3))
            threads[-1].lines.append((int(m.group(1)), pc_tag, pc, lr_tag, lr))
    return threads


@dataclass
class StackProfile:
    name: str
    samples: int
    stacks: list[tuple[int, list[tuple[str, int]]]] = field(default_factory=list)


def parse_stacks(text: str) -> list[StackProfile]:
    """The "stacks <thread> samples <n>" sections: kernel waits with their call stacks, innermost first."""
    out: list[StackProfile] = []
    current = None
    for line in text.splitlines():
        if m := re.match(r"^stacks (\S+) samples (\d+)$", line):
            current = StackProfile(m.group(1), int(m.group(2)))
            out.append(current)
        elif line.startswith("thread "):
            current = None
        elif current is not None and re.match(r"^\d+( \S+)+$", line):
            count, *frames = line.split()
            current.stacks.append((int(count), [_where(f) for f in frames]))
    return out


def name_stacks(profile: StackProfile, symbols: dict) -> list[tuple[int, list[str]]]:
    return [(count, [_name(symbols, tag, address) for tag, address in frames]) for count, frames in profile.stacks]


@dataclass
class ThreadSummary:
    name: str
    samples: int
    functions: list[tuple[str, int]]
    callers: dict[str, dict[str, int]]


def _name(symbols: dict, tag: str, address: int) -> str:
    if tag not in symbols:
        return OUTSIDE
    return lookup(symbols[tag], address) or UNKNOWN


def summarize(threads: list[ThreadProfile], symbols: dict) -> list[ThreadSummary]:
    out = []
    for thread in threads:
        self_counts: Counter = Counter()
        callers: dict[str, Counter] = defaultdict(Counter)
        for count, pc_tag, pc, lr_tag, lr in thread.lines:
            function = _name(symbols, pc_tag, pc)
            self_counts[function] += count
            callers[function][_name(symbols, lr_tag, lr)] += count
        out.append(ThreadSummary(thread.name, thread.samples, self_counts.most_common(),
                                 {f: dict(c) for f, c in callers.items()}))
    return out


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("profile")
    parser.add_argument("runtime_elf")
    parser.add_argument("module")
    parser.add_argument("--top", type=int, default=30)
    args = parser.parse_args()
    symbols = {}
    for tag, path in (("r", args.runtime_elf), ("g", args.module)):
        text = subprocess.run([NM, "-n", "-C", path], capture_output=True, text=True, check=True).stdout
        symbols[tag] = parse_nm(text)
    with open(args.profile, encoding="utf-8") as f:
        threads = parse_profile(f.read())
    stack_profiles = parse_stacks(open(args.profile, encoding="utf-8").read())
    for summary in summarize(threads, symbols):
        print(f"== {summary.name}: {summary.samples} samples")
        for function, count in summary.functions[:args.top]:
            top_callers = sorted(summary.callers[function].items(), key=lambda c: -c[1])[:2]
            called_from = ", ".join(f"{c[:50]} {100 * n // max(1, count)}%" for c, n in top_callers)
            print(f"  {100 * count / max(1, summary.samples):5.1f}%  {function[:90]}  <- {called_from}")
    totals = {t.name: t.samples for t in threads}
    for profile in stack_profiles:
        print(f"== waits of {profile.name}: {profile.samples} samples in kernel waits")
        for count, names in name_stacks(profile, symbols)[:args.top]:
            chain = [n for i, n in enumerate(names) if i == 0 or n != names[i - 1]]
            share = 100 * count / max(1, totals.get(profile.name, profile.samples))
            print(f"  {share:5.1f}%  " + " <- ".join(n[:48] for n in chain))
    return 0


if __name__ == "__main__":
    sys.exit(main())
