#pragma once
// The scene's GPU time draw by draw (VCSNX_GPU_DRAWS=1, ge_gpu_backend_vulkan.cpp). Switch session J (2026-10-14): with
// the GPU busy 99% of the time the scene took 27-35 ms of a 42-50 ms frame. Every 10 s one frame gets a timestamp after
// each draw of its scene; these lines say which draws take the time: by kind, by blending and depth writes (most of
// the game's draws blend and write depth), by texture size, and the costliest ones. The stamps keep each draw from
// overlapping the next, so that frame is slower.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace vcsnx {

struct DrawSample {
    char kind{'S'};                    // 'S' transformed by the CPU, 'H' on the GPU, 'K' the sky fill, 'C' the clouds
    std::uint32_t vertices{};          // or indices, for an indexed draw
    std::uint32_t pipeline_key{};      // the backend's pipeline_key(): depth test, depth write, ..., blend at 5-7
    std::uint32_t texture_width{};     // 0 when untextured
    std::uint32_t texture_height{};
    std::uint32_t scissor_permille{};  // the scissor's share of the PSP screen, x1000
    // 2026-10-17 (native renderer, scene measurement): which of the scene's time is the world and what the big
    // polygons are.
    bool world{};                      // the packed 0x0115 path: the map's strips
    bool alpha_test{};
    std::uint64_t samples{};           // pixels the draw wrote (an occlusion query); 0 when unknown
};

inline constexpr std::size_t kMaxProfiledDraws = 2047;

// ticks[0] before the first draw, ticks[i + 1] after draw i. Empty when they do not match.
[[nodiscard]] std::vector<std::string> gpu_draw_report(const std::vector<DrawSample> &draws,
                                                       const std::vector<std::uint64_t> &ticks, double period_ns,
                                                       std::size_t top);

} // namespace vcsnx
