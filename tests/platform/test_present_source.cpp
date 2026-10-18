// The part of the GPU frame the screen shows, as the present pass's UV offset and scale (platform/switch/present_source.hpp).
#include "present_source.hpp"
#include "test_support.hpp"

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the whole frame when no part is chosen", [] {
             const vcsnx::UvRect whole = vcsnx::uv_rect({}, 1280u, 720u);
             require(whole.u == 0.0f && whole.v == 0.0f && whole.scale_u == 1.0f && whole.scale_v == 1.0f, "whole");
         }},
        {"the menu's 480 x 272 part of a 512 x 320 logical frame", [] {
             // present_math.hpp menu_source: 1280 x 720 -> 1200 x 612 at the top left.
             const vcsnx::Rect part = vcsnx::menu_source(1280u, 720u, 512.0f, 320.0f);
             const vcsnx::UvRect uv = vcsnx::uv_rect(part, 1280u, 720u);
             require(uv.u == 0.0f && uv.v == 0.0f, "top left");
             require(uv.scale_u == 1200.0f / 1280.0f && uv.scale_v == 612.0f / 720.0f, "its share of the frame");
         }},
        {"a frame of no size shows everything", [] {
             const vcsnx::UvRect uv = vcsnx::uv_rect({0, 0, 10, 10}, 0u, 0u);
             require(uv.scale_u == 1.0f && uv.scale_v == 1.0f, "whole");
         }},
    });
}
