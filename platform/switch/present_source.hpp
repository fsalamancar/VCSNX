#pragma once
// The part of the GPU frame the screen shows (spec 2026-10-15 §2.5), as the UV offset and scale present.frag reads:
// the whole frame, or the pause and start menus' part (present_math.hpp menu_source).
#include "present_math.hpp"

#include <cstdint>

namespace vcsnx {

struct UvRect {
    float u{0.0f}, v{0.0f}, scale_u{1.0f}, scale_v{1.0f};
};

[[nodiscard]] constexpr UvRect uv_rect(const Rect &part, std::uint32_t frame_w, std::uint32_t frame_h) noexcept {
    if (part.w <= 0 || part.h <= 0 || frame_w == 0u || frame_h == 0u) return {};
    const float w = static_cast<float>(frame_w);
    const float h = static_cast<float>(frame_h);
    return {static_cast<float>(part.x) / w, static_cast<float>(part.y) / h, static_cast<float>(part.w) / w,
            static_cast<float>(part.h) / h};
}

} // namespace vcsnx
