#pragma once
// --fast (2026-10-15, fps stage 3): the classic unit with the PSP registers in locals g1..g31, f0..f31, hi_reg and
// lo_reg. They are read from ctx where a dispatcher enters a label or a call comes back, and written back before
// control leaves the unit (register_flow.hpp says which ones).

#include "register_flow.hpp"
#include "unit_ir.hpp"

#include <string>
#include <utility>
#include <vector>

namespace vcsnx::codegen {

// The unit's text before the text passes, with @@SYNC<n>@@ where registers move; marks[n] = (write back?, which).
struct FastText {
    std::string text;
    std::vector<std::pair<bool, RegSet>> marks;
};

[[nodiscard]] FastText render_fast(const UnitIr &unit, const UnitFlow &flow);

// After lower_unit_text(): ctx.gpr[N] -> gN, ctx.fpr[N] -> fN, ctx.hi / ctx.lo -> hi_reg / lo_reg, then each
// @@SYNC<n>@@ becomes its moves. Throws psprecomp::Error if a register is still reached through ctx another way.
[[nodiscard]] std::string finish_fast_text(const std::string &lowered, const FastText &fast);

}  // namespace vcsnx::codegen
