#pragma once
// Upstream's hand edits to its published corpus, re-applied by vcsnx_codegen in both modes (2026-10-15, fps stage
// 3). upstream_patches.cpp holds them; tools/extract_codegen_patches.py writes it from the published corpus.

#include "unit_ir.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vcsnx::codegen {

enum class PatchOp {
    Include,   // file lines after #include "generated_units.hpp"
    Prelude,   // file lines after "namespace psprecomp {"
    Before,    // a Code piece before piece `index` of block `block`
    After,     // a Code piece after it
    Replace,   // new text for that Code piece
};

struct Patch {
    std::uint32_t unit{};      // generated_unit_XXXX
    PatchOp op{};
    std::uint32_t block{};     // the block's label (Before, After, Replace)
    std::uint32_t index{};     // the piece, as build_unit_ir() made the block
    std::uint32_t pc{};        // that piece's pc; checked, so an anchor that moved stops the generator
    const char *text{};        // whole lines, each ending in '\n'
};

[[nodiscard]] const std::vector<Patch> &upstream_patches();

// Applies `bucket`'s Before, After and Replace patches. Throws psprecomp::Error when an anchor is not where the
// patch says or a Replace targets a piece that is not Code.
void apply_patches(UnitIr &unit, std::uint32_t bucket, const std::vector<Patch> &patches);

// `bucket`'s Include or Prelude lines, in order.
[[nodiscard]] std::string patch_lines(std::uint32_t bucket, PatchOp op, const std::vector<Patch> &patches);

}  // namespace vcsnx::codegen
