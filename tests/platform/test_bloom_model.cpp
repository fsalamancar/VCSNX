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
