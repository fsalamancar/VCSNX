# The Scene Without Discard Where It Can Never Fire — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Draws whose alpha test is off, or provably never fails, use `psp_ge.frag` without its `discard`, so NVK keeps early depth rejection, with the image unchanged pixel for pixel.

**Architecture:** A pure rule in `platform/switch/alpha_bound.{hpp,cpp}` bounds the alpha the shader compares, from the texture's smallest texel alpha (stored in each texture cache entry at upload) and the draw's smallest vertex alpha (scanned at accumulate). The backend compiles a second `psp_ge.frag` without the `discard`, keys pipelines on one more bit, and picks the variant per draw where it already picks the pipeline. A check variant counts, on the GPU, any pixel that would have failed in a draw classified "without discard".

**Tech Stack:** C++20, Vulkan 1.1 (NVK on the Switch, MoltenVK on the Mac), GLSL 450 compiled by `glslc`, CMake, the repo's plain-executable tests (`tests/test_support.hpp`).

**Spec:** `docs/superpowers/specs/2026-10-17-no-discard-design.md` (commit 7a3de78).

## Global Constraints

- Only invisible GPU changes; no lower resolution. Bloom, antialiasing, sharpen, 4x AF and color grading stay.
- The rule only answers "never fails" when it can prove it; anything unknown keeps the `discard`.
- Proven tests: GREATER (6) and GEQUAL (7) with mask `0xFF`; ALWAYS (1) never fails; every other function or mask keeps the `discard`.
- Margin: 1/1024, applied before the shader's rounding `floor(clamp(a, 0, 1) * 255 + 0.5)`.
- Today's `psp_ge.frag` SPIR-V does not change (both push layouts).
- `VCSNX_NO_DISCARD=0` turns it off (default on); `VCSNX_DISCARD_CHECK=1` turns the check on; `[no-discard]` every 10 s with `VCSNX_PRESENT_PHASES=1`.
- Every backend change is under `#if defined(VCSNX)` like the rest of VCSNX's backend changes, and is recorded in `UPSTREAM.md`.
- Commits end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. VCSNX is public: no VCSNX-RE `private/` data in it.
- Mac runs: `tools/run_mac.sh` with `VCSNX_MAC_INI` pointing at an ini with the console's effects (SimulateHDR on, SMAA true, Sharpen 0.4, ColorGrading on), `VCSNX_BUILD_DIR=$PWD/build/mac-prof`, `VCSNX_PAD_SCRIPT=$PWD/tools/bench/route_newgame.pad`, `PSPRECOMP_GE_GPU_HW_TRANSFORM=1` (the Switch's path).

## Review Focus

1. **An HD replacement swapped in with transparent pixels over an opaque original** (foliage art): the entry's `min_alpha` must come from the swapped image, or cut-out pixels would be drawn and write depth. Check: Task 2 sets `fresh.min_alpha` in the swap-in loop; Task 5 runs the check mode on the Switch, whose SD holds the HD `Textures/`.
2. **A draw that samples a render target or the dummy texture** (reflections, VRAM copies): no upload computed its bound, so it must keep the `discard`. Check: `TextureEntry::min_alpha` defaults to 0, and Task 1's test "an unknown texture bound proves nothing for GREATER".
3. **Vertex lighting that lowers the alpha** (`vertex_color_affine` with `mul.a < 1` or a negative `add.a`): the vertex bound must follow the shader's lighting. Check: Task 1 tests "affine lighting lowers the bound" and "a decreasing lighting takes the other end".
4. **The texture function** (REPLACE without use-alpha, DECAL, the reserved functions 5-7): the alpha must be taken where the shader takes it. Check: Task 1 tests per function, and the random model test.
5. **The check variant itself** (side effects disable early depth tests, so it is slow): it must never be on in a timing session. Check: Task 5's session C is the only one with `VCSNX_DISCARD_CHECK=1`, and its timings are not compared.

---

### Task 1: The rule and the scans (`alpha_bound`)

**Files:**
- Create: `platform/switch/alpha_bound.hpp`
- Create: `platform/switch/alpha_bound.cpp`
- Create: `tests/platform/test_alpha_bound.cpp`
- Modify: `cmake/vcsnx_tests.cmake` (after the `test_bloom_model` line)
- Modify: `cmake/vcsnx_game.cmake` (after `"${VCSNX_PLATFORM_DIR}/bloom_model.cpp"`)

**Interfaces:**
- Consumes: nothing.
- Produces (namespace `vcsnx::alpha`):
  - `struct AlphaTestInputs { bool test_enabled; std::uint32_t function, reference, mask; bool textured; std::uint32_t texture_function; bool use_alpha; std::uint8_t texture_min_alpha, vertex_min_alpha; }`
  - `struct AlphaRange { std::uint8_t min{255u}, max{0u}; bool empty() const noexcept; }`
  - `inline constexpr float kMargin = 1.0f / 1024.0f;`
  - `bool alpha_test_never_fails(const AlphaTestInputs &in) noexcept;`
  - `std::uint8_t texture_min_alpha(std::span<const std::byte> rgba8) noexcept;`
  - `AlphaRange alpha_range_of_bytes(std::span<const std::byte> vertices, std::size_t stride, std::size_t offset) noexcept;`
  - `AlphaRange alpha_range_of_5551(std::span<const std::byte> vertices, std::size_t stride, std::size_t offset) noexcept;`
  - `std::uint8_t lit_min_alpha(AlphaRange range, bool affine, float mul_a, float add_a) noexcept;`

- [ ] **Step 1: Write the header**

`platform/switch/alpha_bound.hpp`:

```cpp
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
```

- [ ] **Step 2: Write the failing tests**

`tests/platform/test_alpha_bound.cpp`:

```cpp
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
```

Register it in `cmake/vcsnx_tests.cmake`, after `vcsnx_add_test(test_bloom_model ...)`:

```cmake
vcsnx_add_test(test_alpha_bound tests/platform/test_alpha_bound.cpp platform/switch/alpha_bound.cpp)
```

and create an empty `platform/switch/alpha_bound.cpp` containing only `#include "alpha_bound.hpp"` so the target links and the test fails on behaviour, not on a missing file.

- [ ] **Step 3: Run the tests to verify they fail**

