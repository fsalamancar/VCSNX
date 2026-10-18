// VCSNX's loading screen as one RGBA picture (platform/switch/loading_frame.hpp): the artwork and the bar the game
// draws at its bottom left, for presenting through Vulkan; SDL draws the same bar from loading_bar().
#include "loading_frame.hpp"
#include "test_support.hpp"

#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the bar where the game draws its own", [] {
             const vcsnx::LoadingBar bar = vcsnx::loading_bar(1000, 1000, 0.5f, 0);
             require(bar.x == 51 && bar.w == 238 && bar.y == 882 && bar.h == 44, "track");
             require(bar.fill_x == 51 && bar.fill_w == 119, "half filled");
         }},
        {"with no wait to follow a quarter goes back and forth", [] {
             const vcsnx::LoadingBar start = vcsnx::loading_bar(1000, 1000, -1.0f, 0);
             const vcsnx::LoadingBar middle = vcsnx::loading_bar(1000, 1000, -1.0f, 1600);
             require(start.fill_w == 59 && start.fill_x == 51, "a quarter at the left");
             require(middle.fill_x == 51 + (238 - 59), "at the right after 1600 ms");
         }},
        {"the bar is at least 6 pixels tall", [] {
             require(vcsnx::loading_bar(480, 100, 0.0f, 0).h == 6, "small boxes");
         }},
        {"the artwork with the bar over it, at the artwork's size", [] {
             vcsnx::HdImage art;
             art.width = 100u;
             art.height = 100u;
             art.rgba.assign(100u * 100u * 4u, 0u);  // black
             std::vector<std::uint8_t> out;
             std::uint32_t w = 0, h = 0;
             vcsnx::compose_loading_frame(&art, 1.0f, 0, out, w, h);
             require(w == 100u && h == 100u && out.size() == 100u * 100u * 4u, "same size");
             const auto at = [&](int x, int y) { return &out[(static_cast<std::size_t>(y) * 100u + x) * 4u]; };
             require(at(0, 0)[0] == 0u, "the artwork outside the bar");
             require(at(10, 90)[0] == 255u && at(10, 90)[1] == 130u && at(10, 90)[2] == 230u, "the pink fill");
         }},
        {"the picture is made once per artwork; later ticks only redraw the bar", [] {
             // Final review #4 (2026-10-15): copying a 2048 x 1024 HD artwork twice, 20 times a second, on core 0 (where the
             // HD preload's worker loads during the same screen).
             vcsnx::HdImage art;
             art.width = 200u;
             art.height = 100u;
             art.rgba.assign(200u * 100u * 4u, 10u);
             vcsnx::LoadingFrameCache cache;
             std::uint32_t w = 0, h = 0;
             (void)cache.frame(&art, 1u, -1.0f, 0, 1280u, 720u, w, h);
             const std::vector<std::uint8_t> &later = cache.frame(&art, 1u, -1.0f, 800, 1280u, 720u, w, h);
             require(cache.compositions() == 1u, "one copy of the artwork");
             require(w == 200u && h == 100u, "its size");
             const vcsnx::LoadingBar start = vcsnx::loading_bar(200, 100, -1.0f, 0);
             const vcsnx::LoadingBar moved = vcsnx::loading_bar(200, 100, -1.0f, 800);
             require(moved.fill_x != start.fill_x, "the fill moved");
             const auto at = [&](int x, int y) { return &later[(static_cast<std::size_t>(y) * 200u + x) * 4u]; };
             require(at(start.fill_x, start.y)[1] != 130u, "no pink left where the fill was");
             require(at(moved.fill_x, moved.y)[1] == 130u, "pink where it is now");
             (void)cache.frame(&art, 2u, -1.0f, 900, 1280u, 720u, w, h);
             require(cache.compositions() == 2u, "a new artwork");
         }},
        {"an artwork larger than the screen is shrunk to fit it", [] {
             vcsnx::HdImage art;
             art.width = 2048u;
             art.height = 1024u;
             art.rgba.assign(2048u * 1024u * 4u, 0u);
             vcsnx::LoadingFrameCache cache;
             std::uint32_t w = 0, h = 0;
             const std::vector<std::uint8_t> &frame = cache.frame(&art, 1u, 0.5f, 0, 1280u, 720u, w, h);
             require(w == 1280u && h == 640u && frame.size() == 1280u * 640u * 4u, "same shape, within 1280 x 720");
         }},
        {"no artwork: a black PSP-sized picture with the bar", [] {
             std::vector<std::uint8_t> out;
             std::uint32_t w = 0, h = 0;
             vcsnx::compose_loading_frame(nullptr, -1.0f, 0, out, w, h);
             require(w == 480u && h == 272u && out.size() == 480u * 272u * 4u, "480 x 272");
         }},
    });
}
