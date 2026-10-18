#include "patches.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <map>

namespace vcsnx::codegen {
namespace {

Piece patch_piece(const Piece &anchor, const char *text) {
    Piece piece;
    piece.kind = PieceKind::Code;
    piece.pc = anchor.pc;
    piece.text = text;
    piece.conditional = anchor.conditional;
    piece.patched = true;
    return piece;
}

std::string where(std::uint32_t bucket, const Patch &patch) {
    return "patch for unit " + std::to_string(bucket) + " at " + label_name(patch.block) + " piece " +
           std::to_string(patch.index);
}

bool piece_patch(const Patch &patch) {
    return patch.op == PatchOp::Before || patch.op == PatchOp::After || patch.op == PatchOp::Replace;
}

}  // namespace

void apply_patches(UnitIr &unit, std::uint32_t bucket, const std::vector<Patch> &patches) {
    std::map<std::uint32_t, std::vector<const Patch *>> by_block;
    for (const Patch &patch : patches)
        if (patch.unit == bucket && piece_patch(patch)) by_block[patch.block].push_back(&patch);
    for (const auto &[label, list] : by_block) {
        const auto block = std::find_if(unit.blocks.begin(), unit.blocks.end(),
                                        [label = label](const Block &b) { return b.label == label; });
        if (block == unit.blocks.end()) throw psprecomp::Error(where(bucket, *list.front()) + ": no such block");
        const std::vector<Piece> &old = block->pieces;
        for (const Patch *patch : list) {
            if (patch->index >= old.size() || old[patch->index].pc != patch->pc)
                throw psprecomp::Error(where(bucket, *patch) + ": the anchor is not at " + psprecomp::hex32(patch->pc));
            if (patch->op == PatchOp::Replace && old[patch->index].kind != PieceKind::Code)
                throw psprecomp::Error(where(bucket, *patch) + ": only Code pieces can be replaced");
        }
        std::vector<Piece> pieces;
        for (std::size_t i = 0; i < old.size(); ++i) {
            for (const Patch *patch : list)
                if (patch->op == PatchOp::Before && patch->index == i) pieces.push_back(patch_piece(old[i], patch->text));
            Piece current = old[i];
            for (const Patch *patch : list) {
                if (patch->op != PatchOp::Replace || patch->index != i) continue;
                current.text = patch->text;
                current.fast_text.clear();
                current.patched = true;
            }
            pieces.push_back(std::move(current));
            for (const Patch *patch : list)
                if (patch->op == PatchOp::After && patch->index == i) pieces.push_back(patch_piece(old[i], patch->text));
        }
        block->pieces = std::move(pieces);
    }
}

std::string patch_lines(std::uint32_t bucket, PatchOp op, const std::vector<Patch> &patches) {
    std::string text;
    for (const Patch &patch : patches)
        if (patch.unit == bucket && patch.op == op) text += patch.text;
    return text;
}

}  // namespace vcsnx::codegen
