// The no-discard rule (platform/switch/alpha_bound.hpp) against a CPU copy of psp_ge.frag's alpha path: whenever the
// rule says a draw's alpha test never fails, no texel and vertex alpha it allows may fail the shader's test
// (docs/superpowers/specs/2026-10-17-no-discard-design.md §4.1).
#include "alpha_bound.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

namespace {

using vcsnx::alpha::AlphaRange;
using vcsnx::alpha::AlphaTestInputs;
using vcsnx::alpha::alpha_test_never_fails;
using vcsnx_test::require;

// psp_ge.frag: apply_texture_function's alpha, the clamp, the rounding and alpha_pass with the mask.
bool shader_passes(const AlphaTestInputs &s, float vertex_alpha, float texel_alpha) {
    float a = std::clamp(vertex_alpha, 0.0f, 1.0f);
    if (s.textured) {
        switch (s.texture_function & 7u) {
        case 0u: case 2u: case 4u: a = s.use_alpha ? a * texel_alpha : a; break;
        case 3u: a = s.use_alpha ? texel_alpha : a; break;
        default: break;
        }
    }
    if (!s.test_enabled) return true;
    const auto q = static_cast<std::uint32_t>(std::floor(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f));
    const std::uint32_t mask = s.mask & 0xFFu;
    const std::uint32_t lhs = q & mask;
    const std::uint32_t rhs = s.reference & mask;
    switch (s.function & 7u) {
    case 0u: return false;
    case 1u: return true;
    case 2u: return lhs == rhs;
    case 3u: return lhs != rhs;
    case 4u: return lhs < rhs;
    case 5u: return lhs <= rhs;
    case 6u: return lhs > rhs;
    default: return lhs >= rhs;
    }
}

AlphaTestInputs opaque_greater(std::uint32_t reference) {
    AlphaTestInputs s;
    s.test_enabled = true;
    s.function = 6u;
    s.reference = reference;
    s.textured = true;
    s.texture_function = 0u;
    s.use_alpha = true;
    s.texture_min_alpha = 255u;
    s.vertex_min_alpha = 255u;
    return s;
}

std::vector<std::byte> bytes(std::initializer_list<int> values) {
    std::vector<std::byte> out;
    for (const int v : values) out.push_back(static_cast<std::byte>(v));
    return out;
}

// What the GPU can hand the shader for an input whose smallest value is `min`: a weighted average of four values at
// or above it, lowered by up to 4e-4 for filtering and interpolation rounding.
float sampled(std::mt19937 &rng, std::uint8_t min) {
    std::uniform_int_distribution<int> value(min, 255);
    std::uniform_real_distribution<float> weight(0.0f, 1.0f);
    std::uniform_real_distribution<float> jitter(0.0f, 4e-4f);
    float sum = 0.0f;
    float total = 0.0f;
    for (int i = 0; i < 4; ++i) {
        const int v = (rng() & 1u) != 0u ? min : value(rng);
        const float w = weight(rng);
        sum += w * static_cast<float>(v) / 255.0f;
        total += w;
    }
    return std::max(0.0f, (total > 0.0f ? sum / total : static_cast<float>(min) / 255.0f) - jitter(rng));
}

std::uint8_t extreme_byte(std::mt19937 &rng) {
    static constexpr std::uint8_t kEdges[] = {0u, 1u, 2u, 127u, 128u, 253u, 254u, 255u};
    if ((rng() % 3u) == 0u) return static_cast<std::uint8_t>(rng() & 0xFFu);
    return kEdges[rng() % 8u];
}

void test_off_never_fails() {
    AlphaTestInputs s;
    s.test_enabled = false;
    require(alpha_test_never_fails(s), "alpha test off must never fail");
}

void test_functions() {
    for (std::uint32_t f = 0u; f < 8u; ++f) {
        AlphaTestInputs s = opaque_greater(0u);
        s.function = f;
        const bool expected = f == 1u || f == 6u || f == 7u;
        require(alpha_test_never_fails(s) == expected, "function " + std::to_string(f));
    }
}

void test_mask_other_than_ff_keeps_discard() {
    AlphaTestInputs s = opaque_greater(0u);
    s.mask = 0xF0u;
    require(!alpha_test_never_fails(s), "mask 0xF0 must keep the discard");
}

void test_references() {
    require(alpha_test_never_fails(opaque_greater(0u)), "opaque > 0");
    require(alpha_test_never_fails(opaque_greater(254u)), "opaque > 254");
    require(!alpha_test_never_fails(opaque_greater(255u)), "opaque > 255 can fail");
    AlphaTestInputs s = opaque_greater(255u);
    s.function = 7u;
    require(alpha_test_never_fails(s), "opaque >= 255");
}

void test_unknown_texture_proves_nothing() {
    AlphaTestInputs s = opaque_greater(0u);
    s.texture_min_alpha = 0u;
    require(!alpha_test_never_fails(s), "an unknown texture bound proves nothing for GREATER");
}

void test_tightest_texture_bound() {
    AlphaTestInputs s = opaque_greater(0u);
    s.texture_min_alpha = 1u;
    require(alpha_test_never_fails(s), "texel alpha >= 1 proves > 0");
    s.reference = 1u;
    require(!alpha_test_never_fails(s), "texel alpha >= 1 does not prove > 1");
}

void test_texture_functions() {
    AlphaTestInputs s = opaque_greater(0u);
    s.texture_min_alpha = 0u;  // a cut-out texture
    s.use_alpha = false;
    for (std::uint32_t f : {0u, 2u, 3u, 4u})
        require(alpha_test_never_fails([&] { auto t = s; t.texture_function = f; return t; }()),
                "use-alpha off ignores the texture, function " + std::to_string(f));
    s.use_alpha = true;
    for (std::uint32_t f : {0u, 2u, 3u, 4u})
        require(!alpha_test_never_fails([&] { auto t = s; t.texture_function = f; return t; }()),
                "use-alpha on takes the texture, function " + std::to_string(f));
    for (std::uint32_t f : {1u, 5u, 6u, 7u})
        require(alpha_test_never_fails([&] { auto t = s; t.texture_function = f; return t; }()),
                "decal and the reserved functions keep the vertex alpha, function " + std::to_string(f));
}

void test_untextured_uses_vertex_alpha() {
    AlphaTestInputs s = opaque_greater(0u);
    s.textured = false;
    s.texture_min_alpha = 0u;
    require(alpha_test_never_fails(s), "an untextured draw uses only the vertex alpha");
    s.vertex_min_alpha = 0u;
    require(!alpha_test_never_fails(s), "vertex alpha 0 keeps the discard");
}

void test_texture_min_alpha_scan() {
    require(vcsnx::alpha::texture_min_alpha({}) == 0u, "empty image is unknown");
    const auto img = bytes({9, 9, 9, 200, 9, 9, 9, 17, 9, 9, 9, 255});
    require(vcsnx::alpha::texture_min_alpha(img) == 17u, "smallest alpha byte");
}

void test_vertex_ranges() {
    // stride 4, alpha at offset 3
    const auto rgba = bytes({1, 2, 3, 200, 1, 2, 3, 40, 1, 2, 3, 90});
    const AlphaRange r = vcsnx::alpha::alpha_range_of_bytes(rgba, 4u, 3u);
    require(r.min == 40u && r.max == 200u, "byte range");
    // stride 10, 5551 colour at offset 2: bit 15 = byte 3 bit 7
    const auto packed = bytes({0, 0, 0x00, 0x80, 0, 0, 0, 0, 0, 0,   0, 0, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0});
    const AlphaRange p = vcsnx::alpha::alpha_range_of_5551(packed, 10u, 2u);
    require(p.min == 0u && p.max == 255u, "5551 range");
    const auto opaque = bytes({0, 0, 0x00, 0x80, 0, 0, 0, 0, 0, 0});
    const AlphaRange o = vcsnx::alpha::alpha_range_of_5551(opaque, 10u, 2u);
    require(o.min == 255u && o.max == 255u, "5551 opaque");
    require(vcsnx::alpha::alpha_range_of_bytes({}, 4u, 3u).empty(), "no vertices is empty");
}

void test_lighting() {
    using vcsnx::alpha::lit_min_alpha;
    const AlphaRange opaque{255u, 255u};
    require(lit_min_alpha(opaque, false, 0.0f, 0.0f) == 255u, "no lighting keeps the alpha");
    require(lit_min_alpha(opaque, true, 1.0f, 0.0f) >= 254u, "identity lighting loses at most the safety step");
    require(lit_min_alpha(opaque, true, 0.5f, 0.0f) <= 127u, "affine lighting lowers the bound");
    const AlphaRange both{0u, 255u};
    require(lit_min_alpha(both, true, -1.0f, 1.0f) == 0u, "a decreasing lighting takes the other end");
    require(lit_min_alpha(AlphaRange{}, true, 1.0f, 0.0f) == 255u, "empty range");
}

void test_margin_is_under_half_a_step() {
    require(vcsnx::alpha::kMargin < 0.5f / 255.0f, "margin must be less than half a step");
}

void test_rule_matches_shader_on_random_states() {
    std::mt19937 rng(20261017u);
    int proven = 0;
    for (int n = 0; n < 200000; ++n) {
        AlphaTestInputs s;
        s.test_enabled = (rng() % 5u) != 0u;
        s.function = rng() % 8u;
        s.reference = extreme_byte(rng);
        s.mask = (rng() % 4u) == 0u ? (rng() & 0xFFu) : 0xFFu;
        s.textured = (rng() % 4u) != 0u;
        s.texture_function = rng() % 8u;
        s.use_alpha = (rng() % 3u) != 0u;
        s.texture_min_alpha = extreme_byte(rng);
        s.vertex_min_alpha = extreme_byte(rng);
        if (!alpha_test_never_fails(s)) continue;
        if (s.test_enabled && (s.function & 7u) != 1u) ++proven;
        for (int k = 0; k < 8; ++k) {
            const float vertex = sampled(rng, s.vertex_min_alpha);
            const float texel = sampled(rng, s.texture_min_alpha);
            if (!shader_passes(s, vertex, texel))
                require(false, "proven state fails: function " + std::to_string(s.function) + " ref " +
                               std::to_string(s.reference) + " texfn " + std::to_string(s.texture_function) +
                               " tmin " + std::to_string(s.texture_min_alpha) + " vmin " +
                               std::to_string(s.vertex_min_alpha) + " vertex " + std::to_string(vertex) +
                               " texel " + std::to_string(texel));
        }
    }
    // Only states with a real test (on, not ALWAYS) count, so the check is not met by the trivial cases.
    require(proven > 5000, "the rule proved too few tested states: " + std::to_string(proven));
}

} // namespace

int main() {
    return vcsnx_test::run({
        {"alpha test off never fails", test_off_never_fails},
        {"only always, greater and gequal are proven", test_functions},
        {"a mask other than 0xFF keeps the discard", test_mask_other_than_ff_keeps_discard},
        {"references 0, 254 and 255", test_references},
        {"an unknown texture bound proves nothing for GREATER", test_unknown_texture_proves_nothing},
        {"the tightest texture bound", test_tightest_texture_bound},
        {"texture functions take the alpha where the shader does", test_texture_functions},
        {"an untextured draw uses the vertex alpha", test_untextured_uses_vertex_alpha},
        {"texture minimum alpha scan", test_texture_min_alpha_scan},
        {"vertex alpha ranges", test_vertex_ranges},
        {"affine lighting lowers the bound", test_lighting},
        {"the margin is under half a step", test_margin_is_under_half_a_step},
        {"the rule matches the shader on random states", test_rule_matches_shader_on_random_states},
    });
}
