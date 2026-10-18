#pragma once
// The bloom's glow on the CPU (docs/superpowers/specs/2026-10-17-cheaper-post-design.md §3.1, §4): today's single
// pass (shaders/bloom.frag) and the three passes that replace it (bloom_bright, bloom_horizontal, bloom_vertical), so
// their difference is measured before any shader runs. Both follow the GPU's arithmetic: clamp-to-edge bilinear taps,
// RGBA16F intermediates, RGBA8 output.

#include <cstdint>
#include <vector>

namespace vcsnx::bloom {

// An RGBA8 frame, rows top to bottom.
struct Frame {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint8_t> rgba;
};

struct GlowParams {
    float threshold{0.8f};
    float intensity{0.6f};
};

// The glow image, (width / 4) x (height / 4) RGBA8, as bloom.frag computes it.
[[nodiscard]] std::vector<std::uint8_t> glow_single_pass(const Frame &frame, const GlowParams &params);
// The same glow from the three passes.
[[nodiscard]] std::vector<std::uint8_t> glow_three_passes(const Frame &frame, const GlowParams &params);
// The three passes reproduce bloom.frag's tap positions only when the glow is exactly a quarter of the frame.
[[nodiscard]] bool three_passes_supported(std::uint32_t width, std::uint32_t height) noexcept;

}  // namespace vcsnx::bloom
