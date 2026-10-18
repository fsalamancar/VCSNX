"""Compare vcsnx_codegen's --classic output with PSPRecomp's published corpus (fps stage 3, stdlib only).

Usage: python3 -I tools/compare_codegen.py <published dir> <classic dir>
Every file must be byte-identical, except auto_codegen_report.json: its rewritten_translation_units and
registry_rewritten count what the output folder already held, so they are left out. Line maps
(generated_unit_XXXX.lines, from --line-map) in the classic folder are not extra files.
Exit status: 0 when they match, 1 when not, 2 when an argument is not a directory.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from compare_trees import TreeDiff, compare_trees  # noqa: E402

REPORT = "auto_codegen_report.json"
RUN_DEPENDENT = ("rewritten_translation_units", "registry_rewritten")


def _report_matches(reference: Path, candidate: Path) -> bool:
    try:
        ref = json.loads(reference.read_text())
        cand = json.loads(candidate.read_text())
    except (OSError, json.JSONDecodeError):
        return False
    for key in RUN_DEPENDENT:
        ref.pop(key, None)
        cand.pop(key, None)
    return ref == cand


def compare_codegen(published: Path, classic: Path) -> TreeDiff:
    """compare_trees(), with the report's run-dependent counters and the line maps left out."""
    result = compare_trees(published, classic)
    identical = list(result.identical)
    different: list[str] = []
    for name in result.different:
        if name == REPORT and _report_matches(published / name, classic / name):
            identical.append(name)
        else:
            different.append(name)
    extra = tuple(name for name in result.extra if not name.endswith(".lines"))
    return TreeDiff(identical=tuple(sorted(identical)), different=tuple(different),
                    missing=result.missing, extra=extra)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Compare vcsnx_codegen --classic output with the published corpus.")
    parser.add_argument("published", type=Path)
    parser.add_argument("classic", type=Path)
    args = parser.parse_args(argv)
    for directory in (args.published, args.classic):
        if not directory.is_dir():
            print(f"not a directory: {directory}", file=sys.stderr)
            return 2
    result = compare_codegen(args.published, args.classic)
    print(f"identical={len(result.identical)} different={len(result.different)} "
          f"missing={len(result.missing)} extra={len(result.extra)}")
    for label, names in (("different", result.different), ("missing", result.missing), ("extra", result.extra)):
        for name in names:
            print(f"{label}: {name}")
    return 0 if result.matches else 1


if __name__ == "__main__":
    sys.exit(main())