Run: `cmake --build build/mac --target test_alpha_bound 2>&1 | tail -3`
Expected: link errors for `alpha_test_never_fails`, `texture_min_alpha`, `alpha_range_of_bytes`, `alpha_range_of_5551`, `lit_min_alpha` (undefined symbols).

- [ ] **Step 4: Write the implementation**

`platform/switch/alpha_bound.cpp`:

```cpp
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
```

Add it to the game in `cmake/vcsnx_game.cmake`, after `"${VCSNX_PLATFORM_DIR}/bloom_model.cpp"`:

```cmake
    "${VCSNX_PLATFORM_DIR}/alpha_bound.cpp"
```

- [ ] **Step 5: Run the tests to verify they pass**

Run: `cmake --build build/mac --target test_alpha_bound && ctest --test-dir build/mac -R test_alpha_bound --output-on-failure`
Expected: 13 `ok` lines, `100% tests passed`.

Mutation check (not committed): in `alpha_test_never_fails`, change `case 3u: alpha = in.use_alpha ? texture : vertex; break;` to `case 3u: break;` and rerun; "texture functions take the alpha where the shader does" and the random test must FAIL. Restore it.

- [ ] **Step 6: Run the whole suite and commit**

Run: `cmake --build build/mac && ctest --test-dir build/mac`
Expected: every test passes (73 with the new one).

```bash
git add platform/switch/alpha_bound.hpp platform/switch/alpha_bound.cpp tests/platform/test_alpha_bound.cpp cmake/vcsnx_tests.cmake cmake/vcsnx_game.cmake
git commit -m "feat(scene): a provable bound on the alpha psp_ge.frag tests

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 2: The shader without discard, chosen per draw

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/shaders/psp_ge.frag` (the `discard` line in `main`)
- Modify: `cmake/vcsnx_vulkan.cmake` (after the `psp_ge_hw_frag_spv.h` rule, before `add_custom_target(vcsnx_ge_shaders ...)`)
- Modify: `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp` (includes; `TextureEntry`; `VulkanGeState`; `no_discard_wanted`; `get_pipeline`; `get_hw_pipeline`; setup and teardown of the shader modules; the three texture upload points; `prepare_hw_batch_target`; the three accumulators)

**Interfaces:**
- Consumes: Task 1's `vcsnx::alpha` functions.
- Produces:
  - `TextureEntry::min_alpha` (`std::uint8_t`, default 0)
  - `VulkanGeState::fragment_shader_no_discard`, `hw_fragment_shader_no_discard`, `no_discard_enabled`
  - `get_pipeline(VulkanGeState &, const GeGpuDrawDescriptor &, bool no_discard = false)`
  - `get_hw_pipeline(VulkanGeState &, const GeGpuDrawDescriptor &, bool packed_0115, bool cull_enabled, bool accept_counter_clockwise, bool triangle_strip, bool no_discard = false)`
  - `template <typename Scan> bool draw_never_discards(const VulkanGeState &s, const GeGpuDrawDescriptor &draw, std::uint8_t texture_min_alpha, Scan &&scan_vertices) noexcept` (Task 3 adds counting inside it, Task 4 uses `no_discard_enabled`)
  - pipeline key bit 16 = "no discard"

- [ ] **Step 1: The shader variant**

In `psp_ge.frag`, replace

```glsl
        if (!alpha_pass(alpha_control.y, a & mask, alpha_control.z & mask)) discard;
```

with

```glsl
        // VCS_NO_DISCARD: the variant for draws whose test can never fail (no-discard spec 2026-10-17).
#ifndef VCS_NO_DISCARD
        if (!alpha_pass(alpha_control.y, a & mask, alpha_control.z & mask)) discard;
#endif
```

In `cmake/vcsnx_vulkan.cmake`, before `add_custom_target(vcsnx_ge_shaders DEPENDS ${VCSNX_SHADER_HEADERS})`:

```cmake
# VCSNX (docs/superpowers/specs/2026-10-17-no-discard-design.md): psp_ge.frag variants, in both push layouts.
set(VCSNX_GE_FRAG_VARIANT_TAGS nd)
set(VCSNX_GE_FRAG_VARIANT_DEFINES VCS_NO_DISCARD)
set(VCSNX_GE_FRAG_VARIANT_NAMES NoDiscard)
foreach(tag define name IN ZIP_LISTS VCSNX_GE_FRAG_VARIANT_TAGS VCSNX_GE_FRAG_VARIANT_DEFINES
        VCSNX_GE_FRAG_VARIANT_NAMES)
    foreach(hw IN ITEMS 0 1)
        if(hw)
            set(header "${VCSNX_SHADER_OUTPUT_DIR}/psp_ge_hw_${tag}_frag_spv.h")
            set(symbol "kPspGeHw${name}FragSpv")
            set(layout -DVCS_HW_PUSH_LAYOUT)
        else()
            set(header "${VCSNX_SHADER_OUTPUT_DIR}/psp_ge_${tag}_frag_spv.h")
            set(symbol "kPspGe${name}FragSpv")
            set(layout)
        endif()
        add_custom_command(
            OUTPUT "${header}"
            COMMAND "${VCSNX_GLSLC}" -O -mfmt=c --target-env=vulkan1.1 -D${define} ${layout}
                    -I "${VCSNX_SHADER_DIR}" -o "${header}.inc" "${VCSNX_SHADER_DIR}/psp_ge.frag"
            COMMAND ${CMAKE_COMMAND} -E echo "#pragma once" > "${header}"
            COMMAND ${CMAKE_COMMAND} -E echo "#include <cstdint>" >> "${header}"
            COMMAND ${CMAKE_COMMAND} -E echo "static const std::uint32_t ${symbol}[] =" >> "${header}"
            COMMAND ${CMAKE_COMMAND} -E cat "${header}.inc" >> "${header}"
            COMMAND ${CMAKE_COMMAND} -E echo ";" >> "${header}"
            DEPENDS "${VCSNX_SHADER_DIR}/psp_ge.frag" "${VCSNX_SHADER_DIR}/SMAA.h"
            COMMENT "Compiling psp_ge.frag (${define}, layout ${hw}) to SPIR-V"
            VERBATIM)
        list(APPEND VCSNX_SHADER_HEADERS "${header}")
    endforeach()
endforeach()
```

- [ ] **Step 2: Today's shader is unchanged**

