"""Tests for tools/extract_codegen_patches.py (stdlib unittest). Run: python3 -I tools/tests/test_extract_codegen_patches.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from extract_codegen_patches import ExtractError, Owner, Patch, cpp_source, unit_patches  # noqa: E402

GEN = [
    '#include "psprecomp/runtime.hpp"',      # 0
    '#include "generated_units.hpp"',        # 1
    "namespace psprecomp {",                 # 2
    "L_08900000:",                           # 3
    "    a;",                                # 4  piece 0
    "    b1;",                               # 5  piece 1
    "    b2;",                               # 6  piece 1
    "    c;",                                # 7  piece 2
    "}",                                     # 8
]
B = 0x08900000
OWNERS = [None, None, None, None, Owner(B, 0, B), Owner(B, 1, B + 4), Owner(B, 1, B + 4), Owner(B, 2, B + 8), None]


class ExtractTest(unittest.TestCase):
    def test_file_lines_after_the_include_and_the_namespace(self) -> None:
        pub = GEN[:2] + ['#include "vcs_config.hpp"'] + GEN[2:3] + ["static int x;"] + GEN[3:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [
            Patch(7, "Include", 0, 0, 0, '#include "vcs_config.hpp"\n'),
            Patch(7, "Prelude", 0, 0, 0, "static int x;\n"),
        ])

    def test_an_insertion_before_a_piece(self) -> None:
        pub = GEN[:5] + ["    p;"] + GEN[5:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [Patch(7, "Before", B, 1, B + 4, "    p;\n")])

    def test_an_insertion_after_the_last_piece_of_a_block(self) -> None:
        pub = GEN[:8] + ["    p;"] + GEN[8:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [Patch(7, "After", B, 2, B + 8, "    p;\n")])

    def test_a_whole_piece_replaced(self) -> None:
        pub = GEN[:5] + ["    B;"] + GEN[7:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [Patch(7, "Replace", B, 1, B + 4, "    B;\n")])

    def test_half_a_piece_replaced_is_refused(self) -> None:
        pub = GEN[:5] + ["    B1;"] + GEN[6:]
        with self.assertRaises(ExtractError):
            unit_patches(7, GEN, OWNERS, pub)

    def test_the_source_holds_raw_strings(self) -> None:
        source = cpp_source([Patch(7, "Before", B, 1, B + 4, '    f("x");\n')])
        self.assertIn('{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, R"VCSNX(    f("x");\n)VCSNX"},', source)


if __name__ == "__main__":
    unittest.main()
