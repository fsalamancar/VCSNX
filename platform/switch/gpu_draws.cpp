#include "gpu_draws.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <numeric>
#include <string>
#include <utility>

namespace vcsnx {
namespace {

struct Group {
    long long count{};
    double ms{};
    void add(double draw_ms) {
        ++count;
        ms += draw_ms;
    }
};

std::string groups_line(const char *head, const char *const *names, const Group *groups, std::size_t n) {
    std::string line = "[gpu-draws] ";
    line += head;
    for (std::size_t i = 0; i < n; ++i) {
        char item[64];
        std::snprintf(item, sizeof(item), "%s%s n=%lld %.2f", i == 0 ? "" : " | ", names[i], groups[i].count,
                      groups[i].ms);
        line += item;
    }
    return line;
}

} // namespace

std::vector<std::string> gpu_draw_report(const std::vector<DrawSample> &draws, const std::vector<std::uint64_t> &ticks,
                                         double period_ns, std::size_t top) {
    if (draws.empty() || ticks.size() != draws.size() + 1u) return {};
    std::vector<double> ms(draws.size());
    for (std::size_t i = 0; i < draws.size(); ++i)
        ms[i] = ticks[i + 1] >= ticks[i] ? static_cast<double>(ticks[i + 1] - ticks[i]) * period_ns / 1'000'000.0 : 0.0;

    std::array<Group, 4> kinds{};       // S H K C
    std::array<Group, 5> blending{};    // opaque, blend+write, blend, depth-only, other
    std::array<Group, 6> textures{};    // none, <=64, <=128, <=256, <=512, >512
    std::array<Group, 3> origins{};     // world strips, big polygons (<= 8 vertices), other
    for (std::size_t i = 0; i < draws.size(); ++i) {
        const DrawSample &d = draws[i];
        const std::size_t kind = d.kind == 'H' ? 1u : d.kind == 'K' ? 2u : d.kind == 'C' ? 3u : 0u;
        kinds[kind].add(ms[i]);
        const bool depth_test = (d.pipeline_key & 1u) != 0u;
        const bool depth_write = (d.pipeline_key & 2u) != 0u;
        const bool blend = ((d.pipeline_key >> 5u) & 7u) != 0u;
        blending[blend ? (depth_write ? 1u : 2u) : depth_write ? 0u : depth_test ? 3u : 4u].add(ms[i]);
        const std::uint32_t side = std::max(d.texture_width, d.texture_height);
        textures[side == 0u ? 0u : side <= 64u ? 1u : side <= 128u ? 2u : side <= 256u ? 3u : side <= 512u ? 4u : 5u]
            .add(ms[i]);
        origins[d.world ? 0u : d.vertices <= 8u ? 1u : 2u].add(ms[i]);
    }

    std::vector<std::string> lines;
    char head[96];
    std::snprintf(head, sizeof(head), "draws=%zu total=%.2f ms; ", draws.size(),
                  std::accumulate(ms.begin(), ms.end(), 0.0));
    static const char *const kKinds[] = {"S", "H", "K", "C"};
    static const char *const kBlending[] = {"opaque", "blend+write", "blend", "depth-only", "other"};
    static const char *const kTextures[] = {"none", "<=64", "<=128", "<=256", "<=512", ">512"};
    lines.push_back(groups_line(head, kKinds, kinds.data(), kinds.size()));
    lines.push_back(groups_line("", kBlending, blending.data(), blending.size()));
    lines.push_back(groups_line("texture ", kTextures, textures.data(), textures.size()));
    static const char *const kOrigins[] = {"world", "big", "other"};
    lines.push_back(groups_line("", kOrigins, origins.data(), origins.size()));

    std::vector<std::size_t> order(draws.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return ms[a] > ms[b]; });
    for (std::size_t r = 0; r < std::min(top, order.size()); ++r) {
        const std::size_t i = order[r];
        const DrawSample &d = draws[i];
        char line[160];
        std::snprintf(line, sizeof(line), "[gpu-draws] #%zu %c %.2f ms key=0x%03x tex=%ux%u v=%u scissor=%u%%", i, d.kind,
                      ms[i], d.pipeline_key, d.texture_width, d.texture_height, d.vertices, d.scissor_permille / 10u);
        std::string text = line;
        if (d.samples != 0u) text += " px=" + std::to_string(d.samples);
        if (d.world) text += " world";
        if (d.alpha_test) text += " alpha";
        lines.push_back(std::move(text));
    }
    return lines;
}

} // namespace vcsnx
