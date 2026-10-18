# Cheaper post-processing (glow in three passes, FXAA taps after its exit) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Cut the Switch GPU's glow pass (5.1 ms) and FXAA pass (3.1 ms) without changing the image beyond 1/255.

**Architecture:**
- **Glow model.** A pure C++ model (`platform/switch/bloom_model.*`) computes today's glow and the three-pass glow over an
  RGBA8 frame. Its tests fix the index, margin and precision arithmetic.
- **Glow in Vulkan.** The Vulkan backend gets three small fullscreen passes, bright, horizontal and vertical, which
  mirror the model. They write the existing glow image, so the add pass is unchanged. `VCSNX_BLOOM_SEPARABLE=0` keeps
  today's pass.
- **FXAA.** `fxaa.frag` moves its four diagonal taps after the early exit.
- **Verification.** A Mac compare mode runs the old and new versions on the same frame and diffs them.

**Tech Stack:** C++20, GLSL 450 to SPIR-V (glslc, `cmake/vcsnx_vulkan.cmake`), Vulkan
(`vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp`), VCSNX tests (`tests/platform`,
`vcsnx_test::run`), Mac bench (`tools/run_mac.sh`, `tools/bench/route_newgame.pad`), Switch devkitA64, DBI FTP.

**Spec:** `docs/superpowers/specs/2026-10-17-cheaper-post-design.md` (66735f9).

## Global Constraints

- **Fidelity:** the image may differ from today's by at most 1/255 per channel. FXAA's change is bit-identical.
- **Standing decision (2026-10-14):** only invisible GPU changes; no lower resolution. Bloom, antialiasing, sharpen,
  4x AF and color grading stay.
- **Switch:** `VCSNX_BLOOM_SEPARABLE=0` restores today's glow pass with no rebuild. The three passes run only when the
  internal width and height are multiples of 4.
- **Measurement:** A/B on the same day with the same build (`[gpu-post]`, `VCSNX_PRESENT_PHASES=1`).
- **Branch:** `perf/gpu-measure` (spec 66735f9, diagnostics 3919c45).
- **Commits:** Conventional Commits. Each message ends with:

  ```
  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
  ```

## Review Focus

1. **Internal resolution not a multiple of 4.** For example, a custom 1366x768: the three passes cannot reproduce the
   glow's tap positions there, so today's pass must run. Test: Task 1, "only frames whose sides are multiples of 4".
2. **Bright pixels on the frame's edges and corners.** HUD elements and the sky meet the borders, where today's taps
   clamp to the edge. The glow there must stay within one step. Test: Task 1, "bright edges and corners".
3. **Threshold at its extremes** (0.0 and 0.99, from the ini). The bright pass divides by `max(1 - threshold, 1e-4)`.
   Within one step. Test: Task 1, "threshold extremes".
4. **The new passes fail to set up** (an attachment or a pipeline). The backend must keep today's glow and keep
   running, and say so in the log. Check: Task 2 step 6 log line, plus a run with the attachments forced to fail.
5. **Teardown.** Every image, view, framebuffer, render pass, pool, layout, pipeline and shader the new passes and the
   compare mode create is destroyed with the rest of the bloom resources. Check: Task 2 step 4 and Task 4 step 3 code.

---

## File Structure

| File | Responsibility |
|---|---|
| `platform/switch/bloom_model.hpp/.cpp` (new) | Pure: today's glow and the three-pass glow on the CPU, and when the three passes apply. |
| `tests/platform/test_bloom_model.cpp` (new) | Within-one-step checks on random, edge and threshold cases. |
| `vendor/vcs-recomp/profiles/vcs/host/shaders/bloom_bright.frag`, `bloom_horizontal.frag`, `bloom_vertical.frag` (new) | The three glow passes. |
| `vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa.frag` | Diagonal taps after the early exit. |
| `vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa_reference.frag` (new, Task 4) | Today's FXAA, for the compare mode only. |
| `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp` | Glow pass resources, recording, teardown, compare mode. |
| `cmake/vcsnx_vulkan.cmake`, `cmake/vcsnx_game.cmake`, `cmake/vcsnx_tests.cmake` | Shaders, model source, test. |

---

### Task 1: The glow model on the CPU

**Files:**
- Create: `platform/switch/bloom_model.hpp`, `platform/switch/bloom_model.cpp`
- Create: `tests/platform/test_bloom_model.cpp`
- Modify: `cmake/vcsnx_tests.cmake` (after the `test_world_mesh` line), `cmake/vcsnx_game.cmake` (sources, after
  `world_mesh.cpp`)

**Interfaces:**
- Produces:
  - `struct vcsnx::bloom::Frame { std::uint32_t width, height; std::vector<std::uint8_t> rgba; }`;
  - `struct vcsnx::bloom::GlowParams { float threshold{0.8f}; float intensity{0.6f}; }`;
  - `std::vector<std::uint8_t> glow_single_pass(const Frame&, const GlowParams&)`;
  - `std::vector<std::uint8_t> glow_three_passes(const Frame&, const GlowParams&)`;
  - `bool three_passes_supported(std::uint32_t width, std::uint32_t height)`.
- The glow output is (width/4) x (height/4) RGBA8.

- [ ] **Step 1: Write the failing tests**

