#pragma once
// Which PSP registers each piece of a unit reads and writes, and what --fast must read from ctx and write back
// (2026-10-15, fps stage 3). Registers: 0-31 GPR ($zero never tracked), 32-63 FPR, 64 HI, 65 LO. The VFPU and
// fcr31 stay in ctx and are not tracked.

#include "unit_ir.hpp"

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace vcsnx::codegen {

using RegSet = std::bitset<66>;
inline constexpr std::size_t kFprBase = 32u;
inline constexpr std::size_t kHi = 64u;
inline constexpr std::size_t kLo = 65u;

struct PieceFlow {
    RegSet uses;                         // read (or may be read) by the piece
    RegSet kills;                        // always written first: a single unconditional assignment
    RegSet writes;                       // may be written
    std::vector<std::uint32_t> gotos;    // "goto L_x;" inside the text (hooks and patches)
    bool exits{};                        // "return;" inside a Code piece's text
};

// From the piece's text (its fast_text when it has one). Throws psprecomp::Error on what it cannot account for: an
// unknown ctx member, ctx passed whole or its address taken outside a call piece, ctx.pc outside a transfer piece,
// a Runtime call other than memory(), unsupported() and arithmetic_overflow() in Code or Scaffold, a Scaffold that
// writes a register, or a Code piece that writes registers and returns without an @@EXIT_STORE@@ mark.
[[nodiscard]] PieceFlow piece_flow(const Piece &piece);

struct UnitFlow {
    std::map<std::uint32_t, RegSet> live_in;          // per label: read from ctx when a dispatcher or a call enters it
                                                      // (a jal into the unit is a call: registers go through ctx)
    std::vector<std::vector<RegSet>> dirty_before;    // [block][piece]: written back to ctx at that piece if it leaves
};

// Throws psprecomp::Error when a jump names a label that is not in the unit.
[[nodiscard]] UnitFlow analyze_unit(const UnitIr &unit);

}  // namespace vcsnx::codegen
