"""Tests for tools/ninja_unit_times.py (stdlib unittest). Run: python3 -I tools/tests/test_ninja_unit_times.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ninja_unit_times import summary, unit_times  # noqa: E402

LOG = """# ninja log v5
0\t1000\t0\tCMakeFiles/vcsnx_aot.dir/x/generated_unit_0001.cpp.o\tabc
10\t3010\t0\tCMakeFiles/vcsnx_aot.dir/x/generated_unit_0002.cpp.o\tdef
20\t520\t0\tCMakeFiles/vcsnx.dir/platform/switch/threads.cpp.o\tghi
4000\t4700\t0\tCMakeFiles/vcsnx_aot.dir/x/generated_unit_0001.cpp.o\tabc
"""


class NinjaUnitTimesTest(unittest.TestCase):
    def test_units_only_and_the_last_build_of_each(self) -> None:
        self.assertEqual(unit_times(LOG), {"0001": 700, "0002": 3000})

    def test_switch_objects_drop_the_cpp(self) -> None:
        log = "# ninja log v5\n0\t900\t0\tCMakeFiles/vcsnx_aot.dir/.cache/codegen/fast/generated_unit_0100.o\tabc\n"
        self.assertEqual(unit_times(log), {"0100": 900})

    def test_summary_has_sums_ratio_and_slowest(self) -> None:
        text = summary({"0001": 1000, "0002": 2000}, {"0001": 1500, "0002": 5000})
        self.assertIn("classic: units=2 sum=3.0 s", text)
        self.assertIn("fast: units=2 sum=6.5 s", text)
        self.assertIn("ratio=2.17", text)
        self.assertIn("0002 fast=5.0 s classic=2.0 s", text)


if __name__ == "__main__":
    unittest.main()
