"""Tests for tools/timeline_gaps.py (stdlib unittest). Run: python3 -I tools/tests/test_timeline_gaps.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from timeline_gaps import Window, last_session, median_report, windows  # noqa: E402

LINES = [
    "[ge-tl] t=0 V a=1 b=0",
    "[ge-tl] t=1000 f a=1 b=0",
    "[ge-tl] t=2000 L a=0 b=0",
    "[ge-tl] t=12000 V a=2 b=0",
    "[ge-tl] t=13000 L a=0 b=0",
    "[ge-tl] t=33000 V a=3 b=0",
    "noise",
    "[ge-tl] t=0 V a=900 b=0",
    "[ge-tl] t=500 f a=1 b=0",
    "[ge-tl] t=600 f a=0 b=0",
    "[ge-tl] t=1000 L a=0 b=0",
    "[ge-tl] t=9000 V a=901 b=0",
]


class TimelineGapsTest(unittest.TestCase):
    def test_windows_split_where_t_starts_again(self) -> None:
        self.assertEqual(windows(LINES), [Window(frames=1, guest_us=30000, span_us=33000),
                                          Window(frames=1, guest_us=8000, span_us=9000)])

    def test_report_gives_medians(self) -> None:
        text = median_report("run", windows(LINES))
        self.assertIn("windows=2", text)
        self.assertIn("guest_ms_per_frame=19.00", text)
        self.assertIn("frame_ms=21.00", text)

    def test_only_the_last_session(self) -> None:
        self.assertEqual(last_session("a\n--- vcsnx session ---\nb\n--- vcsnx session ---\nc\n"), "\nc\n")


if __name__ == "__main__":
    unittest.main()
