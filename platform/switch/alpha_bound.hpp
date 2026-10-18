#pragma once
// When psp_ge.frag's alpha test can never discard (docs/superpowers/specs/2026-10-17-no-discard-design.md §3.2-3.3):
// a lower bound on the alpha the shader compares, from a texture's smallest texel alpha and a draw's smallest vertex
// alpha. The rule only answers "never fails" when it can prove it; anything unknown answers no.

#include <cstddef>
#include <cstdint>
#include <span>

namespace vcsnx::alpha {

// The draw's alpha test and what feeds the alpha it compares (apply_texture_function in psp_ge.frag).
struct AlphaTestInputs {
    bool test_enabled{false};
    std::uint32_t function{0u};   // GE alpha function: 0 never, 1 always, 2 ==, 3 !=, 4 <, 5 <=, 6 >, 7 >=
    std::uint32_t reference{0u};  // 0-255
    std::uint32_t mask{0xFFu};    // 0-255
    bool textured{false};
    std::uint32_t texture_function{0u};  // GE 0-7: 0 modulate, 1 decal, 2 blend, 3 replace, 4 add
    bool use_alpha{false};
    std::uint8_t texture_min_alpha{0u};  // smallest texel alpha of the bound texture; 0 = unknown
    std::uint8_t vertex_min_alpha{0u};   // smallest vertex alpha the vertex shader outputs
};

// The smallest and largest alpha among a draw's vertices; empty while min > max.
struct AlphaRange {
    std::uint8_t min{255u};
    std::uint8_t max{0u};
    [[nodiscard]] bool empty() const noexcept { return min > max; }
};

// Lowers the bound before it is rounded like the shader: covers interpolation and filtering rounding, and is less
// than half a step, so the rounding still lands on the right integer.
inline constexpr float kMargin = 1.0f / 1024.0f;

[[nodiscard]] bool alpha_test_never_fails(const AlphaTestInputs &in) noexcept;
// Smallest alpha byte of an RGBA8 image (every fourth byte from index 3); 0 for an empty image.
[[nodiscard]] std::uint8_t texture_min_alpha(std::span<const std::byte> rgba8) noexcept;
// The alpha byte at `offset` of each `stride`-byte vertex (GeGpuVertex::rgba's byte 3).
[[nodiscard]] AlphaRange alpha_range_of_bytes(std::span<const std::byte> vertices, std::size_t stride,
                                              std::size_t offset) noexcept;
// The 5551 colour's alpha bit (bit 15 of the little-endian u16 at `offset`) as 0 or 255.
[[nodiscard]] AlphaRange alpha_range_of_5551(std::span<const std::byte> vertices, std::size_t stride,
                                             std::size_t offset) noexcept;
// The smallest alpha the vertex shader outputs for vertices in `range`: the range's min without lighting; with
// affine lighting, floor(clamp(a / 255 * mul_a + add_a, 0, 1) * 255) at both ends (it is monotone), minus one step
// for CPU/GPU rounding. 255 for an empty range.
[[nodiscard]] std::uint8_t lit_min_alpha(AlphaRange range, bool affine, float mul_a, float add_a) noexcept;

} // namespace vcsnx::alpha
