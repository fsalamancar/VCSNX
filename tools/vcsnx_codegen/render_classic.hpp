#pragma once
// The original generator's text for a unit, byte for byte, before the text passes (2026-10-15, fps stage 3).

#include "unit_ir.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace vcsnx::codegen {

// Who wrote one line of render_classic()'s text: a piece (its block's label and index), or nobody (piece -1).
struct LineOwner {
    std::uint32_t block{};
    int piece{-1};
    std::uint32_t pc{};
};

// The entry table, the entry function's head and dispatcher, each block, the plain wrapper. `owners`, when given,
// gets one entry per line of the text. With `fast_mul` (--fast), mul.s takes its fast text (no infinity test).
[[nodiscard]] std::string render_classic(const UnitIr &unit, std::vector<LineOwner> *owners = nullptr,
                                         bool fast_mul = false);

// The parts render_fast() shares.
[[nodiscard]] std::map<std::uint32_t, std::uint32_t> entry_ids(const UnitIr &unit);   // label -> case id (1..N)
[[nodiscard]] std::string entry_head(const UnitIr &unit);       // table, signature, the four locals
[[nodiscard]] std::string dispatch_open(const UnitIr &unit);    // LOCAL_DISPATCH up to "switch (entry_id) {"
[[nodiscard]] std::string dispatch_close();                     // the default arm and the closing braces
[[nodiscard]] std::string unit_wrapper(const UnitIr &unit);     // recomp_unit_XXXX(Runtime &, AllegrexContext &)

}  // namespace vcsnx::codegen
