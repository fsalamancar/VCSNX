#pragma once
// VCSNX's loading screen as one RGBA picture (spec 2026-10-15 §2.4): the artwork and the bar the game draws at its
// bottom left, for presenting through Vulkan (ge_gpu_backend_present_rgba). SDL draws the same bar from loading_bar().
#include "hd_preload.hpp"

#include <cstdint>
#include <vector>

namespace vcsnx {

struct LoadingBar {
    int x{}, y{}, w{}, h{};
    int fill_x{}, fill_w{};
};

// The track and its fill in a box_w x box_h picture. fraction >= 0: that much filled; below 0 (no wait to follow) a
// quarter of the track goes back and forth every 1600 ms so it never looks stuck.
[[nodiscard]] LoadingBar loading_bar(int box_w, int box_h, float fraction, long long now_ms) noexcept;

// The artwork (or, without one, 480 x 272 black) with the bar over it: a white track at alpha 235 and an opaque pink
// fill (the author's screenshot, 2026-10-14), at the artwork's own size.
void compose_loading_frame(const HdImage *art, float fraction, long long now_ms, std::vector<std::uint8_t> &rgba,
                           std::uint32_t &width, std::uint32_t &height);

// The same picture, 20 times a second without copying the artwork each time (final review, 2026-10-15: a 2048 x 1024 HD
// artwork copied twice a tick on core 0, where the HD preload's worker loads during this screen). The artwork is
// copied once per `version`, shrunk to fit max_w x max_h (the screen) when larger; each call only redraws the bar.
class LoadingFrameCache {
public:
    [[nodiscard]] const std::vector<std::uint8_t> &frame(const HdImage *art, std::uint64_t version, float fraction,
                                                         long long now_ms, std::uint32_t max_w, std::uint32_t max_h,
                                                         std::uint32_t &width, std::uint32_t &height);
    [[nodiscard]] std::size_t compositions() const noexcept { return compositions_; }

private:
    std::vector<std::uint8_t> base_;   // the artwork as shown, without the bar
    std::vector<std::uint8_t> frame_;  // base_ with the bar
    std::uint32_t width_{}, height_{};
    std::uint64_t version_{};
    bool made_{false};
    bool had_art_{false};
    std::size_t compositions_{};
};

} // namespace vcsnx