Run (from the repo root):

```bash
S=vendor/vcs-recomp/profiles/vcs/host/shaders; O=$(mktemp -d)
git show HEAD:$S/psp_ge.frag > $O/old.frag
for h in "" -DVCS_HW_PUSH_LAYOUT; do
  glslc -O --target-env=vulkan1.1 $h -I $S -o $O/old.spv $O/old.frag
  glslc -O --target-env=vulkan1.1 $h -I $S -o $O/new.spv $S/psp_ge.frag
  cmp $O/old.spv $O/new.spv && echo "same [$h]"
done
glslc -O --target-env=vulkan1.1 -DVCS_NO_DISCARD -I $S -o $O/nd.spv $S/psp_ge.frag && echo "no-discard compiles"
```

Expected: `same []`, `same [-DVCS_HW_PUSH_LAYOUT]`, `no-discard compiles`.

- [ ] **Step 3: Backend state, modules, pipelines**

In `ge_gpu_backend_vulkan.cpp`:

After `#include "psp_ge_hw_frag_spv.h" // psp_ge.frag with -DVCS_HW_PUSH_LAYOUT`:

```cpp
#include "psp_ge_nd_frag_spv.h"     // psp_ge.frag with -DVCS_NO_DISCARD
#include "psp_ge_hw_nd_frag_spv.h"  // and -DVCS_HW_PUSH_LAYOUT
```

After `#include "gpu_phases.hpp"`:

```cpp
#include "alpha_bound.hpp"
```

In `struct TextureEntry`, after `std::uint8_t scale_shift{0u};`:

```cpp
    // VCSNX: the smallest texel alpha of the pixels uploaded (vcsnx::alpha::texture_min_alpha); 0 = unknown.
    std::uint8_t min_alpha{0u};
```

In `VulkanGeState`, after `VkShaderModule hw_fragment_shader{VK_NULL_HANDLE};`:

```cpp
    // VCSNX: psp_ge.frag without its discard (docs/superpowers/specs/2026-10-17-no-discard-design.md §3.1), for draws
    // whose alpha test can never fire; screen-space and hardware layouts.
    VkShaderModule fragment_shader_no_discard{VK_NULL_HANDLE};
    VkShaderModule hw_fragment_shader_no_discard{VK_NULL_HANDLE};
    bool no_discard_enabled{false};
```

After `bool gpu_phases_on() noexcept { ... }`:

```cpp
// VCSNX_NO_DISCARD=0 draws every draw with today's shader (docs/superpowers/specs/2026-10-17-no-discard-design.md).
bool no_discard_wanted() noexcept {
    const char *value = std::getenv("VCSNX_NO_DISCARD");
    return value == nullptr || std::strcmp(value, "0") != 0;
}
```

`get_pipeline`: change the signature to `get_pipeline(VulkanGeState &s, const GeGpuDrawDescriptor &draw, bool no_discard = false)`, its first line to

```cpp
    const std::uint64_t key = pipeline_key(draw) | (static_cast<std::uint64_t>(no_discard ? 1u : 0u) << 16u);
```

and `stages[1].module = s.fragment_shader;` to

```cpp
    stages[1].module = no_discard ? s.fragment_shader_no_discard : s.fragment_shader;
```

`get_hw_pipeline`: add the parameter `bool no_discard = false` after `bool triangle_strip`; after `key |= static_cast<std::uint64_t>(triangle_strip ? 1u : 0u) << 15u;` add

```cpp
    key |= static_cast<std::uint64_t>(no_discard ? 1u : 0u) << 16u;
```

and in its `#if defined(VCSNX)` branch replace `stages[1].module = s.hw_fragment_shader;` with

```cpp
    stages[1].module = no_discard ? s.hw_fragment_shader_no_discard : s.hw_fragment_shader;
```

Setup, after `s.report.textured_shader_modules_created = true;`:

```cpp
#if defined(VCSNX)
    if (no_discard_wanted()) {
        s.no_discard_enabled =
            create_shader_module(s, kPspGeNoDiscardFragSpv, sizeof(kPspGeNoDiscardFragSpv),
                                 s.fragment_shader_no_discard) &&
            create_shader_module(s, kPspGeHwNoDiscardFragSpv, sizeof(kPspGeHwNoDiscardFragSpv),
                                 s.hw_fragment_shader_no_discard);
        std::fprintf(stderr, "[no-discard] %s\n", s.no_discard_enabled ? "on" : "shader modules failed; off");
    } else {
        std::fprintf(stderr, "[no-discard] off (VCSNX_NO_DISCARD=0)\n");
    }
#endif
```

Teardown, after the `hw_fragment_shader` destroy:

```cpp
        if (s.fragment_shader_no_discard != VK_NULL_HANDLE)
            vkDestroyShaderModule(s.device, s.fragment_shader_no_discard, nullptr);
        if (s.hw_fragment_shader_no_discard != VK_NULL_HANDLE)
            vkDestroyShaderModule(s.device, s.hw_fragment_shader_no_discard, nullptr);
```

- [ ] **Step 4: Each texture entry's minimum alpha**