```cpp
// The bloom glow's two forms (platform/switch/bloom_model.hpp): the three-pass glow must stay within one 8-bit step of
// today's single pass (docs/superpowers/specs/2026-10-17-cheaper-post-design.md §3.1).
#include "bloom_model.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <string>

namespace {

using vcsnx::bloom::Frame;
using vcsnx::bloom::GlowParams;

Frame filled(std::uint32_t w, std::uint32_t h, std::uint8_t value) {
    Frame f{w, h, std::vector<std::uint8_t>(static_cast<std::size_t>(w) * h * 4u, value)};
    for (std::size_t i = 3; i < f.rgba.size(); i += 4) f.rgba[i] = 255u;
    return f;
}

Frame random_frame(std::uint32_t w, std::uint32_t h, unsigned seed) {
    Frame f = filled(w, h, 0u);
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> byte(0, 255);
    for (std::size_t i = 0; i < f.rgba.size(); ++i)
        if (i % 4u != 3u) f.rgba[i] = static_cast<std::uint8_t>(byte(rng));
    return f;
}

void set(Frame &f, std::uint32_t x, std::uint32_t y, std::uint8_t value) {
    const std::size_t i = (static_cast<std::size_t>(y) * f.width + x) * 4u;
    f.rgba[i] = f.rgba[i + 1] = f.rgba[i + 2] = value;
}

int max_step(const std::vector<std::uint8_t> &a, const std::vector<std::uint8_t> &b) {
    int worst = a.size() == b.size() ? 0 : 999;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        worst = std::max(worst, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    return worst;
}

void require_within_one_step(const Frame &f, const GlowParams &p, const std::string &what) {
    const int worst = max_step(vcsnx::bloom::glow_single_pass(f, p), vcsnx::bloom::glow_three_passes(f, p));
    vcsnx_test::require(worst <= 1, what + ": worst difference " + std::to_string(worst));
}

}  // namespace

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"random frames stay within one step", [] {
             for (unsigned seed = 1; seed <= 12; ++seed) require_within_one_step(random_frame(64, 48, seed), {}, "64x48");
             require_within_one_step(random_frame(1280, 720, 99u), {}, "1280x720");
         }},
        {"bright edges and corners", [] {
             // Today's taps past the frame clamp to its edge: a bright first column glows more than the average of
             // the first two columns would.
             Frame f = filled(64, 48, 0u);
             for (std::uint32_t y = 0; y < f.height; ++y) {
                 set(f, 0, y, 255u);
                 set(f, f.width - 1u, y, 255u);
             }
             for (std::uint32_t x = 0; x < f.width; ++x) {
                 set(f, x, 0, 255u);
                 set(f, x, f.height - 1u, 255u);
             }
             require_within_one_step(f, {}, "bright borders");
             Frame corners = filled(64, 48, 0u);
             set(corners, 0, 0, 255u);
             set(corners, 63, 0, 255u);
             set(corners, 0, 47, 255u);
             set(corners, 63, 47, 255u);
             const auto glow = vcsnx::bloom::glow_single_pass(corners, {});
             require(glow[0] > 0u, "a bright corner glows");
             require_within_one_step(corners, {}, "bright corners");
         }},
        {"threshold extremes", [] {
             require_within_one_step(random_frame(64, 48, 7u), {0.0f, 0.6f}, "threshold 0");
             require_within_one_step(random_frame(64, 48, 8u), {0.99f, 0.6f}, "threshold 0.99");
             require_within_one_step(random_frame(64, 48, 9u), {0.8f, 1.0f}, "intensity 1");
         }},
        {"only frames whose sides are multiples of 4", [] {
             require(vcsnx::bloom::three_passes_supported(1280u, 720u), "720p");
             require(vcsnx::bloom::three_passes_supported(1920u, 1080u), "1080p");
             require(!vcsnx::bloom::three_passes_supported(1366u, 768u), "1366 wide");
             require(!vcsnx::bloom::three_passes_supported(1280u, 722u), "722 high");
             require(!vcsnx::bloom::three_passes_supported(0u, 720u), "empty");
         }},
    });
}
```

- [ ] **Step 2: Register the test and see it fail**

In `cmake/vcsnx_tests.cmake`, after the `test_world_mesh` line:

```cmake
vcsnx_add_test(test_bloom_model tests/platform/test_bloom_model.cpp platform/switch/bloom_model.cpp)
```

Run: `cmake --build build/mac --target test_bloom_model 2>&1 | grep -E "error" | head -3`
Expected: FAIL (`bloom_model.cpp` / `bloom_model.hpp` missing).

- [ ] **Step 3: Write the model**

```cpp
// platform/switch/bloom_model.hpp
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
```

```cpp
// platform/switch/bloom_model.cpp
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
```

Add `"${VCSNX_PLATFORM_DIR}/bloom_model.cpp"` to `cmake/vcsnx_game.cmake` after the `world_mesh.cpp` line. The backend
uses `three_passes_supported` in Task 2.

- [ ] **Step 4: Run the tests to see them pass**

Run: `cmake --build build/mac --target test_bloom_model && build/mac/bin/test_bloom_model`
Expected: four `ok` lines. If "random frames" or "bright edges" fails, the index or margin arithmetic is wrong. Fix the
model, never the bound.

- [ ] **Step 5: Commit**

```bash
git add platform/switch/bloom_model.hpp platform/switch/bloom_model.cpp tests/platform/test_bloom_model.cpp cmake/vcsnx_tests.cmake cmake/vcsnx_game.cmake
git commit -m "feat(post): CPU model of the glow in one pass and in three

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 2: The three glow passes on the GPU

**Files:**
- Create: `vendor/vcs-recomp/profiles/vcs/host/shaders/bloom_bright.frag`, `bloom_horizontal.frag`,
  `bloom_vertical.frag`
- Modify: `cmake/vcsnx_vulkan.cmake` (shader lists), `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp`

**Interfaces:**
- Consumes: `vcsnx::bloom::three_passes_supported` (Task 1).
- Produces:
  - `struct GlowPass`;
  - `VulkanGeState::glow_separable` and `glow_passes`;
  - `VkPipeline create_fullscreen_pipeline(VulkanGeState&, VkShaderModule vertex, VkShaderModule fragment,
    VkPipelineLayout, VkRenderPass)` (used again in Task 4);
  - the log line `[bloom] glow in three passes` / `[bloom] glow in one pass`.

- [ ] **Step 1: Write the shaders**

```glsl
// shaders/bloom_bright.frag
#version 450

