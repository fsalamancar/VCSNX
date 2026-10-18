#include "gpu_phases.hpp"

#include <algorithm>
#include <cstdio>

namespace vcsnx {

void GpuPhases::add(const GpuFrameTimes &frame) noexcept {
    const auto &t = frame.ticks;
    const std::array<GpuStamp, 7> order{kStampBegin, kStampClouds, kStampScene, kStampBloom,
                                        kStampAntialias, kStampGrading, kStampEnd};
    for (std::size_t i = 0; i + 1 < order.size(); ++i) pass_ns_[i] += ns(t[order[i + 1]] - t[order[i]]);
    total_ns_ += ns(t[kStampEnd] - t[kStampBegin]);
    if (frame.upload) {
        upload_ns_ += ns(t[kStampUploadEnd] - t[kStampUploadBegin]);
        ++uploads_;
    }
    if (have_previous_ && t[kStampBegin] >= previous_end_) {
        gap_ns_ += ns(t[kStampBegin] - previous_end_);
        ++gaps_;
    }
    previous_end_ = t[kStampEnd];
    have_previous_ = true;
    // The GPU's clock has its own origin: only differences from the window's quickest frame mean anything.
    const double start = ns(t[kStampBegin]) - static_cast<double>(frame.submit_ns);
    start_min_ = frames_ == 0 ? start : std::min(start_min_, start);
    start_sum_ += start;
    if (frame.seen_ns != 0) {
        const double end = static_cast<double>(frame.seen_ns) - ns(t[kStampEnd]);
        end_min_ = waited_ == 0 ? end : std::min(end_min_, end);
        end_sum_ += end;
        ++waited_;
    }
    ++frames_;
}

std::optional<std::string> GpuPhases::take_report_if_due(long long now_ms) {
    if (window_start_ms_ < 0) {
        window_start_ms_ = now_ms;
        return std::nullopt;
    }
    if (now_ms - window_start_ms_ < 10'000 || frames_ == 0) return std::nullopt;
    const double n = static_cast<double>(frames_);
    const auto ms = [](double ns) { return ns / 1'000'000.0; };
    const double busy_ns = total_ns_ + gap_ns_;
    const long long busy = busy_ns > 0.0 ? static_cast<long long>(total_ns_ * 100.0 / busy_ns) : 100;
    const double start_lag = start_sum_ / n - start_min_;
    const double end_lag = waited_ > 0 ? end_sum_ / static_cast<double>(waited_) - end_min_ : 0.0;
    char line[400];
    std::snprintf(line, sizeof(line),
                  "[gpu-phases] frames=%lld clouds=%.2f scene=%.2f bloom=%.2f aa=%.2f grade=%.2f copy=%.2f total=%.2f "
                  "uploads=%lld upload=%.2f gap=%.2f busy=%lld%% start_lag=%.2f end_lag=%.2f waited=%lld",
                  frames_, ms(pass_ns_[0]) / n, ms(pass_ns_[1]) / n, ms(pass_ns_[2]) / n, ms(pass_ns_[3]) / n,
                  ms(pass_ns_[4]) / n, ms(pass_ns_[5]) / n, ms(total_ns_) / n, uploads_,
                  uploads_ > 0 ? ms(upload_ns_) / static_cast<double>(uploads_) : 0.0,
                  gaps_ > 0 ? ms(gap_ns_) / static_cast<double>(gaps_) : 0.0, busy, ms(start_lag), ms(end_lag),
                  waited_);
    pass_ns_ = {};
    total_ns_ = upload_ns_ = gap_ns_ = 0.0;
    frames_ = uploads_ = gaps_ = waited_ = 0;
    start_sum_ = start_min_ = end_sum_ = end_min_ = 0.0;
    window_start_ms_ = now_ms;
    return std::string(line);
}

void GpuPostPhases::add(const GpuFrameTimes &frame) noexcept {
    const auto &t = frame.ticks;
    const auto span = [&](GpuStamp from, GpuStamp to) {
        return t[to] >= t[from] ? static_cast<double>(t[to] - t[from]) * period_ns_ : 0.0;
    };
    ns_[0] += span(kStampGlowStart, kStampGlowEnd);
    ns_[1] += span(kStampAddStart, kStampBloom);
    ns_[2] += span(kStampEdgeStart, kStampEdgeEnd);
    ns_[3] += span(kStampWeightsStart, kStampWeightsEnd);
    ns_[4] += span(kStampBlendStart, kStampAntialias);
    ns_[5] += span(kStampGradeStart, kStampGrading);
    ns_[6] += span(kStampScene, kStampGlowStart) + span(kStampGlowEnd, kStampAddStart) +
              span(kStampBloom, kStampEdgeStart) + span(kStampEdgeEnd, kStampWeightsStart) +
              span(kStampWeightsEnd, kStampBlendStart) + span(kStampAntialias, kStampGradeStart);
    ++frames_;
}

std::optional<std::string> GpuPostPhases::take_report_if_due(long long now_ms) {
    if (window_start_ms_ < 0) {
        window_start_ms_ = now_ms;
        return std::nullopt;
    }
    if (now_ms - window_start_ms_ < 10'000 || frames_ == 0) return std::nullopt;
    const double per_frame = 1'000'000.0 * static_cast<double>(frames_);
    char line[200];
    std::snprintf(line, sizeof(line),
                  "[gpu-post] frames=%lld glow=%.2f add=%.2f edge=%.2f weights=%.2f blend=%.2f grade=%.2f "
                  "barriers=%.2f",
                  frames_, ns_[0] / per_frame, ns_[1] / per_frame, ns_[2] / per_frame, ns_[3] / per_frame,
                  ns_[4] / per_frame, ns_[5] / per_frame, ns_[6] / per_frame);
    ns_ = {};
    frames_ = 0;
    window_start_ms_ = now_ms;
    return std::string(line);
}

} // namespace vcsnx
