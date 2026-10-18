#include "native_check.hpp"

#include <array>
#include <bit>
#include <cstdio>

namespace vcsnx {
namespace {

constexpr std::uint32_t kRamBase = 0x08000000u;
// The original's spill slots below the caller's sp; no game function of interest has a bigger frame.
constexpr std::uint32_t kFreeStackBytes = 64u * 1024u;
// v0 v1, s0-s7, gp sp fp ra.
constexpr std::array<std::size_t, 14> kAbiGprs{2u, 3u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 28u, 29u, 30u, 31u};

std::string field(const char *name, std::size_t index, std::uint32_t reference, std::uint32_t native) {
    char text[96];
    if (index == static_cast<std::size_t>(-1))
        std::snprintf(text, sizeof(text), "%s reference=0x%08X native=0x%08X", name, reference, native);
    else
        std::snprintf(text, sizeof(text), "%s[%zu] reference=0x%08X native=0x%08X", name, index, reference, native);
    return text;
}

std::uint32_t word_at(std::span<const std::uint8_t> bytes, std::size_t offset) {
    std::uint32_t value = 0u;
    for (std::size_t k = 0; k < 4u && offset + k < bytes.size(); ++k)
        value |= static_cast<std::uint32_t>(bytes[offset + k]) << (8u * k);
    return value;
}

}  // namespace

std::string native_difference(const psprecomp::AllegrexContext &reference, const psprecomp::AllegrexContext &native,
                              std::span<const std::uint8_t> reference_ram, std::span<const std::uint8_t> native_ram,
                              std::uint32_t input_sp, bool vfpu) {
    constexpr auto none = static_cast<std::size_t>(-1);
    if (reference.pc != native.pc) return field("pc", none, reference.pc, native.pc);
    for (const std::size_t i : kAbiGprs)
        if (reference.gpr[i] != native.gpr[i]) return field("gpr", i, reference.gpr[i], native.gpr[i]);
    for (std::size_t i = 0; i < reference.fpr.size(); ++i) {
        if (i != 0u && i < 20u) continue;
        const auto x = std::bit_cast<std::uint32_t>(reference.fpr[i]), y = std::bit_cast<std::uint32_t>(native.fpr[i]);
        if (x != y) return field("fpr", i, x, y);
    }
    for (std::size_t i = 0; vfpu && i < reference.vfpu.size(); ++i) {
        const auto x = std::bit_cast<std::uint32_t>(reference.vfpu[i]), y = std::bit_cast<std::uint32_t>(native.vfpu[i]);
        if (x != y) return field("vfpu", i, x, y);
    }
    for (std::size_t i = 0; vfpu && i < reference.vfpu_ctrl.size(); ++i)
        if (reference.vfpu_ctrl[i] != native.vfpu_ctrl[i])
            return field("vfpu_ctrl", i, reference.vfpu_ctrl[i], native.vfpu_ctrl[i]);
    if (reference_ram.size() != native_ram.size()) return "ram sizes differ";
    const std::size_t free_end = input_sp > kRamBase ? input_sp - kRamBase : 0u;
    const std::size_t free_start = free_end > kFreeStackBytes ? free_end - kFreeStackBytes : 0u;
    for (std::size_t i = 0; i < reference_ram.size(); ++i) {
        if (reference_ram[i] == native_ram[i] || (i >= free_start && i < free_end)) continue;
        const std::size_t aligned = i & ~static_cast<std::size_t>(3u);
        char text[96];
        std::snprintf(text, sizeof(text), "ram 0x%08X reference=0x%08X native=0x%08X",
                      kRamBase + static_cast<std::uint32_t>(aligned), word_at(reference_ram, aligned),
                      word_at(native_ram, aligned));
        return text;
    }
    return {};
}

}  // namespace vcsnx
