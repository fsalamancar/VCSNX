#include "bloom_model.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vcsnx::bloom {
namespace {

constexpr std::array<float, 5> kWeights{0.06136f, 0.24477f, 0.38774f, 0.24477f, 0.06136f};
constexpr std::array<float, 3> kTint{1.0f, 0.93f, 0.97f};

struct Rgb {
    float r{}, g{}, b{};
};

Rgb texel(const Frame &f, int x, int y) {
    x = std::clamp(x, 0, static_cast<int>(f.width) - 1);
    y = std::clamp(y, 0, static_cast<int>(f.height) - 1);
    const std::size_t i = (static_cast<std::size_t>(y) * f.width + static_cast<std::size_t>(x)) * 4u;
    return {f.rgba[i] / 255.0f, f.rgba[i + 1] / 255.0f, f.rgba[i + 2] / 255.0f};
}

// A clamp-to-edge bilinear tap at full-resolution coordinate (x, y); texel edges sit at integers.
Rgb bilinear(const Frame &f, float x, float y) {
    const float tx = x - 0.5f, ty = y - 0.5f;
    const float fx = std::floor(tx), fy = std::floor(ty);
    const float ax = tx - fx, ay = ty - fy;
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const Rgb a = texel(f, x0, y0), b = texel(f, x0 + 1, y0), c = texel(f, x0, y0 + 1), d = texel(f, x0 + 1, y0 + 1);
    const auto lerp = [](float p, float q, float t) { return p + (q - p) * t; };
    return {lerp(lerp(a.r, b.r, ax), lerp(c.r, d.r, ax), ay), lerp(lerp(a.g, b.g, ax), lerp(c.g, d.g, ax), ay),
            lerp(lerp(a.b, b.b, ax), lerp(c.b, d.b, ax), ay)};
}

// bloom.frag's bright_pass.
Rgb bright(Rgb c, float threshold) {
    const float l = c.r * 0.2126f + c.g * 0.7152f + c.b * 0.0722f;
    const float w = std::clamp(std::max(l - threshold, 0.0f) / std::max(1.0f - threshold, 1.0e-4f), 0.0f, 1.0f);
    return {c.r * w, c.g * w, c.b * w};
}

// What an RGBA16F attachment keeps.
float half(float v) { return static_cast<float>(static_cast<_Float16>(v)); }
Rgb half(Rgb c) { return {half(c.r), half(c.g), half(c.b)}; }

void add(Rgb &sum, Rgb c, float weight) {
    sum.r += c.r * weight;
    sum.g += c.g * weight;
    sum.b += c.b * weight;
}

std::uint8_t unorm8(float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }

void store(std::vector<std::uint8_t> &out, std::size_t pixel, Rgb sum, float intensity) {
    out[pixel * 4u] = unorm8(sum.r * intensity * kTint[0]);
    out[pixel * 4u + 1u] = unorm8(sum.g * intensity * kTint[1]);
    out[pixel * 4u + 2u] = unorm8(sum.b * intensity * kTint[2]);
    out[pixel * 4u + 3u] = 255u;
}

}  // namespace

bool three_passes_supported(std::uint32_t width, std::uint32_t height) noexcept {
    return width >= 4u && height >= 4u && width % 4u == 0u && height % 4u == 0u;
}

std::vector<std::uint8_t> glow_single_pass(const Frame &f, const GlowParams &p) {
    const std::uint32_t gw = std::max(1u, f.width / 4u), gh = std::max(1u, f.height / 4u);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(gw) * gh * 4u);
    for (std::uint32_t j = 0; j < gh; ++j) {
        for (std::uint32_t i = 0; i < gw; ++i) {
            // bloom.frag's v_uv, in full-resolution texels: the glow pixel's centre.
            const float cx = (static_cast<float>(i) + 0.5f) * static_cast<float>(f.width) / static_cast<float>(gw);
            const float cy = (static_cast<float>(j) + 0.5f) * static_cast<float>(f.height) / static_cast<float>(gh);
            Rgb sum{};
            for (int y = -2; y <= 2; ++y)
                for (int x = -2; x <= 2; ++x)
                    add(sum, bright(bilinear(f, cx + 3.0f * static_cast<float>(x), cy + 3.0f * static_cast<float>(y)),
                                    p.threshold),
                        kWeights[static_cast<std::size_t>(x + 2)] * kWeights[static_cast<std::size_t>(y + 2)]);
            store(out, static_cast<std::size_t>(j) * gw + i, sum, p.intensity);
        }
    }
    return out;
}

std::vector<std::uint8_t> glow_three_passes(const Frame &f, const GlowParams &p) {
    const std::uint32_t gw = f.width / 4u, gh = f.height / 4u;
    const std::uint32_t bw = f.width + 5u, bh = f.height + 5u;
    // Bright pass: texel (x, y) of B holds the 2x2 block starting at (x - 5, y - 5), tapped where bloom.frag taps it.
    std::vector<Rgb> b(static_cast<std::size_t>(bw) * bh);
    for (std::uint32_t y = 0; y < bh; ++y)
        for (std::uint32_t x = 0; x < bw; ++x)
            b[static_cast<std::size_t>(y) * bw + x] =
                half(bright(bilinear(f, static_cast<float>(x) - 4.0f, static_cast<float>(y) - 4.0f), p.threshold));
    // Horizontal pass: block 4i + 1 + 3k sits at B column 4i + 6 + 3k; past the right edge, the last column.
    std::vector<Rgb> h(static_cast<std::size_t>(gw) * bh);
    for (std::uint32_t y = 0; y < bh; ++y)
        for (std::uint32_t i = 0; i < gw; ++i) {
            Rgb sum{};
            for (int k = -2; k <= 2; ++k) {
                const std::uint32_t x = std::min(4u * i + static_cast<std::uint32_t>(6 + 3 * k), bw - 1u);
                add(sum, b[static_cast<std::size_t>(y) * bw + x], kWeights[static_cast<std::size_t>(k + 2)]);
            }
            h[static_cast<std::size_t>(y) * gw + i] = half(sum);
        }
    // Vertical pass, into the glow.
    std::vector<std::uint8_t> out(static_cast<std::size_t>(gw) * gh * 4u);
    for (std::uint32_t j = 0; j < gh; ++j)
        for (std::uint32_t i = 0; i < gw; ++i) {
            Rgb sum{};
            for (int l = -2; l <= 2; ++l) {
                const std::uint32_t y = std::min(4u * j + static_cast<std::uint32_t>(6 + 3 * l), bh - 1u);
                add(sum, h[static_cast<std::size_t>(y) * gw + i], kWeights[static_cast<std::size_t>(l + 2)]);
            }
            store(out, static_cast<std::size_t>(j) * gw + i, sum, p.intensity);
        }
    return out;
}

}  // namespace vcsnx::bloom