In `ge_gpu_backend_upload_decoded_texture`:
- after `hd_entry.scale_shift = hd.scale_shift;` add `hd_entry.min_alpha = vcsnx::alpha::texture_min_alpha(std::as_bytes(std::span(hd.rgba)));`
- after `entry.source_signature = signature;` (the game's own texture) add `entry.min_alpha = vcsnx::alpha::texture_min_alpha(rgba8);` (under `#if defined(VCSNX)`).

In the swap-in loop (the one that fills `fresh.width = r.texture.width;`), after `fresh.scale_shift = r.texture.scale_shift;` add

```cpp
#if defined(VCSNX)
        fresh.min_alpha = vcsnx::alpha::texture_min_alpha(
            std::as_bytes(std::span(r.texture.rgba)).first(static_cast<std::size_t>(byte_size)));
#endif
```

(`finalize_upload_batch` copies the whole `fresh` entry over the old one, so the value follows the swapped image.)

`prepare_hw_batch_target`: add the out parameter `std::uint8_t &texture_min_alpha` after `VkDescriptorSet &descriptor`; set `texture_min_alpha = 255u;` next to `descriptor = s.dummy_texture.descriptor;`, and `texture_min_alpha = found->second.min_alpha;` next to `descriptor = found->second.descriptor;`. Update its two callers to pass a local `std::uint8_t texture_min_alpha = 255u;`.

- [ ] **Step 5: The decision**

Before `void ge_gpu_backend_accumulate_color_triangles(`:

```cpp
#if defined(VCSNX)
// VCSNX (docs/superpowers/specs/2026-10-17-no-discard-design.md §3.2): true when the draw's alpha test can never
// discard, so it may take psp_ge.frag without its discard. scan_vertices() returns the smallest vertex alpha the
// vertex shader outputs; it only runs when the test is on.
template <typename Scan>
[[nodiscard]] bool draw_never_discards(const VulkanGeState &s, const GeGpuDrawDescriptor &draw,
                                       std::uint8_t texture_min_alpha, Scan &&scan_vertices) noexcept {
    if (!s.no_discard_enabled) return false;
    vcsnx::alpha::AlphaTestInputs in;
    in.test_enabled = draw.alpha_test_enabled;
    in.function = draw.alpha_function;
    in.reference = draw.alpha_reference;
    in.mask = draw.alpha_mask;
    in.textured = draw.texture_enabled;
    in.texture_function = draw.texture_function;
    in.use_alpha = draw.texture_use_alpha;
    in.texture_min_alpha = texture_min_alpha;
    if (in.test_enabled) in.vertex_min_alpha = scan_vertices();
    return vcsnx::alpha::alpha_test_never_fails(in);
}
#endif
```

Screen-space path (`ge_gpu_backend_accumulate_color_triangles`): declare `std::uint8_t texture_min_alpha = 255u;` before `if (draw.texture_enabled) {`, set `texture_min_alpha = found->second.min_alpha;` after `descriptor = found->second.descriptor;`, and replace `const VkPipeline pipeline = get_pipeline(s, draw);` with

```cpp
    bool no_discard = false;
#if defined(VCSNX)
    no_discard = draw_never_discards(s, draw, texture_min_alpha, [&] {
        return vcsnx::alpha::lit_min_alpha(
            vcsnx::alpha::alpha_range_of_bytes(std::as_bytes(triangle_vertices), sizeof(GeGpuVertex),
                                               offsetof(GeGpuVertex, rgba) + 3u),
            false, 1.0f, 0.0f);
    });
#endif
    const VkPipeline pipeline = get_pipeline(s, draw, no_discard);
```

Generic hardware path (`ge_gpu_backend_accumulate_hardware_triangles`): after `prepare_hw_batch_target(...)`, before `get_hw_pipeline`:

```cpp
    bool no_discard = false;
#if defined(VCSNX)
    no_discard = draw_never_discards(s, draw, texture_min_alpha, [&] {
        return vcsnx::alpha::lit_min_alpha(
            vcsnx::alpha::alpha_range_of_bytes(std::as_bytes(vertices), sizeof(GeGpuVertex),
                                               offsetof(GeGpuVertex, rgba) + 3u),
            transform.vertex_color_affine, transform.vertex_color_mul[3], transform.vertex_color_add[3]);
    });
#endif
```

and pass `no_discard` as the last argument of its `get_hw_pipeline` call.

Packed path (`ge_gpu_backend_accumulate_hardware_packed_0115`): the same, with

```cpp
        return vcsnx::alpha::lit_min_alpha(
            vcsnx::alpha::alpha_range_of_5551(packed_vertices, kPackedStride, offsetof(Packed0115Vertex, color5551)),
            transform.vertex_color_affine, transform.vertex_color_mul[3], transform.vertex_color_add[3]);
```

and `no_discard` as the last argument of its `get_hw_pipeline` call.

- [ ] **Step 6: Build and run the suite**

Run: `cmake --build build/mac 2>&1 | grep -E "error|warning: unused" ; ctest --test-dir build/mac | tail -2`
Expected: no errors; `100% tests passed`.

- [ ] **Step 7: Mac route**

Run: `cmake --build build/mac-prof`, then the Mac route (Global Constraints) with `VCSNX_PRESENT_PHASES=1 VCSNX_POST_COMPARE=40`, output into a scratch folder.
Expected: `[no-discard] on` once; `[post-compare] frames=40 glow_max=1 fxaa_max=0` (or glow_max 0); `[pad-script] t=... quit`; exit 4. A second run with `VCSNX_NO_DISCARD=0` prints `[no-discard] off (VCSNX_NO_DISCARD=0)` and also reaches quit.

- [ ] **Step 8: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/shaders/psp_ge.frag cmake/vcsnx_vulkan.cmake vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp
git commit -m "perf(scene): draws whose alpha test can never fire skip the discard

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 3: The `[no-discard]` counters

**Files:**
- Create: `platform/switch/no_discard_stats.hpp`
- Create: `platform/switch/no_discard_stats.cpp`
- Create: `tests/platform/test_no_discard_stats.cpp`
- Modify: `cmake/vcsnx_tests.cmake`, `cmake/vcsnx_game.cmake`
- Modify: `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp` (`draw_never_discards`; the `[gpu-phases]` print in the frame collection)

**Interfaces:**
- Consumes: Task 2's `draw_never_discards`.
- Produces (namespace `vcsnx`): `struct NoDiscardCounts { std::uint64_t frames, test_off, proven, kept, scan_ns; }`, `class NoDiscardStats { void count_draw(bool test_enabled, bool no_discard, std::uint64_t scan_ns) noexcept; void count_frame() noexcept; NoDiscardCounts take() noexcept; }`, `std::string no_discard_report(const NoDiscardCounts &)`.

- [ ] **Step 1: Header and failing test**

`platform/switch/no_discard_stats.hpp`:

```cpp
#pragma once
// How many draws took psp_ge.frag without its discard, and what the vertex scans cost
// (docs/superpowers/specs/2026-10-17-no-discard-design.md §3.4). Counted on the GE worker, reported by the render
// thread every 10 s.

#include <atomic>
#include <cstdint>
#include <string>

namespace vcsnx {

struct NoDiscardCounts {
    std::uint64_t frames{};
    std::uint64_t test_off{};  // without discard: alpha test off
    std::uint64_t proven{};    // without discard: alpha test on, proven never to fail
    std::uint64_t kept{};      // with discard
    std::uint64_t scan_ns{};   // time spent in the vertex scans
};

class NoDiscardStats {
public:
    void count_draw(bool test_enabled, bool no_discard, std::uint64_t scan_ns) noexcept;
    void count_frame() noexcept;
    // The counts since the last call; they start again from zero.
    [[nodiscard]] NoDiscardCounts take() noexcept;

private:
    std::atomic<std::uint64_t> frames_{0u};
    std::atomic<std::uint64_t> test_off_{0u};
    std::atomic<std::uint64_t> proven_{0u};
    std::atomic<std::uint64_t> kept_{0u};
    std::atomic<std::uint64_t> scan_ns_{0u};
};

// "[no-discard] frames=N without=X (off=A proven=B) with=K scan_us=S": draws and microseconds per frame (totals when
// no frame was counted), one decimal.
[[nodiscard]] std::string no_discard_report(const NoDiscardCounts &counts);

} // namespace vcsnx
```

`tests/platform/test_no_discard_stats.cpp`:

```cpp
// The [no-discard] counters (platform/switch/no_discard_stats.hpp).
#include "no_discard_stats.hpp"
#include "test_support.hpp"

namespace {

using vcsnx_test::require;

void test_split_and_reset() {
    vcsnx::NoDiscardStats stats;
    stats.count_draw(false, true, 0u);
    stats.count_draw(false, true, 0u);
    stats.count_draw(true, true, 100u);
    stats.count_draw(true, false, 50u);
    stats.count_frame();
    stats.count_frame();
    const vcsnx::NoDiscardCounts c = stats.take();
    require(c.frames == 2u && c.test_off == 2u && c.proven == 1u && c.kept == 1u && c.scan_ns == 150u, "split");
    const vcsnx::NoDiscardCounts again = stats.take();
    require(again.frames == 0u && again.test_off == 0u && again.kept == 0u && again.scan_ns == 0u, "reset");
}

void test_report_per_frame() {
    const std::string line = vcsnx::no_discard_report({2u, 4u, 2u, 1u, 3000u});
    require(line == "[no-discard] frames=2 without=3.0 (off=2.0 proven=1.0) with=0.5 scan_us=1.5", line);
}

void test_report_without_frames() {
    const std::string line = vcsnx::no_discard_report({0u, 3u, 0u, 0u, 0u});
    require(line == "[no-discard] frames=0 without=3.0 (off=3.0 proven=0.0) with=0.0 scan_us=0.0", line);
}

} // namespace

int main() {
    return vcsnx_test::run({
        {"draws split by outcome, then reset", test_split_and_reset},
        {"report per frame", test_report_per_frame},
        {"report without frames", test_report_without_frames},
    });
}
```

Register in `cmake/vcsnx_tests.cmake` after the `test_alpha_bound` line:

```cmake
vcsnx_add_test(test_no_discard_stats tests/platform/test_no_discard_stats.cpp platform/switch/no_discard_stats.cpp)
```

and create `platform/switch/no_discard_stats.cpp` with only `#include "no_discard_stats.hpp"`.

- [ ] **Step 2: Run to verify it fails**

Run: `cmake --build build/mac --target test_no_discard_stats 2>&1 | tail -3`
Expected: undefined symbols `count_draw`, `count_frame`, `take`, `no_discard_report`.

- [ ] **Step 3: Implementation**

`platform/switch/no_discard_stats.cpp`:

```cpp
// The [no-discard] counters (no_discard_stats.hpp).
#include "no_discard_stats.hpp"

#include <cstdio>

namespace vcsnx {

void NoDiscardStats::count_draw(bool test_enabled, bool no_discard, std::uint64_t scan_ns) noexcept {
    if (!no_discard) kept_.fetch_add(1u, std::memory_order_relaxed);
    else if (test_enabled) proven_.fetch_add(1u, std::memory_order_relaxed);
    else test_off_.fetch_add(1u, std::memory_order_relaxed);
    if (scan_ns != 0u) scan_ns_.fetch_add(scan_ns, std::memory_order_relaxed);
}

void NoDiscardStats::count_frame() noexcept { frames_.fetch_add(1u, std::memory_order_relaxed); }

NoDiscardCounts NoDiscardStats::take() noexcept {
    NoDiscardCounts c;
    c.frames = frames_.exchange(0u, std::memory_order_relaxed);
    c.test_off = test_off_.exchange(0u, std::memory_order_relaxed);
    c.proven = proven_.exchange(0u, std::memory_order_relaxed);
    c.kept = kept_.exchange(0u, std::memory_order_relaxed);
    c.scan_ns = scan_ns_.exchange(0u, std::memory_order_relaxed);
    return c;
}

std::string no_discard_report(const NoDiscardCounts &c) {
    const double per = c.frames == 0u ? 1.0 : static_cast<double>(c.frames);
    char line[192];
    std::snprintf(line, sizeof(line),
                  "[no-discard] frames=%llu without=%.1f (off=%.1f proven=%.1f) with=%.1f scan_us=%.1f",
                  static_cast<unsigned long long>(c.frames), static_cast<double>(c.test_off + c.proven) / per,
                  static_cast<double>(c.test_off) / per, static_cast<double>(c.proven) / per,
                  static_cast<double>(c.kept) / per, static_cast<double>(c.scan_ns) / 1000.0 / per);
    return line;
}

} // namespace vcsnx
```

Add `"${VCSNX_PLATFORM_DIR}/no_discard_stats.cpp"` to `cmake/vcsnx_game.cmake` after `alpha_bound.cpp`.

- [ ] **Step 4: Run to verify it passes**

Run: `cmake --build build/mac --target test_no_discard_stats && ctest --test-dir build/mac -R test_no_discard_stats --output-on-failure`
Expected: 3 `ok`, `100% tests passed`.

- [ ] **Step 5: Wire it into the backend**

After `#include "alpha_bound.hpp"`: `#include "no_discard_stats.hpp"`.

Before `draw_never_discards` (inside the same `#if defined(VCSNX)`):

```cpp
vcsnx::NoDiscardStats &no_discard_stats() noexcept {
    static vcsnx::NoDiscardStats stats;
    return stats;
}
```

Replace the whole of `draw_never_discards` (Task 2) with this version, which counts every draw and times the scans:

```cpp
template <typename Scan>
[[nodiscard]] bool draw_never_discards(const VulkanGeState &s, const GeGpuDrawDescriptor &draw,
                                       std::uint8_t texture_min_alpha, Scan &&scan_vertices) noexcept {
    if (!s.no_discard_enabled) {
        no_discard_stats().count_draw(draw.alpha_test_enabled, false, 0u);
        return false;
    }
    vcsnx::alpha::AlphaTestInputs in;
    in.test_enabled = draw.alpha_test_enabled;
    in.function = draw.alpha_function;
    in.reference = draw.alpha_reference;
    in.mask = draw.alpha_mask;
    in.textured = draw.texture_enabled;
    in.texture_function = draw.texture_function;
    in.use_alpha = draw.texture_use_alpha;
    in.texture_min_alpha = texture_min_alpha;
    std::uint64_t scan_ns = 0u;
    if (in.test_enabled) {
        const auto begin = std::chrono::steady_clock::now();
        in.vertex_min_alpha = scan_vertices();
        scan_ns = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - begin).count());
    }
    const bool never = vcsnx::alpha::alpha_test_never_fails(in);
    no_discard_stats().count_draw(in.test_enabled, never, scan_ns);
    return never;
}
```

In the frame collection, where `[gpu-phases]` is printed, replace

```cpp
        if (const auto line = gpu_phases.take_report_if_due(now_ms)) std::fprintf(stderr, "%s\n", line->c_str());
```

with

```cpp
        no_discard_stats().count_frame();
        if (const auto line = gpu_phases.take_report_if_due(now_ms)) {
            std::fprintf(stderr, "%s\n", line->c_str());
            std::fprintf(stderr, "%s\n", vcsnx::no_discard_report(no_discard_stats().take()).c_str());
        }
```

- [ ] **Step 6: Build, suite, Mac route**

Run: `cmake --build build/mac && ctest --test-dir build/mac | tail -2`, then `cmake --build build/mac-prof` and the Mac route with `VCSNX_PRESENT_PHASES=1`.
Expected: `100% tests passed` (74); in the route's stderr a `[no-discard] frames=... without=... (off=... proven=...) with=... scan_us=...` line after each `[gpu-phases]` line, with `proven` above 0 in the game's windows.

- [ ] **Step 7: Commit**

```bash
git add platform/switch/no_discard_stats.hpp platform/switch/no_discard_stats.cpp tests/platform/test_no_discard_stats.cpp cmake/vcsnx_tests.cmake cmake/vcsnx_game.cmake vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp
git commit -m "feat(diag): [no-discard] counts draws with and without discard, and the scan time

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 4: The check mode (`VCSNX_DISCARD_CHECK=1`)

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/shaders/psp_ge.frag`
- Modify: `cmake/vcsnx_vulkan.cmake` (the variant lists of Task 2)
- Modify: `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp` (includes; `VulkanGeState`; device features; check resources before the pipeline layouts; both pipeline layouts; module choice in both builders; both descriptor binds; a barrier after the scene; the report in `collect_frame_diagnostics`; teardown)

**Interfaces:**
- Consumes: Task 2's `no_discard_enabled`, the two builders' `no_discard` parameter.
- Produces: `discard_check_wanted()`, `VulkanGeState::discard_check` and its resources; `[discard-check]` log lines.

- [ ] **Step 1: The shader**

After `layout(set = 0, binding = 0) uniform sampler2D source_texture;`:

```glsl
#ifdef VCS_DISCARD_CHECK
// VCSNX_DISCARD_CHECK=1: draws classified "without discard" count here each pixel that would have failed the test.
layout(set = 1, binding = 0) buffer DiscardCheck { uint failed; } discard_check;
#endif
```

Replace Task 2's block

```glsl
#ifndef VCS_NO_DISCARD
        if (!alpha_pass(alpha_control.y, a & mask, alpha_control.z & mask)) discard;
#endif
```

with

```glsl
#if defined(VCS_DISCARD_CHECK)
        if (!alpha_pass(alpha_control.y, a & mask, alpha_control.z & mask)) atomicAdd(discard_check.failed, 1u);
#elif !defined(VCS_NO_DISCARD)
        if (!alpha_pass(alpha_control.y, a & mask, alpha_control.z & mask)) discard;
#endif
```

In `cmake/vcsnx_vulkan.cmake`, extend the three lists:

```cmake
set(VCSNX_GE_FRAG_VARIANT_TAGS nd check)
set(VCSNX_GE_FRAG_VARIANT_DEFINES VCS_NO_DISCARD VCS_DISCARD_CHECK)
set(VCSNX_GE_FRAG_VARIANT_NAMES NoDiscard DiscardCheck)
```

Rerun Task 2 Step 2's commands, plus `glslc ... -DVCS_DISCARD_CHECK` and `-DVCS_DISCARD_CHECK -DVCS_HW_PUSH_LAYOUT`.
Expected: today's SPIR-V still `same` in both layouts; both check variants compile.

- [ ] **Step 2: Backend resources**

Includes after the no-discard ones:

```cpp
#include "psp_ge_check_frag_spv.h"     // psp_ge.frag with -DVCS_DISCARD_CHECK
#include "psp_ge_hw_check_frag_spv.h"  // and -DVCS_HW_PUSH_LAYOUT
```

`VulkanGeState`, after `bool no_discard_enabled{false};`:

```cpp
    // VCSNX_DISCARD_CHECK=1 (no-discard spec §4.2): the check variants replace the no-discard ones, and set 1 of both
    // pipeline layouts holds the counter they increment.
    bool discard_check{false};
    VkShaderModule fragment_shader_check{VK_NULL_HANDLE};
    VkShaderModule hw_fragment_shader_check{VK_NULL_HANDLE};
    VkDescriptorSetLayout check_layout{VK_NULL_HANDLE};
    VkDescriptorPool check_pool{VK_NULL_HANDLE};
    VkDescriptorSet check_set{VK_NULL_HANDLE};
    VkBuffer check_buffer{VK_NULL_HANDLE};
    VkDeviceMemory check_memory{VK_NULL_HANDLE};
    volatile std::uint32_t *check_counter{nullptr};
    std::uint32_t check_seen{0u};
    long long check_report_ms{0};
```

After `no_discard_wanted()`:

```cpp
// VCSNX_DISCARD_CHECK=1 counts, on the GPU, pixels that would have failed in draws drawn without discard.
bool discard_check_wanted() noexcept {
    const char *value = std::getenv("VCSNX_DISCARD_CHECK");
    return value != nullptr && value[0] == '1';
}
```

Device features, after `enabled_features.occlusionQueryPrecise = ...;`:

```cpp
#if defined(VCSNX)
    s.discard_check = discard_check_wanted() && supported_features.fragmentStoresAndAtomics == VK_TRUE;
    enabled_features.fragmentStoresAndAtomics = s.discard_check ? VK_TRUE : VK_FALSE;
    if (discard_check_wanted() && !s.discard_check)
        std::fprintf(stderr, "[discard-check] fragmentStoresAndAtomics unsupported; off\n");
#endif
```

Before `VkPushConstantRange push_range{};` (the screen-space pipeline layout):

```cpp
#if defined(VCSNX)
    if (s.discard_check) {
        VkDescriptorSetLayoutBinding check_binding{};
        check_binding.binding = 0u;
        check_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        check_binding.descriptorCount = 1u;
        check_binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo check_layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        check_layout_info.bindingCount = 1u;
        check_layout_info.pBindings = &check_binding;
        const VkDescriptorPoolSize check_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u};
        VkDescriptorPoolCreateInfo check_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        check_pool_info.maxSets = 1u;
        check_pool_info.poolSizeCount = 1u;
        check_pool_info.pPoolSizes = &check_size;
        bool ok = vkCreateDescriptorSetLayout(s.device, &check_layout_info, nullptr, &s.check_layout) == VK_SUCCESS &&
                  vkCreateDescriptorPool(s.device, &check_pool_info, nullptr, &s.check_pool) == VK_SUCCESS &&
                  create_buffer(s, 256u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                s.check_buffer, s.check_memory);
        void *mapped = nullptr;
        if (ok) {
            VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            allocate.descriptorPool = s.check_pool;
            allocate.descriptorSetCount = 1u;
            allocate.pSetLayouts = &s.check_layout;
            ok = vkAllocateDescriptorSets(s.device, &allocate, &s.check_set) == VK_SUCCESS &&
                 vkMapMemory(s.device, s.check_memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS;
        }
        if (ok) {
            s.check_counter = static_cast<volatile std::uint32_t *>(mapped);
            *s.check_counter = 0u;
            VkDescriptorBufferInfo buffer_info{s.check_buffer, 0u, 256u};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = s.check_set;
            write.descriptorCount = 1u;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &buffer_info;
            vkUpdateDescriptorSets(s.device, 1u, &write, 0u, nullptr);
        }
        s.discard_check = ok;
        std::fprintf(stderr, "[discard-check] %s\n", ok ? "on" : "setup failed; off");
    }
    const std::array<VkDescriptorSetLayout, 2> set_layouts{s.descriptor_layout, s.check_layout};
#endif
```

In both pipeline layout infos (`pipeline_layout_info` and `hw_pipeline_layout_info`), replace `setLayoutCount = 1u; ... pSetLayouts = &s.descriptor_layout;` with

```cpp
#if defined(VCSNX)
    pipeline_layout_info.setLayoutCount = s.discard_check ? 2u : 1u;
    pipeline_layout_info.pSetLayouts = set_layouts.data();
#else
    pipeline_layout_info.setLayoutCount = 1u;
    pipeline_layout_info.pSetLayouts = &s.descriptor_layout;
#endif
```

(and the same with `hw_pipeline_layout_info`).

In the no-discard setup of Task 2, after the two no-discard modules, inside `if (no_discard_wanted())`:

```cpp
        if (s.no_discard_enabled && s.discard_check)
            s.discard_check =
                create_shader_module(s, kPspGeDiscardCheckFragSpv, sizeof(kPspGeDiscardCheckFragSpv),
                                     s.fragment_shader_check) &&
                create_shader_module(s, kPspGeHwDiscardCheckFragSpv, sizeof(kPspGeHwDiscardCheckFragSpv),
                                     s.hw_fragment_shader_check);
```

Module choice: in `get_pipeline` use

```cpp
    stages[1].module = !no_discard ? s.fragment_shader
                       : s.discard_check ? s.fragment_shader_check : s.fragment_shader_no_discard;
```

and in `get_hw_pipeline`'s VCSNX branch

```cpp
    stages[1].module = !no_discard ? s.hw_fragment_shader
                       : s.discard_check ? s.hw_fragment_shader_check : s.hw_fragment_shader_no_discard;
```

- [ ] **Step 3: Binding, barrier, report, teardown**

Both texture binds (`vkCmdBindDescriptorSets(... s.hw_pipeline_layout, 0, 1, &batch.descriptor ...)` and the same with `s.pipeline_layout`): wrap as

```cpp
#if defined(VCSNX)
        const std::array<VkDescriptorSet, 2> sets{batch.descriptor, s.check_set};
        vkCmdBindDescriptorSets(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.hw_pipeline_layout, 0,
                                s.discard_check ? 2u : 1u, sets.data(), 0, nullptr);
#else
        vkCmdBindDescriptorSets(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                s.hw_pipeline_layout, 0, 1, &batch.descriptor, 0, nullptr);
#endif
```

(`s.pipeline_layout` for the screen-space one). Both layouts carry set 1, and every bind binds both sets, so a bind with the other layout never leaves set 1 disturbed.

After the scene's `vkCmdEndRenderPass(s.command_buffer);` and `end_draw_profile();` (before `stamp_gpu(s, s.command_buffer, vcsnx::kStampScene);`):

```cpp
    if (s.discard_check) {
        VkMemoryBarrier to_host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        to_host.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(s.command_buffer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1u, &to_host, 0u, nullptr, 0u, nullptr);
    }
```

At the start of `collect_frame_diagnostics`:

```cpp
    if (s.discard_check && s.check_counter != nullptr) {
        const std::uint32_t failed = *s.check_counter;
        if (failed != 0u && s.check_seen == 0u)
            std::fprintf(stderr, "[discard-check] first failure by vblank %llu\n",
                         static_cast<unsigned long long>(s.pending_vblank));
        s.check_seen = failed;
        const long long now_ms = steady_ns() / 1'000'000;
        if (now_ms - s.check_report_ms >= 10'000) {
            s.check_report_ms = now_ms;
            std::fprintf(stderr, "[discard-check] failed=%u\n", failed);
        }
    }
```

(`steady_ns()` is defined above `collect_frame_diagnostics`, so it is in scope.)

Teardown, with the other shader modules:

```cpp
        if (s.check_counter != nullptr) {
            std::fprintf(stderr, "[discard-check] total failed=%u\n", static_cast<unsigned>(*s.check_counter));
            vkUnmapMemory(s.device, s.check_memory);
        }
        if (s.fragment_shader_check != VK_NULL_HANDLE) vkDestroyShaderModule(s.device, s.fragment_shader_check, nullptr);
        if (s.hw_fragment_shader_check != VK_NULL_HANDLE)
            vkDestroyShaderModule(s.device, s.hw_fragment_shader_check, nullptr);
        if (s.check_buffer != VK_NULL_HANDLE) vkDestroyBuffer(s.device, s.check_buffer, nullptr);
        if (s.check_memory != VK_NULL_HANDLE) vkFreeMemory(s.device, s.check_memory, nullptr);
        if (s.check_pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(s.device, s.check_pool, nullptr);
        if (s.check_layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(s.device, s.check_layout, nullptr);
```

- [ ] **Step 4: RED — the check sees failures when the rule is wrong**

Temporary edit (not committed): in `draw_never_discards`, make the result `true` for every draw (`const bool never = true;`). Build `build/mac-prof`, run the Mac route with `VCSNX_DISCARD_CHECK=1`.
Expected: `[discard-check] on`, then `[discard-check] first failure by vblank ...` and `failed=` above 0 (cut-out pixels counted).
Revert the edit; `git diff` of `draw_never_discards` shows only Task 3's code.

- [ ] **Step 5: GREEN — the real rule**

Rebuild `build/mac-prof`; run the Mac route with `VCSNX_DISCARD_CHECK=1 VCSNX_PRESENT_PHASES=1`.
Expected: `[discard-check] on`; every `[discard-check] failed=0`; `[discard-check] total failed=0` at exit; route reaches quit. Then `cmake --build build/mac && ctest --test-dir build/mac` → `100% tests passed`.

- [ ] **Step 6: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/shaders/psp_ge.frag cmake/vcsnx_vulkan.cmake vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp
git commit -m "test(scene): VCSNX_DISCARD_CHECK counts pixels a no-discard draw would have cut out

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 5: Record, Switch build and the A/B

**Files:**
- Modify: `UPSTREAM.md` (rows for the vendor changes of Tasks 2-4)
- Modify: `local/notes/perf/task_plan_native.md` (results; local, untracked)

- [ ] **Step 1: UPSTREAM.md**

Append to the "Cambios locales en `vendor/`" table (Spanish, like the other rows):

```markdown
| `profiles/vcs/host/shaders/psp_ge.frag`, `ge_gpu_backend_vulkan.cpp` | Con `VCSNX`: `psp_ge.frag` se compila también sin su `discard` (`VCS_NO_DISCARD`, `kPspGeNoDiscardFragSpv` / `kPspGeHwNoDiscardFragSpv`, reglas en `cmake/vcsnx_vulkan.cmake`), y el bit 16 de la clave del pipeline lo elige. Un draw lo usa cuando su prueba de alfa está apagada o nunca puede fallar (`vcsnx::alpha::alpha_test_never_fails`, `platform/switch/alpha_bound.cpp`, test `test_alpha_bound`): con el alfa mínimo de su textura (`TextureEntry::min_alpha`, calculado al subirla, en la copia HD y en el reemplazo) y de sus vértices. `VCSNX_NO_DISCARD=0` lo apaga; `[no-discard]` cada 10 s (`platform/switch/no_discard_stats.cpp`). `VCSNX_DISCARD_CHECK=1`: la variante `VCS_DISCARD_CHECK` cuenta en un storage buffer (set 1 de los dos layouts) los píxeles que habría descartado; tiene que dar 0 | La sonda del 2026-10-17: el `discard` del único shader del GE costaba ~14,6 ms de los 25,4 ms de la escena en la Switch, porque NVK pierde el descarte temprano por profundidad en todos los draws. Spec `docs/superpowers/specs/2026-10-17-no-discard-design.md` |
```

Run the scratch UPSTREAM check (every `vendor/` file changed on the branch is named in UPSTREAM.md): `for f in $(git diff --name-only 7a3de78..HEAD -- vendor/); do grep -q "$(basename $f)" UPSTREAM.md || echo "missing $f"; done`
Expected: no output.

Commit:

```bash
git add UPSTREAM.md
git commit -m "docs(upstream): record the no-discard shader variant

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

- [ ] **Step 2: Switch build and env files**

Run: `DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM cmake --build build/switch-fast -j6`
Expected: 0 errors; `vcs_game.so` unchanged (70000144 B).

Copy `vcsnx.nro` into `local/notes/perf/switch-builds/no-discard-1/` with three env files, all from `post-1/vcsnx_env-new.txt` (PRESENT_PHASES on, no GPU_DRAWS, the pad route):
- `vcsnx_env-a.txt`: as is;
- `vcsnx_env-b.txt`: plus `VCSNX_NO_DISCARD=0`;
- `vcsnx_env-c.txt`: plus `VCSNX_DISCARD_CHECK=1`.

- [ ] **Step 3: Sessions A, B, C**

Over DBI FTP, one file at a time, sizes checked with `curl -I`: the nro, then for each session its env as `vcsnx_env.txt`. The user runs the route each time. Logs into `local/console-logs/2026-10-17-no-discard-{a,b,c}/`.
Expected:
- A: `[no-discard] on`; scene well below B's; the `[no-discard]` split shows how many draws proved; route complete, no new crash.
- B: `[no-discard] off (VCSNX_NO_DISCARD=0)`; scene ~25 ms as today.
- C: `[discard-check] on`, every `failed=0`, route complete (its timings are not compared).

- [ ] **Step 4: Record and restore**

Compare A and B per steady window (scene, frame, frames per 10 s) and A's `scan_us` against the GPU saved; write it into `local/notes/perf/task_plan_native.md`. Put the user's `vcsnx_env.txt` back (`local/notes/perf/switch-builds/backup-sd-2026-10-17/vcsnx_env.txt`, 986 B) and check its size over FTP.