// VCSNX (2026-10-17, docs/superpowers/specs/2026-10-17-cheaper-post-design.md §3.1): the glow's bright pass, one tap
// per 2x2 block of the frame. Texel p of this image holds the block starting at p - 5, tapped where bloom.frag tapped
// it (full-resolution coordinate p - 4), so the sampler clamps to the edge exactly as before.
layout(push_constant) uniform BloomPushConstants {
    vec2 texel_size;
    float threshold;
    float intensity;
} pc;

layout(set = 0, binding = 0) uniform sampler2D scene_color;

layout(location = 0) out vec4 out_color;

float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main() {
    vec2 position = floor(gl_FragCoord.xy) - 4.0;
    vec3 c = texture(scene_color, position * pc.texel_size).rgb;
    float l = luminance(c);
    float weight = max(l - pc.threshold, 0.0) / max(1.0 - pc.threshold, 1.0e-4);
    out_color = vec4(c * clamp(weight, 0.0, 1.0), 0.0);
}
```

```glsl
// shaders/bloom_horizontal.frag
#version 450

// VCSNX (2026-10-17): the glow's horizontal pass. Output (i, y) sums the five blocks 4i + 1 + 3k of the bright pass,
// which sit at its columns 4i + 6 + 3k; past the right edge every block reads the last column.
layout(set = 0, binding = 0) uniform sampler2D bright;

layout(location = 0) out vec4 out_color;

void main() {
    const float w[5] = float[5](0.06136, 0.24477, 0.38774, 0.24477, 0.06136);
    ivec2 size = textureSize(bright, 0);
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 sum = vec3(0.0);
    for (int k = -2; k <= 2; ++k) {
        int x = min(4 * p.x + 6 + 3 * k, size.x - 1);
        sum += texelFetch(bright, ivec2(x, p.y), 0).rgb * w[k + 2];
    }
    out_color = vec4(sum, 0.0);
}
```

```glsl
// shaders/bloom_vertical.frag
#version 450

// VCSNX (2026-10-17): the glow's vertical pass, into the quarter-resolution glow the add pass reads. Output (i, j)
// sums rows 4j + 6 + 3l of the horizontal pass, then applies bloom.frag's intensity and tint.
layout(push_constant) uniform BloomPushConstants {
    vec2 texel_size;
    float threshold;
    float intensity;
} pc;

layout(set = 0, binding = 0) uniform sampler2D horizontal;

layout(location = 0) out vec4 out_color;

void main() {
    const float w[5] = float[5](0.06136, 0.24477, 0.38774, 0.24477, 0.06136);
    ivec2 size = textureSize(horizontal, 0);
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 sum = vec3(0.0);
    for (int l = -2; l <= 2; ++l) {
        int y = min(4 * p.y + 6 + 3 * l, size.y - 1);
        sum += texelFetch(horizontal, ivec2(p.x, y), 0).rgb * w[l + 2];
    }
    out_color = vec4(sum * pc.intensity * vec3(1.0, 0.93, 0.97), 1.0);
}
```

In `cmake/vcsnx_vulkan.cmake`, append to the three lists, in order:
- `VCSNX_SHADER_STEMS`: `bloom_bright bloom_horizontal bloom_vertical`;
- `VCSNX_SHADER_EXTS`: `frag frag frag`;
- `VCSNX_SHADER_SYMBOLS`: `kBloomBrightFragSpv kBloomHorizontalFragSpv kBloomVerticalFragSpv`.

In the backend, next to `#include "bloom_add_frag_spv.h"`, add:

```cpp
#include "bloom_bright_frag_spv.h"
#include "bloom_horizontal_frag_spv.h"
#include "bloom_vertical_frag_spv.h"
#include "bloom_model.hpp"
```

- [ ] **Step 2: Build to check the shaders compile**

Run: `cmake --build build/mac 2>&1 | grep -E "error|Compiling bloom_" | head`
Expected: three "Compiling bloom_*.frag to SPIR-V" lines and no error.

- [ ] **Step 3: Add the state and the helpers**

Before `struct VulkanGeState`:

```cpp
#if defined(VCSNX)
// One fullscreen pass of the three-pass glow (docs/superpowers/specs/2026-10-17-cheaper-post-design.md §3.1): its
// target, input descriptor and pipeline. The vertical pass draws into bloom_image through bloom_render_pass and
// bloom_framebuffer, which it does not own.
struct GlowPass {
    VkImage image{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    VkRenderPass render_pass{VK_NULL_HANDLE};
    VkFramebuffer framebuffer{VK_NULL_HANDLE};
    bool owns_target{true};
    VkDescriptorPool pool{VK_NULL_HANDLE};
    VkDescriptorSet set{VK_NULL_HANDLE};
    VkPipelineLayout layout{VK_NULL_HANDLE};
    VkShaderModule shader{VK_NULL_HANDLE};
    VkPipeline pipeline{VK_NULL_HANDLE};
    std::uint32_t width{}, height{};
};
#endif
```

In `VulkanGeState`, after `VkPipeline bloom_add_pipeline{VK_NULL_HANDLE};`:

```cpp
    // VCSNX (2026-10-17): the glow in three passes (bright, horizontal, vertical); VCSNX_BLOOM_SEPARABLE=0, a frame
    // whose sides are not multiples of 4, or a failed setup keep bloom.frag's single pass.
    bool glow_separable{false};
    std::array<GlowPass, 3> glow_passes{};
```

After `create_shader_module`:

