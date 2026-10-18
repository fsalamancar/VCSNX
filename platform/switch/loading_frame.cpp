#include "loading_frame.hpp"

#include <algorithm>

namespace vcsnx {

LoadingBar loading_bar(int box_w, int box_h, float fraction, long long now_ms) noexcept {
    LoadingBar bar;
    bar.x = box_w * 51 / 1000;
    bar.w = box_w * 238 / 1000;
    bar.y = box_h * 882 / 1000;
    bar.h = std::max(6, box_h * 44 / 1000);
    bar.fill_x = bar.x;
    if (fraction >= 0.0f) {
        bar.fill_w = static_cast<int>(static_cast<float>(bar.w) * std::min(fraction, 1.0f));
    } else {
        constexpr long long kSweepMs = 1600;
        const float phase = static_cast<float>(now_ms % (2 * kSweepMs)) / static_cast<float>(kSweepMs);
        const float at = phase <= 1.0f ? phase : 2.0f - phase;
        bar.fill_w = bar.w / 4;
        bar.fill_x = bar.x + static_cast<int>(at * static_cast<float>(bar.w - bar.fill_w));
    }
    return bar;
}

namespace {

// The bar over `rgba` (width x height): the track at alpha 235 over `under` (the picture without the bar) and the fill.
void draw_bar(std::vector<std::uint8_t> &rgba, const std::vector<std::uint8_t> &under, std::uint32_t width,
              std::uint32_t height, const LoadingBar &bar) {
    const int y0 = std::max(0, bar.y);
    const int y1 = std::min(static_cast<int>(height), bar.y + bar.h);
    for (int y = y0; y < y1; ++y) {
        for (int x = std::max(0, bar.x); x < std::min(static_cast<int>(width), bar.x + bar.w); ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 3; ++c) rgba[i + c] = static_cast<std::uint8_t>((under[i + c] * 20 + 255 * 235) / 255);
            rgba[i + 3] = 255u;
        }
        for (int x = std::max(0, bar.fill_x); x < std::min(static_cast<int>(width), bar.fill_x + bar.fill_w); ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 4u;
            rgba[i + 0] = 255u;
            rgba[i + 1] = 130u;
            rgba[i + 2] = 230u;
            rgba[i + 3] = 255u;
        }
    }
}

bool usable(const HdImage *art) {
    return art != nullptr && art->width > 0u && art->height > 0u &&
           art->rgba.size() >= static_cast<std::size_t>(art->width) * art->height * 4u;
}

// The artwork (nearest pixel) at the largest size of its own shape within max_w x max_h, or as is when it fits; without
// one, 480 x 272 black.
void make_base(const HdImage *art, std::uint32_t max_w, std::uint32_t max_h, std::vector<std::uint8_t> &base,
               std::uint32_t &width, std::uint32_t &height) {
    if (!usable(art)) {
        width = 480u;
        height = 272u;
        base.assign(static_cast<std::size_t>(width) * height * 4u, 0u);
        for (std::size_t i = 3; i < base.size(); i += 4) base[i] = 255u;
        return;
    }
    width = art->width;
    height = art->height;
    if (max_w != 0u && max_h != 0u && (width > max_w || height > max_h)) {
        const double scale = std::min(static_cast<double>(max_w) / width, static_cast<double>(max_h) / height);
        width = std::max(1u, static_cast<std::uint32_t>(width * scale + 0.5));
        height = std::max(1u, static_cast<std::uint32_t>(height * scale + 0.5));
    }
    if (width == art->width && height == art->height) {
        base.assign(art->rgba.begin(), art->rgba.begin() + static_cast<std::ptrdiff_t>(std::size_t{width} * height * 4u));
        return;
    }
    base.resize(static_cast<std::size_t>(width) * height * 4u);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t sy = static_cast<std::size_t>(y) * art->height / height;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t sx = static_cast<std::size_t>(x) * art->width / width;
            const std::size_t from = (sy * art->width + sx) * 4u;
            const std::size_t to = (static_cast<std::size_t>(y) * width + x) * 4u;
            for (int c = 0; c < 4; ++c) base[to + c] = art->rgba[from + c];
        }
    }
}

} // namespace

void compose_loading_frame(const HdImage *art, float fraction, long long now_ms, std::vector<std::uint8_t> &rgba,
                           std::uint32_t &width, std::uint32_t &height) {
    std::vector<std::uint8_t> base;
    make_base(art, 0u, 0u, base, width, height);
    rgba = base;
    draw_bar(rgba, base, width, height,
             loading_bar(static_cast<int>(width), static_cast<int>(height), fraction, now_ms));
}

const std::vector<std::uint8_t> &LoadingFrameCache::frame(const HdImage *art, std::uint64_t version, float fraction,
                                                          long long now_ms, std::uint32_t max_w, std::uint32_t max_h,
                                                          std::uint32_t &width, std::uint32_t &height) {
    const bool has_art = usable(art);
    if (!made_ || version != version_ || has_art != had_art_) {
        make_base(art, max_w, max_h, base_, width_, height_);
        frame_ = base_;
        version_ = version;
        had_art_ = has_art;
        made_ = true;
        ++compositions_;
    }
    // Only the bar's rows change: put the picture back there, then the bar.
    const LoadingBar bar = loading_bar(static_cast<int>(width_), static_cast<int>(height_), fraction, now_ms);
    const int y0 = std::max(0, bar.y);
    const int y1 = std::min(static_cast<int>(height_), bar.y + bar.h);
    if (y1 > y0) {
        const std::size_t from = static_cast<std::size_t>(y0) * width_ * 4u;
        const std::size_t to = static_cast<std::size_t>(y1) * width_ * 4u;
        std::copy(base_.begin() + static_cast<std::ptrdiff_t>(from), base_.begin() + static_cast<std::ptrdiff_t>(to),
                  frame_.begin() + static_cast<std::ptrdiff_t>(from));
    }
    draw_bar(frame_, base_, width_, height_, bar);
    width = width_;
    height = height_;
    return frame_;
}

} // namespace vcsnx
