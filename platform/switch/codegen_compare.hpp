#pragma once
// The Mac comparison build (2026-10-15, fps stage 3): now and then an outer dispatch runs through the classic and the
// fast translated code from the same state, and a difference is logged. These are its pure parts.

#include "psprecomp/allegrex_context.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>

namespace vcsnx {

// Which dispatches to compare: each guest pc at most `per_pc` times, and at most `per_second` a second.
class CompareSampler {
public:
    CompareSampler(std::uint32_t per_pc, std::uint32_t per_second) noexcept : per_pc_(per_pc), per_second_(per_second) {}
    [[nodiscard]] bool take(std::uint32_t pc, long long now_ms);
    [[nodiscard]] std::size_t distinct_pcs() const noexcept { return counts_.size(); }

private:
    std::uint32_t per_pc_;
    std::uint32_t per_second_;
    std::unordered_map<std::uint32_t, std::uint32_t> counts_;
    long long second_start_ms_{-1000000};
    std::uint32_t this_second_{};
};

// "gpr[4] classic=0x... fast=0x..." for the first field that differs (gpr, hi, lo, pc, fpr, fcr31, vfpu, vfpu_ctrl,
// then RAM at 0x08000000 + offset, then VRAM at 0x04000000 + offset, as the aligned word), or empty.
[[nodiscard]] std::string first_difference(const psprecomp::AllegrexContext &classic, const psprecomp::AllegrexContext &fast,
                                           std::span<const std::uint8_t> classic_ram, std::span<const std::uint8_t> fast_ram,
                                           std::span<const std::uint8_t> classic_vram, std::span<const std::uint8_t> fast_vram);

}  // namespace vcsnx
