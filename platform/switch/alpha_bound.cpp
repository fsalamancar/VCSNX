// The no-discard rule (alpha_bound.hpp): a lower bound on psp_ge.frag's alpha, rounded like the shader.
#include "alpha_bound.hpp"

#include <algorithm>
#include <cmath>

namespace vcsnx::alpha {

bool alpha_test_never_fails(const AlphaTestInputs &in) noexcept {
    if (!in.test_enabled) return true;
    const std::uint32_t function = in.function & 7u;
    if (function == 1u) return true;  // ALWAYS
    if ((in.mask & 0xFFu) != 0xFFu || (function != 6u && function != 7u)) return false;
    const float vertex = static_cast<float>(in.vertex_min_alpha) / 255.0f;
    const float texture = static_cast<float>(in.texture_min_alpha) / 255.0f;
    float alpha = vertex;
    if (in.textured) {
        switch (in.texture_function & 7u) {
        case 0u: case 2u: case 4u: alpha = in.use_alpha ? vertex * texture : vertex; break;  // modulate, blend, add
        case 3u: alpha = in.use_alpha ? texture : vertex; break;                              // replace
        default: break;  // decal and the reserved functions keep the vertex alpha
        }
    }
    const float lowered = std::clamp(alpha - kMargin, 0.0f, 1.0f);
    const auto bound = static_cast<std::uint32_t>(std::floor(lowered * 255.0f + 0.5f));
    const std::uint32_t reference = in.reference & 0xFFu;
    return function == 6u ? bound > reference : bound >= reference;
}

std::uint8_t texture_min_alpha(std::span<const std::byte> rgba8) noexcept {
    if (rgba8.size() < 4u) return 0u;
    std::uint8_t smallest = 255u;
    for (std::size_t i = 3u; i < rgba8.size(); i += 4u) {
        smallest = std::min(smallest, std::to_integer<std::uint8_t>(rgba8[i]));
        if (smallest == 0u) break;
    }
    return smallest;
}

namespace {

template <typename Read>
AlphaRange scan(std::span<const std::byte> vertices, std::size_t stride, std::size_t offset, Read read) noexcept {
    AlphaRange range;
    if (stride == 0u) return range;
    for (std::size_t at = offset; at < vertices.size(); at += stride) {
        const std::uint8_t a = read(at);
        range.min = std::min(range.min, a);
        range.max = std::max(range.max, a);
        if (range.min == 0u && range.max == 255u) break;  // nothing left to learn
    }
    return range;
}

} // namespace

AlphaRange alpha_range_of_bytes(std::span<const std::byte> vertices, std::size_t stride, std::size_t offset) noexcept {
    return scan(vertices, stride, offset,
                [&](std::size_t at) { return std::to_integer<std::uint8_t>(vertices[at]); });
}

AlphaRange alpha_range_of_5551(std::span<const std::byte> vertices, std::size_t stride, std::size_t offset) noexcept {
    // The u16's high byte (offset + 1) holds bits 8-15; bit 15 is its bit 7.
    return scan(vertices, stride, offset + 1u, [&](std::size_t at) {
        return (std::to_integer<std::uint8_t>(vertices[at]) & 0x80u) != 0u ? std::uint8_t{255u} : std::uint8_t{0u};
    });
}

std::uint8_t lit_min_alpha(AlphaRange range, bool affine, float mul_a, float add_a) noexcept {
    if (range.empty()) return 255u;
    if (!affine) return range.min;
    const auto lit = [&](std::uint8_t a) {
        const float x = std::clamp(static_cast<float>(a) / 255.0f * mul_a + add_a, 0.0f, 1.0f);
        return static_cast<int>(std::floor(x * 255.0f));
    };
    const int smallest = std::min(lit(range.min), lit(range.max)) - 1;  // one step for CPU/GPU rounding
    return static_cast<std::uint8_t>(std::max(smallest, 0));
}

} // namespace vcsnx::alpha
