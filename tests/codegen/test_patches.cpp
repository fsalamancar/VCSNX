// Upstream's hand edits applied to a unit's pieces (tools/vcsnx_codegen/patches.hpp).
#include "patches.hpp"
#include "test_support.hpp"

#include "psprecomp/common.hpp"

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

Piece code(std::uint32_t pc, const char *text, bool conditional = false) {
    Piece piece;
    piece.kind = PieceKind::Code;
    piece.pc = pc;
    piece.text = text;
    piece.conditional = conditional;
    piece.instruction = true;
    return piece;
}

UnitIr unit() {
    UnitIr ir;
    ir.name = "recomp_unit_0007";
    ir.entry_labels = {0x08900000u};
    Block block;
    block.label = 0x08900000u;
    block.pieces = {code(0x08900000u, "    a;\n"), code(0x08900004u, "    b;\n", true), code(0x08900008u, "    c;\n")};
    block.pieces[1].fast_text = "    fast b;\n";
    ir.blocks.push_back(block);
    return ir;
}

std::string texts(const UnitIr &ir) {
    std::string out;
    for (const Piece &piece : ir.blocks[0].pieces) out += piece.text;
    return out;
}

bool throws(const std::vector<Patch> &patches) {
    UnitIr ir = unit();
    try {
        apply_patches(ir, 7u, patches);
    } catch (const psprecomp::Error &) {
        return true;
    }
    return false;
}

}  // namespace

int main() {
    return vcsnx_test::run({
        {"before, after and replace land where they say, in order", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u,
                           {{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, "    p1;\n"},
                            {7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, "    p2;\n"},
                            {7u, PatchOp::After, 0x08900000u, 1u, 0x08900004u, "    p3;\n"},
                            {7u, PatchOp::After, 0x08900000u, 1u, 0x08900004u, "    p4;\n"},
                            {7u, PatchOp::Replace, 0x08900000u, 2u, 0x08900008u, "    C;\n"}});
             require(texts(ir) == "    a;\n    p1;\n    p2;\n    b;\n    p3;\n    p4;\n    C;\n", texts(ir));
         }},
        {"an inserted piece takes its anchor's pc and condition", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u, {{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, "    p;\n"}});
             const Piece &p = ir.blocks[0].pieces[1];
             require(p.kind == PieceKind::Code && p.pc == 0x08900004u && p.conditional && p.patched && !p.instruction, "piece");
         }},
        {"a replaced piece drops its fast text", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u, {{7u, PatchOp::Replace, 0x08900000u, 1u, 0x08900004u, "    B;\n"}});
             require(ir.blocks[0].pieces[1].fast_text.empty() && ir.blocks[0].pieces[1].patched, "fast text");
         }},
        {"other units' patches are left alone", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u, {{8u, PatchOp::Before, 0x08900000u, 0u, 0x08900000u, "    p;\n"}});
             require(ir.blocks[0].pieces.size() == 3u, "untouched");
         }},
        {"a moved anchor stops the generator", [] {
             require(throws({{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900008u, "    p;\n"}}), "wrong pc");
             require(throws({{7u, PatchOp::After, 0x08900000u, 9u, 0x08900004u, "    p;\n"}}), "no such piece");
             require(throws({{7u, PatchOp::Before, 0x08A00000u, 0u, 0x08900000u, "    p;\n"}}), "no such block");
         }},
        {"file lines come out in order", [] {
             const std::vector<Patch> patches{{7u, PatchOp::Include, 0u, 0u, 0u, "#include \"a.hpp\"\n"},
                                              {7u, PatchOp::Prelude, 0u, 0u, 0u, "static int x;\n"},
                                              {7u, PatchOp::Include, 0u, 0u, 0u, "#include \"b.hpp\"\n"}};
             require(patch_lines(7u, PatchOp::Include, patches) == "#include \"a.hpp\"\n#include \"b.hpp\"\n", "include");
             require(patch_lines(7u, PatchOp::Prelude, patches) == "static int x;\n", "prelude");
         }},
    });
}