```cpp
#if defined(VCSNX)
// A fullscreen-triangle pipeline with no blending, for a one-attachment render pass.
[[nodiscard]] VkPipeline create_fullscreen_pipeline(VulkanGeState &s, VkShaderModule vertex, VkShaderModule fragment,
                                                    VkPipelineLayout layout, VkRenderPass render_pass) {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1u;
    viewport.scissorCount = 1u;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color_blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1u;
    color_blend.pAttachments = &blend;
    const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
    dynamic.pDynamicStates = dynamic_states.data();
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &vertex_input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &color_blend;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = render_pass;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return pipeline;
}

// A one-attachment render pass that leaves its image ready to be sampled.
[[nodiscard]] VkRenderPass create_sampled_target_pass(VulkanGeState &s, VkFormat format) {
    VkAttachmentDescription attachment{};
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // every texel is written
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ref{0u, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1u;
    subpass.pColorAttachments = &ref;
    VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount = 1u;
    info.pAttachments = &attachment;
    info.subpassCount = 1u;
    info.pSubpasses = &subpass;
    VkRenderPass pass = VK_NULL_HANDLE;
    if (vkCreateRenderPass(s.device, &info, nullptr, &pass) != VK_SUCCESS) return VK_NULL_HANDLE;
    return pass;
}

// The pass's own render pass and framebuffer (when it owns its target), its input descriptor and its pipeline.
[[nodiscard]] bool finish_glow_pass(VulkanGeState &s, GlowPass &pass, VkFormat format, VkImageView input,
                                    const std::uint32_t *spv, std::size_t spv_bytes, bool push) {
    if (pass.owns_target) {
        pass.render_pass = create_sampled_target_pass(s, format);
        if (pass.render_pass == VK_NULL_HANDLE) return false;
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = pass.render_pass;
        fb.attachmentCount = 1u;
        fb.pAttachments = &pass.view;
        fb.width = pass.width;
        fb.height = pass.height;
        fb.layers = 1u;
        if (vkCreateFramebuffer(s.device, &fb, nullptr, &pass.framebuffer) != VK_SUCCESS) return false;
    }
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1u};
    VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.maxSets = 1u;
    pool_info.poolSizeCount = 1u;
    pool_info.pPoolSizes = &size;
    if (vkCreateDescriptorPool(s.device, &pool_info, nullptr, &pass.pool) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = pass.pool;
    allocate.descriptorSetCount = 1u;
    allocate.pSetLayouts = &s.bloom_descriptor_layout;
    if (vkAllocateDescriptorSets(s.device, &allocate, &pass.set) != VK_SUCCESS) return false;
    VkDescriptorImageInfo image_info{s.bloom_sampler, input, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = pass.set;
    write.descriptorCount = 1u;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image_info;
    vkUpdateDescriptorSets(s.device, 1, &write, 0, nullptr);
    VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0u, sizeof(BloomPushConstants)};
    VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout_info.setLayoutCount = 1u;
    layout_info.pSetLayouts = &s.bloom_descriptor_layout;
    layout_info.pushConstantRangeCount = push ? 1u : 0u;
    layout_info.pPushConstantRanges = push ? &range : nullptr;
    if (vkCreatePipelineLayout(s.device, &layout_info, nullptr, &pass.layout) != VK_SUCCESS) return false;
    if (!create_shader_module(s, spv, spv_bytes, pass.shader)) return false;
    pass.pipeline = create_fullscreen_pipeline(s, s.bloom_vertex_shader, pass.shader, pass.layout, pass.render_pass);
    return pass.pipeline != VK_NULL_HANDLE;
}

void destroy_glow_pass(VulkanGeState &s, GlowPass &pass) noexcept {
    if (pass.pipeline != VK_NULL_HANDLE) vkDestroyPipeline(s.device, pass.pipeline, nullptr);
    if (pass.shader != VK_NULL_HANDLE) vkDestroyShaderModule(s.device, pass.shader, nullptr);
    if (pass.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(s.device, pass.layout, nullptr);
    if (pass.pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(s.device, pass.pool, nullptr);
    if (pass.owns_target) {
        if (pass.framebuffer != VK_NULL_HANDLE) vkDestroyFramebuffer(s.device, pass.framebuffer, nullptr);
        if (pass.render_pass != VK_NULL_HANDLE) vkDestroyRenderPass(s.device, pass.render_pass, nullptr);
        if (pass.view != VK_NULL_HANDLE) vkDestroyImageView(s.device, pass.view, nullptr);
        if (pass.image != VK_NULL_HANDLE) vkDestroyImage(s.device, pass.image, nullptr);
        if (pass.memory != VK_NULL_HANDLE) vkFreeMemory(s.device, pass.memory, nullptr);
    }
    pass = GlowPass{};
}
#endif
```

- [ ] **Step 4: Create them after the bloom setup, and destroy them with it**

In the backend's init function, right after the `[bloom] setup` fprintf, still inside the bloom `if` where
`create_attachment` is in scope:

