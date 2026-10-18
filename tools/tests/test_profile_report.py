"""tools/profile_report.py: names the functions in a Switch vcsnx_profile.txt from the build's ELF files."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import profile_report as pr  # noqa: E402

NM_RUNTIME = """\
0000000000000100 T render_ge_primitive
0000000000000200 t decode_vertex
0000000000000300 T memcpy
0000000000000400 D some_data
"""
NM_MODULE = """\
0000000000001000 T psprecomp::recomp_unit_0023_entry(psprecomp::Runtime&)
"""
PROFILE = """\
runtime 0x4000000 module 0x8000000
thread ge-worker samples 10
6 r+0x210 r+0x120
3 r+0x110 0x7000
1 0x5 0x6
thread guest samples 4
4 g+0x1010 r+0x310
"""


def test_symbols_are_found_by_the_closest_text_symbol_below() -> None:
    table = pr.parse_nm(NM_RUNTIME)
    assert pr.lookup(table, 0x210) == "decode_vertex"
    assert pr.lookup(table, 0x100) == "render_ge_primitive"
    assert pr.lookup(table, 0x50) is None  # before the first symbol
    assert all(name != "some_data" for _, name in table)  # data symbols are not functions


def test_profile_lines_are_read_per_thread() -> None:
    threads = pr.parse_profile(PROFILE)
    assert [t.name for t in threads] == ["ge-worker", "guest"]
    assert threads[0].samples == 10
    assert threads[0].lines[0] == (6, "r", 0x210, "r", 0x120)
    assert threads[0].lines[2] == (1, "?", 0x5, "?", 0x6)


def test_self_time_and_callers_per_function() -> None:
    symbols = {"r": pr.parse_nm(NM_RUNTIME), "g": pr.parse_nm(NM_MODULE)}
    ge, guest = pr.summarize(pr.parse_profile(PROFILE), symbols)
    assert ge.functions[0] == ("decode_vertex", 6)
    assert ge.functions[1] == ("render_ge_primitive", 3)
    assert ge.callers["decode_vertex"] == {"render_ge_primitive": 6}
    assert ("[outside the runtime and the game]", 1) in ge.functions
    assert guest.functions == [("psprecomp::recomp_unit_0023_entry(psprecomp::Runtime&)", 4)]
    assert guest.callers["psprecomp::recomp_unit_0023_entry(psprecomp::Runtime&)"] == {"memcpy": 4}


STACK_PROFILE = PROFILE + """\
stacks guest samples 5
3 r+0x310 r+0x210 g+0x1010
2 r+0x310 0x7000
"""


def test_wait_stacks_are_read_and_named_innermost_first() -> None:
    symbols = {"r": pr.parse_nm(NM_RUNTIME), "g": pr.parse_nm(NM_MODULE)}
    stacks = pr.parse_stacks(STACK_PROFILE)
    assert [s.name for s in stacks] == ["guest"]
    assert stacks[0].samples == 5
    named = pr.name_stacks(stacks[0], symbols)
    assert named[0] == (3, ["memcpy", "decode_vertex", "psprecomp::recomp_unit_0023_entry(psprecomp::Runtime&)"])
    assert named[1] == (2, ["memcpy", pr.OUTSIDE])
    assert pr.parse_profile(STACK_PROFILE)[1].samples == 4  # the thread lines are unchanged
