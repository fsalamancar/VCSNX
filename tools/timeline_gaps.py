"""Game-code time per frame from [ge-tl] timeline windows (fps stage 3, stdlib only).

Usage: python3 -I tools/timeline_gaps.py <log> [<log> ...]
A log holds the lines of VCSNX_GE_TIMELINE_EVERY windows ("[ge-tl] t=<us> <kind> a=<n> b=<n>", t counted from each
window's first event; platform/switch/ge_timeline.hpp). Only the text after the last "--- vcsnx session ---" counts.
Per window: frames = 'f' events with a=1 (a new game frame); guest = the time from each 'L' (frame limiter done: the
game's own code runs) to the next 'V' (its next vblank call). Prints, per log, the windows used and the medians of
guest ms per frame, frame ms (window span per frame) and guest share.
"""
from __future__ import annotations

import argparse
import re
import statistics
import sys
from dataclasses import dataclass
from pathlib import Path

LINE = re.compile(r"\[ge-tl\] t=(-?\d+) (\S) a=(\d+) b=(-?\d+)")
SESSION = "--- vcsnx session ---"


@dataclass(frozen=True)
class Window:
    frames: int
    guest_us: int
    span_us: int


def _summarize(events: list[tuple[int, str, int]]) -> Window | None:
    frames = sum(1 for _, kind, a in events if kind == "f" and a == 1)
    guest, pending = 0, None
    for t, kind, _ in events:
        if kind == "L":
            pending = t
        elif kind == "V" and pending is not None:
            guest += t - pending
            pending = None
    span = events[-1][0] - events[0][0]
    return Window(frames, guest, span) if frames > 0 and span > 0 else None


def windows(lines: list[str]) -> list[Window]:
    """The timeline windows in `lines`; a window starts where t goes back."""
    result: list[Window] = []
    events: list[tuple[int, str, int]] = []
    for line in lines:
        match = LINE.search(line)
        if not match:
            continue
        t, kind, a = int(match[1]), match[2], int(match[3])
        if events and t < events[-1][0]:
            window = _summarize(events)
            if window:
                result.append(window)
            events = []
        events.append((t, kind, a))
    if events:
        window = _summarize(events)
        if window:
            result.append(window)
    return result


def last_session(text: str) -> str:
    index = text.rfind(SESSION)
    return text if index < 0 else text[index + len(SESSION):]


def median_report(name: str, found: list[Window]) -> str:
    if not found:
        return f"{name}: windows=0"
    guest = statistics.median(w.guest_us / w.frames / 1000 for w in found)
    frame = statistics.median(w.span_us / w.frames / 1000 for w in found)
    share = statistics.median(w.guest_us / w.span_us for w in found)
    return f"{name}: windows={len(found)} guest_ms_per_frame={guest:.2f} frame_ms={frame:.2f} guest_share={share:.1%}"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Game-code time per frame from [ge-tl] windows.")
    parser.add_argument("logs", type=Path, nargs="+")
    args = parser.parse_args(argv)
    for path in args.logs:
        print(median_report(str(path), windows(last_session(path.read_text(errors="replace")).splitlines())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