```cpp
#if defined(VCSNX)
        if (s.bloom_enabled && vcsnx::bloom::three_passes_supported(s.width, s.height)) {
            const char *flag = VCS_ENV("VCSNX_BLOOM_SEPARABLE");
            const bool wanted = flag == nullptr || std::strcmp(flag, "0") != 0;
            GlowPass &bright = s.glow_passes[0], &horizontal = s.glow_passes[1], &vertical = s.glow_passes[2];
            constexpr VkFormat kGlowFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
            constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            bright.width = s.width + 5u;
            bright.height = s.height + 5u;
            horizontal.width = s.bloom_width;
            horizontal.height = s.height + 5u;
            vertical.owns_target = false;
            vertical.view = s.bloom_view;
            vertical.render_pass = s.bloom_render_pass;
            vertical.framebuffer = s.bloom_framebuffer;
            vertical.width = s.bloom_width;
            vertical.height = s.bloom_height;
            s.glow_separable =
                wanted &&
                create_attachment(kGlowFormat, kUsage, VK_IMAGE_ASPECT_COLOR_BIT, bright.image, bright.memory,
                                  bright.view, bright.width, bright.height) &&
                create_attachment(kGlowFormat, kUsage, VK_IMAGE_ASPECT_COLOR_BIT, horizontal.image, horizontal.memory,
                                  horizontal.view, horizontal.width, horizontal.height) &&
                finish_glow_pass(s, bright, kGlowFormat, s.color_view, kBloomBrightFragSpv,
                                 sizeof(kBloomBrightFragSpv), true) &&
                finish_glow_pass(s, horizontal, kGlowFormat, bright.view, kBloomHorizontalFragSpv,
                                 sizeof(kBloomHorizontalFragSpv), false) &&
                finish_glow_pass(s, vertical, kColorFormat, horizontal.view, kBloomVerticalFragSpv,
                                 sizeof(kBloomVerticalFragSpv), true);
            if (!s.glow_separable)
                for (GlowPass &pass : s.glow_passes) destroy_glow_pass(s, pass);
        }
        std::fprintf(stderr, "[bloom] glow in %s\n", s.glow_separable ? "three passes" : "one pass");
#endif
```

In the teardown, before `if (s.bloom_add_pipeline != VK_NULL_HANDLE)`:

```cpp
        for (GlowPass &pass : s.glow_passes) destroy_glow_pass(s, pass);
        s.glow_separable = false;
```

- [ ] **Step 5: Record them in place of bloom.frag's pass**

Before the bloom block in the frame recording, add the recording helpers (next to `stamp_gpu`):

```cpp
#if defined(VCSNX)
void record_glow_pass(VulkanGeState &s, const GlowPass &pass, const BloomPushConstants *push) noexcept {
    VkClearValue clear{};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = pass.render_pass;
    begin.framebuffer = pass.framebuffer;
    begin.renderArea.extent = {pass.width, pass.height};
    begin.clearValueCount = 1u;
    begin.pClearValues = &clear;
    vkCmdBeginRenderPass(s.command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{};
    viewport.width = static_cast<float>(pass.width);
    viewport.height = static_cast<float>(pass.height);
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(s.command_buffer, 0, 1, &viewport);
    VkRect2D scissor{{0, 0}, {pass.width, pass.height}};
    vkCmdSetScissor(s.command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pass.pipeline);
    vkCmdBindDescriptorSets(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pass.layout, 0, 1, &pass.set, 0, nullptr);
    if (push != nullptr)
        vkCmdPushConstants(s.command_buffer, pass.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*push), push);
    vkCmdDraw(s.command_buffer, 3u, 1u, 0u, 0u);
    vkCmdEndRenderPass(s.command_buffer);
}

// The next pass samples what this one wrote.
void glow_read_barrier(VulkanGeState &s, VkImage image) noexcept {
    transition_image(s.command_buffer, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

void record_glow_passes(VulkanGeState &s) noexcept {
    BloomPushConstants push{};
    push.texel_size[0] = 1.0f / static_cast<float>(s.width);
    push.texel_size[1] = 1.0f / static_cast<float>(s.height);
    push.threshold = s.bloom_threshold;
    push.intensity = s.bloom_intensity;
    record_glow_pass(s, s.glow_passes[0], &push);
    glow_read_barrier(s, s.glow_passes[0].image);
    record_glow_pass(s, s.glow_passes[1], nullptr);
    glow_read_barrier(s, s.glow_passes[1].image);
    record_glow_pass(s, s.glow_passes[2], &push);
}
#endif
```

