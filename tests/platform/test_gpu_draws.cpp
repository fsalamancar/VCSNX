// The scene's GPU time draw by draw (platform/switch/gpu_draws.hpp): which draws of a sampled frame take the GPU's time,
// by kind, blending and texture size, and the costliest ones.
#include "gpu_draws.hpp"
#include "test_support.hpp"

#include <string>
#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"a frame's draws by kind, by blending and depth writes, by texture size, and the costliest", [] {
             // Switch session J (2026-10-14): the scene took 27-35 ms of a 42-50 ms GPU frame.
             std::vector<vcsnx::DrawSample> draws(3);
             draws[0] = {'H', 3000u, 0x003u, 256u, 256u, 1000u};    // opaque world: depth test + write
             draws[1] = {'S', 6u, (1u << 5u) | 0x1u, 64u, 64u, 1000u}; // blended, depth test only
             draws[2] = {'K', 3u, 0u, 0u, 0u, 1000u};               // the sky fill, untextured
             // Ticks of 1 ns: 0 before the first draw, then 5 ms, 1 ms and 0.5 ms.
             const std::vector<std::uint64_t> ticks{0u, 5'000'000u, 6'000'000u, 6'500'000u};
             const auto lines = vcsnx::gpu_draw_report(draws, ticks, 1.0, 2u);
             require(lines.size() == 6u, "summary, blending, textures, origin and two draws");
             require(lines[0] == "[gpu-draws] draws=3 total=6.50 ms; S n=1 1.00 | H n=1 5.00 | K n=1 0.50 | C n=0 0.00",
                     "got: " + lines[0]);
             require(lines[1] == "[gpu-draws] opaque n=1 5.00 | blend+write n=0 0.00 | blend n=1 1.00 | depth-only n=0 0.00 "
                                 "| other n=1 0.50",
                     "got: " + lines[1]);
             require(lines[2] == "[gpu-draws] texture none n=1 0.50 | <=64 n=1 1.00 | <=128 n=0 0.00 | <=256 n=1 5.00 "
                                 "| <=512 n=0 0.00 | >512 n=0 0.00",
                     "got: " + lines[2]);
             require(lines[3] == "[gpu-draws] world n=0 0.00 | big n=2 1.50 | other n=1 5.00", "got: " + lines[3]);
             require(lines[4] == "[gpu-draws] #0 H 5.00 ms key=0x003 tex=256x256 v=3000 scissor=100%", "got: " + lines[4]);
             require(lines[5] == "[gpu-draws] #1 S 1.00 ms key=0x021 tex=64x64 v=6 scissor=100%", "got: " + lines[5]);
         }},
        {"blended draws that write depth are told from those that do not", [] {
             // Mac, 2026-10-14: most of the game's draws blend and write depth (key 0xf3f).
             std::vector<vcsnx::DrawSample> draws(2);
             draws[0] = {'S', 6u, 0xf3fu, 64u, 64u, 1000u};
             draws[1] = {'S', 6u, 0xf21u, 64u, 64u, 1000u};
             const auto lines = vcsnx::gpu_draw_report(draws, {0u, 2'000'000u, 3'000'000u}, 1.0, 0u);
             require(lines.size() == 4u && lines[1] == "[gpu-draws] opaque n=0 0.00 | blend+write n=1 2.00 | blend n=1 1.00 "
                                                       "| depth-only n=0 0.00 | other n=0 0.00",
                     "got: " + (lines.size() > 1u ? lines[1] : std::string()));
         }},
        {"world strips, big polygons and the pixels each draw wrote", [] {
             // Session K (2026-10-14): ~25 draws of 3-8 vertices took ~30 ms of a 50 ms scene. World strips go through
             // the packed 0x0115 path; a draw's pixels come from an occlusion query.
             std::vector<vcsnx::DrawSample> draws(3);
             draws[0] = {'H', 40u, 0xf3fu, 128u, 128u, 1260u, true, true, 1200u};       // a world strip
             draws[1] = {'H', 4u, 0xf3fu, 256u, 256u, 1260u, false, true, 921600u};    // a full-screen quad
             draws[2] = {'H', 300u, 0xf3fu, 64u, 64u, 1260u, false, false, 0u};        // a model, no query result
             const std::vector<std::uint64_t> ticks{0u, 100'000u, 2'100'000u, 2'400'000u};
             const auto lines = vcsnx::gpu_draw_report(draws, ticks, 1.0, 3u);
             require(lines.size() == 7u, "four summaries and three draws");
             require(lines[3] == "[gpu-draws] world n=1 0.10 | big n=1 2.00 | other n=1 0.30", "got: " + lines[3]);
             require(lines[4] == "[gpu-draws] #1 H 2.00 ms key=0xf3f tex=256x256 v=4 scissor=126% px=921600 alpha",
                     "got: " + lines[4]);
             require(lines[6] == "[gpu-draws] #0 H 0.10 ms key=0xf3f tex=128x128 v=40 scissor=126% px=1200 world alpha",
                     "got: " + lines[6]);
         }},
        {"a frame whose stamps do not match its draws reports nothing", [] {
             std::vector<vcsnx::DrawSample> draws(2);
             require(vcsnx::gpu_draw_report(draws, {0u, 1u}, 1.0, 5u).empty(), "one stamp short");
         }},
    });
}
