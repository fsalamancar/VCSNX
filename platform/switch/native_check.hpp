#pragma once
// Native game functions (vendor/vcs-recomp/profiles/vcs/host/vcs_native_fast_paths.cpp) are checked against the
// generated original: both run from the same input and must leave the same ABI-visible result.

#include "psprecomp/allegrex_context.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace vcsnx {

// "gpr[2] reference=0x... native=0x..." for the first ABI-visible field that differs, or empty. Compared: pc, v0, v1,
// s0-s7, gp, sp, fp, ra, f0 and f20-f31, then RAM at 0x08000000 + offset except the free stack below `input_sp`
// (the original's spill slots). Scratch registers and hi/lo are not part of a function's result; the VFPU registers
// and condition bits are with `vfpu`, for functions whose callers read what they leave in the VFPU.
[[nodiscard]] std::string native_difference(const psprecomp::AllegrexContext &reference,
                                            const psprecomp::AllegrexContext &native,
                                            std::span<const std::uint8_t> reference_ram,
                                            std::span<const std::uint8_t> native_ram, std::uint32_t input_sp,
                                            bool vfpu = false);

}  // namespace vcsnx
