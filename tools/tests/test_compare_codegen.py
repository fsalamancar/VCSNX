"""Tests for tools/compare_codegen.py (stdlib unittest). Run: python3 -I tools/tests/test_compare_codegen.py"""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from compare_codegen import compare_codegen, main  # noqa: E402


def write(root: Path, name: str, data: str) -> None:
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(data)


def report(rewritten: int, registry: bool, units: int = 234) -> str:
    return json.dumps({"translation_units": units, "rewritten_translation_units": rewritten,
                       "registry_rewritten": registry}, indent=2)


class CompareCodegenTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        base = Path(self._tmp.name)
        self.pub, self.gen = base / "pub", base / "gen"
        for root in (self.pub, self.gen):
            write(root, "generated_unit_0000.cpp", "unit\n")
        write(self.pub, "auto_codegen_report.json", report(1, False))

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_report_counters_of_the_run_are_left_out(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(234, True))
        result = compare_codegen(self.pub, self.gen)
        self.assertTrue(result.matches)
        self.assertIn("auto_codegen_report.json", result.identical)

    def test_any_other_report_difference_counts(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(234, True, units=233))
        self.assertEqual(compare_codegen(self.pub, self.gen).different, ("auto_codegen_report.json",))

    def test_a_unit_byte_difference_counts(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(1, False))
        write(self.gen, "generated_unit_0000.cpp", "unit \n")
        self.assertEqual(compare_codegen(self.pub, self.gen).different, ("generated_unit_0000.cpp",))

    def test_line_maps_are_not_extra_files(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(1, False))
        write(self.gen, "generated_unit_0000.lines", "-\n")
        self.assertTrue(compare_codegen(self.pub, self.gen).matches)

    def test_main_prints_counts_and_exit_status(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(1, False))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = main([str(self.pub), str(self.gen)])
        self.assertEqual(status, 0)
        self.assertIn("identical=2 different=0 missing=0 extra=0", out.getvalue())


if __name__ == "__main__":
    unittest.main()
