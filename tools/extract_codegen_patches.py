"""Upstream's hand edits to its published corpus, as vcsnx_codegen patches (fps stage 3, stdlib only).

Usage: python3 -I tools/extract_codegen_patches.py <published dir> <unpatched dir> <output .cpp>
<unpatched dir> is `vcsnx_codegen <EBOOT> --classic <dir> --no-patches --line-map`: beside each
generated_unit_XXXX.cpp, generated_unit_XXXX.lines names the piece that wrote every line ("-" for none, else
"<block hex> <piece> <pc hex>"). Each difference must be an insertion after the file's generated_units include or
its namespace line, an insertion between pieces, or the replacement of whole pieces' lines by one patch; anything
else stops the tool with the line numbers, to be handled by hand.
"""
from __future__ import annotations

import argparse
import difflib
import sys
from dataclasses import dataclass
from pathlib import Path

INCLUDE_ANCHOR = '#include "generated_units.hpp"'
PRELUDE_ANCHOR = "namespace psprecomp {"
DELIMITER = "VCSNX"


class ExtractError(Exception):
    """A difference that is not one of the patch shapes vcsnx_codegen applies."""


@dataclass(frozen=True)
class Owner:
    block: int
    index: int
    pc: int


@dataclass(frozen=True)
class Patch:
    unit: int
    op: str
    block: int
    index: int
    pc: int
    text: str


def read_owners(path: Path) -> list[Owner | None]:
    owners: list[Owner | None] = []
    for line in path.read_text().splitlines():
        if line == "-":
            owners.append(None)
            continue
        block, index, pc = line.split()
        owners.append(Owner(int(block, 16), int(index), int(pc, 16)))
    return owners


def _starts_piece(owners: list[Owner | None], i: int) -> bool:
    return i < len(owners) and owners[i] is not None and (i == 0 or owners[i - 1] != owners[i])


def _ends_piece(owners: list[Owner | None], i: int) -> bool:
    return 0 <= i < len(owners) and owners[i] is not None and (i + 1 == len(owners) or owners[i + 1] != owners[i])


def unit_patches(unit: int, generated: list[str], owners: list[Owner | None], published: list[str]) -> list[Patch]:
    """The patches that turn `generated` (with its line owners) into `published`."""
    if len(generated) != len(owners):
        raise ExtractError(f"unit {unit:04d}: {len(generated)} lines but {len(owners)} owners")
    patches: list[Patch] = []
    matcher = difflib.SequenceMatcher(None, generated, published, autojunk=False)
    for tag, i1, i2, j1, j2 in matcher.get_opcodes():
        if tag == "equal":
            continue
        text = "".join(line + "\n" for line in published[j1:j2])
        where = f"unit {unit:04d} lines {i1 + 1}-{i2} (published {j1 + 1}-{j2})"
        if tag == "insert":
            previous = generated[i1 - 1] if i1 > 0 else ""
            if previous == INCLUDE_ANCHOR:
                patches.append(Patch(unit, "Include", 0, 0, 0, text))
            elif previous == PRELUDE_ANCHOR:
                patches.append(Patch(unit, "Prelude", 0, 0, 0, text))
            elif _starts_piece(owners, i1):
                owner = owners[i1]
                patches.append(Patch(unit, "Before", owner.block, owner.index, owner.pc, text))
            elif _ends_piece(owners, i1 - 1):
                owner = owners[i1 - 1]
                patches.append(Patch(unit, "After", owner.block, owner.index, owner.pc, text))
            else:
                raise ExtractError(f"{where}: an insertion inside a piece")
            continue
        # replace / delete: whole lines of exactly one piece
        span = owners[i1:i2]
        first = span[0]
        if first is None or any(owner != first for owner in span) or not _starts_piece(owners, i1) \
                or not _ends_piece(owners, i2 - 1):
            raise ExtractError(f"{where}: a {tag} that is not one whole piece")
        patches.append(Patch(unit, "Replace", first.block, first.index, first.pc, text))
    return patches


def cpp_source(patches: list[Patch]) -> str:
    """upstream_patches.cpp for `patches`."""
    lines = [
        "// Upstream's hand edits to its published generated corpus (PSPRecomp f6e7d41, MIT: LICENSE.upstream),",
        "// written by tools/extract_codegen_patches.py. vcsnx_codegen applies them in both modes. Do not edit by hand.",
        '#include "patches.hpp"',
        "",
        "namespace vcsnx::codegen {",
        "",
        "const std::vector<Patch> &upstream_patches() {",
        "    static const std::vector<Patch> patches = {",
    ]
    for p in patches:
        if f"){DELIMITER}\"" in p.text:
            raise ExtractError(f"unit {p.unit:04d}: the patch text holds the raw-string delimiter")
        lines.append(f'        {{{p.unit}u, PatchOp::{p.op}, 0x{p.block:08X}u, {p.index}u, 0x{p.pc:08X}u, '
                     f'R"{DELIMITER}({p.text}){DELIMITER}"}},')
    lines += ["    };", "    return patches;", "}", "", "}  // namespace vcsnx::codegen", ""]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Extract upstream's hand edits as vcsnx_codegen patches.")
    parser.add_argument("published", type=Path)
    parser.add_argument("unpatched", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args(argv)
    patches: list[Patch] = []
    try:
        for published in sorted(args.published.glob("generated_unit_*.cpp")):
            generated = args.unpatched / published.name
            unit = int(published.stem.rsplit("_", 1)[1])
            gen_lines = generated.read_text().splitlines()
            pub_lines = published.read_text().splitlines()
            if gen_lines == pub_lines:
                continue
            found = unit_patches(unit, gen_lines, read_owners(generated.with_suffix(".lines")), pub_lines)
            print(f"unit {unit:04d}: {len(found)} patches")
            patches += found
    except ExtractError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    args.output.write_text(cpp_source(patches))
    print(f"wrote {len(patches)} patches to {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
