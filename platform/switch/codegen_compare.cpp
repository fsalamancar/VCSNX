#include "codegen_compare.hpp"

#include <bit>
#include <cstdio>

namespace vcsnx {
namespace {

std::string field(const char *name, std::size_t index, std::uint32_t classic, std::uint32_t fast) {
    char text[96];
    if (index == static_cast<std::size_t>(-1))
        std::snprintf(text, sizeof(text), "%s classic=0x%08X fast=0x%08X", name, classic, fast);
    else
        std::snprintf(text, sizeof(text), "%s[%zu] classic=0x%08X fast=0x%08X", name, index, classic, fast);
    return text;
}

std::uint32_t word_at(std::span<const std::uint8_t> bytes, std::size_t offset) {
    std::uint32_t value = 0u;
    for (std::size_t k = 0; k < 4u && offset + k < bytes.size(); ++k)
        value |= static_cast<std::uint32_t>(bytes[offset + k]) << (8u * k);
    return value;
}

std::string memory_difference(const char *name, std::uint32_t base, std::span<const std::uint8_t> a,
                              std::span<const std::uint8_t> b) {
    if (a.size() != b.size()) return std::string(name) + " sizes differ";
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        const std::size_t aligned = i & ~static_cast<std::size_t>(3u);
        char text[96];
        std::snprintf(text, sizeof(text), "%s 0x%08X classic=0x%08X fast=0x%08X", name,
                      base + static_cast<std::uint32_t>(aligned), word_at(a, aligned), word_at(b, aligned));
        return text;
    }
    return {};
}

}  // namespace

bool CompareSampler::take(std::uint32_t pc, long long now_ms) {
    if (now_ms - second_start_ms_ >= 1000) {
        second_start_ms_ = now_ms;
        this_second_ = 0u;
    }
    if (this_second_ >= per_second_) return false;
    const auto found = counts_.find(pc);
    if (found != counts_.end() && found->second >= per_pc_) return false;
    ++counts_[pc];
    ++this_second_;
    return true;
}

std::string first_difference(const psprecomp::AllegrexContext &a, const psprecomp::AllegrexContext &b,
                             std::span<const std::uint8_t> ram_a, std::span<const std::uint8_t> ram_b,
                             std::span<const std::uint8_t> vram_a, std::span<const std::uint8_t> vram_b) {
    constexpr auto none = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < a.gpr.size(); ++i)
        if (a.gpr[i] != b.gpr[i]) return field("gpr", i, a.gpr[i], b.gpr[i]);
    if (a.hi != b.hi) return field("hi", none, a.hi, b.hi);
    if (a.lo != b.lo) return field("lo", none, a.lo, b.lo);
    if (a.pc != b.pc) return field("pc", none, a.pc, b.pc);
    for (std::size_t i = 0; i < a.fpr.size(); ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.fpr[i]), y = std::bit_cast<std::uint32_t>(b.fpr[i]);
        if (x != y) return field("fpr", i, x, y);
    }
    if (a.fcr31 != b.fcr31) return field("fcr31", none, a.fcr31, b.fcr31);
    for (std::size_t i = 0; i < a.vfpu.size(); ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.vfpu[i]), y = std::bit_cast<std::uint32_t>(b.vfpu[i]);
        if (x != y) return field("vfpu", i, x, y);
    }
    for (std::size_t i = 0; i < a.vfpu_ctrl.size(); ++i)
        if (a.vfpu_ctrl[i] != b.vfpu_ctrl[i]) return field("vfpu_ctrl", i, a.vfpu_ctrl[i], b.vfpu_ctrl[i]);
    if (std::string ram = memory_difference("ram", 0x08000000u, ram_a, ram_b); !ram.empty()) return ram;
    return memory_difference("vram", 0x04000000u, vram_a, vram_b);
}

}  // namespace vcsnx