In the bloom block, `stamp_gpu(s, s.command_buffer, vcsnx::kStampGlowStart);` and the `vkCmdBeginRenderPass(... &bloom_begin ...)`
... `vkCmdEndRenderPass(s.command_buffer);` that follows (bloom.frag's pass) become:

```cpp
#if defined(VCSNX)
        stamp_gpu(s, s.command_buffer, vcsnx::kStampGlowStart);
        if (s.glow_separable) {
            record_glow_passes(s);
        } else {
#endif
        vkCmdBeginRenderPass(s.command_buffer, &bloom_begin, VK_SUBPASS_CONTENTS_INLINE);
        // (bloom.frag's viewport, scissor, pipeline, descriptor, push constants and draw, unchanged)
        vkCmdEndRenderPass(s.command_buffer);
#if defined(VCSNX)
        }
#endif
```

The glow image is left SHADER_READ_ONLY by either path, so the transition before the add pass is unchanged.

- [ ] **Step 6: Build, run the suite, check the Mac**

Run:

```bash
cmake --build build/mac 2>&1 | grep -cE " error|FAILED"
ctest --test-dir build/mac 2>&1 | grep -E "tests passed|Failed"
cmake --build build/mac-prof 2>&1 | grep -cE " error|FAILED"
```

Expected: `0`, 100% of tests pass, `0`.

Then run the Mac route to 3D with `VCSNX_PRESENT_PHASES=1` (scratchpad `run_shot.sh` style). Check:

- the log has `[bloom] glow in three passes`;
- `[gpu-post]` lines appear;
- the 240 s screenshot looks like today's.

Run it again with `VCSNX_BLOOM_SEPARABLE=0`. Expected: `[bloom] glow in one pass`.

For Review Focus 4, temporarily make the bright attachment fail: pass `0u` as its width. Expected:
`[bloom] glow in one pass` and the game runs. Revert, and rebuild.

- [ ] **Step 7: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/shaders/bloom_bright.frag vendor/vcs-recomp/profiles/vcs/host/shaders/bloom_horizontal.frag vendor/vcs-recomp/profiles/vcs/host/shaders/bloom_vertical.frag cmake/vcsnx_vulkan.cmake vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp
git commit -m "perf(post): the glow in three passes with contiguous reads

VCSNX_BLOOM_SEPARABLE=0 keeps bloom.frag's single pass.

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 3: FXAA reads its diagonals after the early exit

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa.frag`

- [ ] **Step 1: Move the four diagonal taps**

Delete these four lines from the block of nine taps at the top of `main`:

```glsl
    vec3 rgb_nw = texture(scene_color, v_uv + vec2(-pc.texel_size.x, -pc.texel_size.y)).rgb;
    vec3 rgb_ne = texture(scene_color, v_uv + vec2(pc.texel_size.x, -pc.texel_size.y)).rgb;
    vec3 rgb_sw = texture(scene_color, v_uv + vec2(-pc.texel_size.x, pc.texel_size.y)).rgb;
    vec3 rgb_se = texture(scene_color, v_uv + vec2(pc.texel_size.x, pc.texel_size.y)).rgb;
```

and insert them, followed by this comment, right after the early exit's closing brace (before `float luma_nw = luma(rgb_nw);`):

```glsl
    // VCSNX (2026-10-17): the diagonals are read only past the early exit, which never uses them: a flat pixel reads
    // 5 taps instead of 9, and every output is the same.
```

- [ ] **Step 2: Build and run the suite**

Run: `cmake --build build/mac 2>&1 | grep -E "error|Compiling fxaa" | head -3 && ctest --test-dir build/mac 2>&1 | grep -E "tests passed|Failed"`
Expected: "Compiling fxaa.frag to SPIR-V", no error, 100% of tests pass. Task 4 checks that the output is the same.

- [ ] **Step 3: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa.frag
git commit -m "perf(post): FXAA reads its diagonal taps only past its early exit

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 4: Compare mode on the Mac

**Files:**
- Create: `vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa_reference.frag`. This is the file as it was before Task 3:
  `git show HEAD~1:vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa.frag`, with a first comment line saying it is
  kept only for `VCSNX_POST_COMPARE`.
- Modify: `cmake/vcsnx_vulkan.cmake` (stem `fxaa_reference`, ext `frag`, symbol `kFxaaReferenceFragSpv`),
  `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp`

**Interfaces:**
- Consumes: `create_fullscreen_pipeline`, `glow_separable` (Task 2).
- Produces: `VCSNX_POST_COMPARE=N`, which writes `[post-compare] frames=.. glow_max=.. fxaa_max=..` and aborts on a
  difference above the bound.

- [ ] **Step 1: State**

In `VulkanGeState` (VCSNX), after `glow_passes`:

```cpp
    // VCSNX_POST_COMPARE=N (Mac): on N frames, one every 30, today's glow and FXAA run beside the new ones and the
    // four images are read back and compared (docs/superpowers/specs/2026-10-17-cheaper-post-design.md §4).
    std::uint32_t compare_left{};
    std::uint32_t compare_countdown{};
    bool compare_pending{};
    VkImage compare_glow_image{VK_NULL_HANDLE};
    VkDeviceMemory compare_glow_memory{VK_NULL_HANDLE};
    VkImageView compare_glow_view{VK_NULL_HANDLE};
    VkFramebuffer compare_glow_framebuffer{VK_NULL_HANDLE};
    VkImage compare_fxaa_image{VK_NULL_HANDLE};
    VkDeviceMemory compare_fxaa_memory{VK_NULL_HANDLE};
    VkImageView compare_fxaa_view{VK_NULL_HANDLE};
    VkFramebuffer compare_fxaa_framebuffer{VK_NULL_HANDLE};
    VkShaderModule compare_fxaa_shader{VK_NULL_HANDLE};
    VkPipeline compare_fxaa_pipeline{VK_NULL_HANDLE};
    VkBuffer compare_buffer{VK_NULL_HANDLE};  // glow new, glow old, fxaa new, fxaa old
    VkDeviceMemory compare_memory{VK_NULL_HANDLE};
    std::uint64_t compared_frames{};
    int compare_glow_max{};
    int compare_fxaa_max{};
```

Add `VK_IMAGE_USAGE_TRANSFER_SRC_BIT` to `s.bloom_image`'s usage in its `create_attachment` call. The compare mode
copies the glow out of it.

- [ ] **Step 2: Setup**

After the FXAA setup (where `s.fxaa_enabled` is set), still in the init function:

```cpp
#if defined(VCSNX)
    if (const char *n = VCS_ENV("VCSNX_POST_COMPARE"); n != nullptr && s.glow_separable && s.fxaa_enabled &&
                                                       !s.smaa_ready) {
        const auto frames = static_cast<std::uint32_t>(std::strtoul(n, nullptr, 10));
        constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        const VkDeviceSize glow_bytes = static_cast<VkDeviceSize>(s.bloom_width) * s.bloom_height * 4u;
        const VkDeviceSize frame_bytes = static_cast<VkDeviceSize>(s.width) * s.height * 4u;
        bool ok = frames > 0u &&
                  create_attachment(kColorFormat, kUsage, VK_IMAGE_ASPECT_COLOR_BIT, s.compare_glow_image,
                                    s.compare_glow_memory, s.compare_glow_view, s.bloom_width, s.bloom_height) &&
                  create_attachment(kColorFormat, kUsage, VK_IMAGE_ASPECT_COLOR_BIT, s.compare_fxaa_image,
                                    s.compare_fxaa_memory, s.compare_fxaa_view) &&
                  create_buffer(s, 2u * glow_bytes + 2u * frame_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                s.compare_buffer, s.compare_memory) &&
                  create_shader_module(s, kFxaaReferenceFragSpv, sizeof(kFxaaReferenceFragSpv),
                                       s.compare_fxaa_shader);
        if (ok) {
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass = s.bloom_render_pass;
            fb.attachmentCount = 1u;
            fb.pAttachments = &s.compare_glow_view;
            fb.width = s.bloom_width;
            fb.height = s.bloom_height;
            fb.layers = 1u;
            ok = vkCreateFramebuffer(s.device, &fb, nullptr, &s.compare_glow_framebuffer) == VK_SUCCESS;
            fb.renderPass = s.fxaa_render_pass;
            fb.pAttachments = &s.compare_fxaa_view;
            fb.width = s.width;
            fb.height = s.height;
            ok = ok && vkCreateFramebuffer(s.device, &fb, nullptr, &s.compare_fxaa_framebuffer) == VK_SUCCESS;
            s.compare_fxaa_pipeline = ok ? create_fullscreen_pipeline(s, s.fxaa_vertex_shader, s.compare_fxaa_shader,
                                                                      s.fxaa_pipeline_layout, s.fxaa_render_pass)
                                         : VK_NULL_HANDLE;
            ok = ok && s.compare_fxaa_pipeline != VK_NULL_HANDLE;
        }
        s.compare_left = ok ? frames : 0u;
        std::fprintf(stderr, "[post-compare] %s for %u frames\n", ok ? "on" : "setup FAILED", frames);
    }
#endif
```

The reference FXAA uses the FXAA pipeline's own vertex shader (`s.fxaa_vertex_shader`), so its triangle and `v_uv` are
the same as the new FXAA's.

Teardown, next to the glow passes' teardown: destroy `compare_fxaa_pipeline`, `compare_fxaa_shader`, both compare
framebuffers, views, images and memories, and `compare_buffer` and `compare_memory`. Destroy each one only when it is
not `VK_NULL_HANDLE`, in the style of the surrounding teardown.

- [ ] **Step 3: Record the reference passes and the copies**

Helpers, next to `record_glow_passes`:

```cpp
#if defined(VCSNX)
void copy_to_compare(VulkanGeState &s, VkImage image, std::uint32_t width, std::uint32_t height,
                     VkDeviceSize offset) noexcept {
    VkBufferImageCopy region{};
    region.bufferOffset = offset;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1u;
    region.imageExtent = {width, height, 1u};
    vkCmdCopyImageToBuffer(s.command_buffer, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.compare_buffer, 1, &region);
}

// After the new glow: bloom.frag's glow into the compare image, then both copied out; the glow goes back to
// SHADER_READ_ONLY for the add pass.
void record_glow_compare(VulkanGeState &s) noexcept {
    VkClearValue clear{};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = s.bloom_render_pass;
    begin.framebuffer = s.compare_glow_framebuffer;
    begin.renderArea.extent = {s.bloom_width, s.bloom_height};
    begin.clearValueCount = 1u;
    begin.pClearValues = &clear;
    vkCmdBeginRenderPass(s.command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{};
    viewport.width = static_cast<float>(s.bloom_width);
    viewport.height = static_cast<float>(s.bloom_height);
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(s.command_buffer, 0, 1, &viewport);
    VkRect2D scissor{{0, 0}, {s.bloom_width, s.bloom_height}};
    vkCmdSetScissor(s.command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.bloom_pipeline);
    vkCmdBindDescriptorSets(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.bloom_pipeline_layout, 0, 1,
                            &s.bloom_descriptor_set, 0, nullptr);
    BloomPushConstants push{};
    push.texel_size[0] = 1.0f / static_cast<float>(s.width);
    push.texel_size[1] = 1.0f / static_cast<float>(s.height);
    push.threshold = s.bloom_threshold;
    push.intensity = s.bloom_intensity;
    vkCmdPushConstants(s.command_buffer, s.bloom_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(s.command_buffer, 3u, 1u, 0u, 0u);
    vkCmdEndRenderPass(s.command_buffer);
    for (const VkImage image : {s.bloom_image, s.compare_glow_image})
        transition_image(s.command_buffer, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT);
    const VkDeviceSize glow_bytes = static_cast<VkDeviceSize>(s.bloom_width) * s.bloom_height * 4u;
    copy_to_compare(s, s.bloom_image, s.bloom_width, s.bloom_height, 0u);
    copy_to_compare(s, s.compare_glow_image, s.bloom_width, s.bloom_height, glow_bytes);
    transition_image(s.command_buffer, s.bloom_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

// After the new FXAA (fxaa_image left TRANSFER_SRC by its pass): today's FXAA into the compare image, then both
// copied out.
void record_fxaa_compare(VulkanGeState &s) noexcept {
    VkClearValue clear{};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = s.fxaa_render_pass;
    begin.framebuffer = s.compare_fxaa_framebuffer;
    begin.renderArea.extent = {s.width, s.height};
    begin.clearValueCount = 1u;
    begin.pClearValues = &clear;
    vkCmdBeginRenderPass(s.command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{};
    viewport.width = static_cast<float>(s.width);
    viewport.height = static_cast<float>(s.height);
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(s.command_buffer, 0, 1, &viewport);
    VkRect2D scissor{{0, 0}, {s.width, s.height}};
    vkCmdSetScissor(s.command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.compare_fxaa_pipeline);
    vkCmdBindDescriptorSets(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.fxaa_pipeline_layout, 0, 1,
                            &s.fxaa_descriptor_set, 0, nullptr);
    FxaaPushConstants push{};
    push.texel_size[0] = 1.0f / static_cast<float>(s.width);
    push.texel_size[1] = 1.0f / static_cast<float>(s.height);
    vkCmdPushConstants(s.command_buffer, s.fxaa_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(s.command_buffer, 3u, 1u, 0u, 0u);
    vkCmdEndRenderPass(s.command_buffer);
    const VkDeviceSize glow_bytes = static_cast<VkDeviceSize>(s.bloom_width) * s.bloom_height * 4u;
    const VkDeviceSize frame_bytes = static_cast<VkDeviceSize>(s.width) * s.height * 4u;
    copy_to_compare(s, s.fxaa_image, s.width, s.height, 2u * glow_bytes);
    copy_to_compare(s, s.compare_fxaa_image, s.width, s.height, 2u * glow_bytes + frame_bytes);
}
#endif
```

In the frame recording:

- At the start of the bloom block, decide whether this frame compares:

  ```cpp
  #if defined(VCSNX)
      const bool compare_frame = s.compare_left > 0u && !s.compare_pending && s.compare_countdown++ % 30u == 0u;
  #endif
  ```

- After `record_glow_passes(s);` add `if (compare_frame) record_glow_compare(s);`.
- After the FXAA pass's `vkCmdEndRenderPass` (the non-SMAA `else` branch), add
  `if (compare_frame) record_fxaa_compare(s);`.
- After both: `if (compare_frame) s.compare_pending = true;`.

- [ ] **Step 4: Compare after the frame**

In `collect_frame_diagnostics`, before `collect_draw_profile(s);`:

```cpp
    if (s.compare_pending) {
        s.compare_pending = false;
        void *mapped = nullptr;
        const std::size_t glow_bytes = static_cast<std::size_t>(s.bloom_width) * s.bloom_height * 4u;
        const std::size_t frame_bytes = static_cast<std::size_t>(s.width) * s.height * 4u;
        if (vkMapMemory(s.device, s.compare_memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS) {
            const auto *bytes = static_cast<const std::uint8_t *>(mapped);
            const auto worst = [](const std::uint8_t *a, const std::uint8_t *b, std::size_t n, std::size_t &at) {
                int w = 0;
                for (std::size_t i = 0; i < n; ++i) {
                    if (i % 4u == 3u) continue;
                    const int d = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
                    if (d > w) {
                        w = d;
                        at = i / 4u;
                    }
                }
                return w;
            };
            std::size_t glow_at = 0, fxaa_at = 0;
            const int glow = worst(bytes, bytes + glow_bytes, glow_bytes, glow_at);
            const int fxaa = worst(bytes + 2u * glow_bytes, bytes + 2u * glow_bytes + frame_bytes, frame_bytes, fxaa_at);
            vkUnmapMemory(s.device, s.compare_memory);
            s.compare_glow_max = std::max(s.compare_glow_max, glow);
            s.compare_fxaa_max = std::max(s.compare_fxaa_max, fxaa);
            ++s.compared_frames;
            --s.compare_left;
            std::fprintf(stderr, "[post-compare] frames=%llu glow_max=%d fxaa_max=%d\n",
                         static_cast<unsigned long long>(s.compared_frames), s.compare_glow_max, s.compare_fxaa_max);
            if (glow > 1 || fxaa != 0) {
                std::fprintf(stderr, "[post-compare] FAILED: glow %d at glow pixel (%zu, %zu), fxaa %d at (%zu, %zu)\n",
                             glow, glow_at % s.bloom_width, glow_at / s.bloom_width, fxaa, fxaa_at % s.width,
                             fxaa_at / s.width);
                std::abort();
            }
        }
    }
```

- [ ] **Step 5: Build and run the Mac route in compare mode**

Run (as in Task 2 step 6):

```bash
VCSNX_POST_COMPARE=20 VCSNX_BUILD_DIR=$PWD/build/mac-prof VCSNX_PAD_SCRIPT=$PWD/tools/bench/route_newgame.pad \
  tools/run_mac.sh ~/Documents/VCSNative/PSP_DATA > $S/post1/stdout.log 2> $S/post1/stderr.log
```

`$S` is the session scratchpad. The Mac uses the console's settings: `config/VCSNative.ini`, with SimulateHDR and
SMAA as on the console. If the Mac ini differs, run with the console's ini copied over the Mac's for this run, then
restore the Mac's.

Expected:
- `[post-compare] on for 20 frames`;
- twenty `[post-compare] frames=N` lines with `glow_max` ≤ 1 and `fxaa_max=0`;
- no `FAILED`;
- the route reaches `quit`.

- [ ] **Step 6: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/shaders/fxaa_reference.frag cmake/vcsnx_vulkan.cmake vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp
git commit -m "test(post): compare the new glow and FXAA with today's on the same frames

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 5: Switch build and same-day A/B

**Files:**
- Modify: `local/notes/perf/task_plan_native.md` (results)

- [ ] **Step 1: Build for the Switch**

Run: `DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM cmake --build build/switch-fast -j6`

Copy `vcsnx.nro`, `vcs_game.so`, `route_newgame.pad` and two env files into
`local/notes/perf/switch-builds/post-1/`. Both env files are `gpu-measure-1/vcsnx_env.txt`; the second adds
`VCSNX_BLOOM_SEPARABLE=0`.

- [ ] **Step 2: Session A (new), then B (`VCSNX_BLOOM_SEPARABLE=0`)**

Upload over DBI FTP, one file at a time, and check the sizes. The user runs the route in each session. Download
`perf.log`, `vcsnx_boot.log` and `vcsnx_stderr.log` into `local/console-logs/<date>-post-{new,old}/`.

- [ ] **Step 3: Compare and record**

From `[gpu-post]` and `[gpu-phases]`, compare per window: glow, blend (FXAA) and total. Also compare game fps
(`python3 -I tools/timeline_gaps.py`). Record the result in `task_plan_native.md`, then put the user's
`vcsnx_env.txt` back (`switch-builds/backup-sd-2026-10-17/vcsnx_env.txt`).

Expected:
- the glow (three passes) at 1.2-2.0 ms, against 5.1;
- FXAA at 1.7-2.1 ms in both sessions, since both run the new FXAA;
- the frame about 4.5 ms shorter in A than in today's measurement (37.3 ms).
