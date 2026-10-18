#pragma once
// Where the GPU's frame time goes (VCSNX_PRESENT_PHASES=1, ge_gpu_backend_vulkan.cpp), averaged over 10 s like the
// present phases: each pass of the frame from timestamps written between them, the frame's texture uploads that
// run just before it, the GPU's time between two frames, and how late the GPU starts after the submit and how late
// its fence is seen done. Switch session G (2026-10-14): with the render thread, frames came back ~45 ms after their
// submit while their timestamps said ~15 ms of work.

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace vcsnx {

// The Switch GPU's timestamp counter ticks 384 times per 625 ns, while NVK reports a 1 ns timestampPeriod: in run D1
// (2026-10-14) the GPU's start time fell 3.86 s behind the CPU's clock every 10 s (1 - 384/625).
[[nodiscard]] constexpr double gpu_timestamp_period_ns(float reported, bool horizon) noexcept {
    return horizon ? static_cast<double>(reported) * 625.0 / 384.0 : static_cast<double>(reported);
}

// The backend's timestamp queries. Begin and End bracket the frame's command buffer; one is written after each pass
// (the cloud passes, the scene, bloom, antialiasing, color grading; the readback copy ends at End); the uploads'
// command buffer, submitted just before the frame, carries its own two.
enum GpuStamp : std::uint32_t {
    kStampBegin = 0u,
    kStampEnd = 1u,
    kStampClouds = 2u,
    kStampScene = 3u,
    kStampBloom = 4u,
    kStampAntialias = 5u,
    kStampGrading = 6u,
    // The post passes in detail (GpuPostPhases): each pass's start, after its layout transitions, and its end. A pass
    // that is off writes its stamps anyway, back to back.
    kStampGlowStart = 7u,
    kStampGlowEnd = 8u,
    kStampAddStart = 9u,      // the glow's add ends at kStampBloom
    kStampEdgeStart = 10u,
    kStampEdgeEnd = 11u,
    kStampWeightsStart = 12u,
    kStampWeightsEnd = 13u,
    kStampBlendStart = 14u,   // the blend ends at kStampAntialias
    kStampGradeStart = 15u,   // grading ends at kStampGrading
    kStampUploadBegin = 16u,
    kStampUploadEnd = 17u,
    kGpuStampCount = 18u,
};

struct GpuFrameTimes {
    std::array<std::uint64_t, kGpuStampCount> ticks{};
    bool upload{};          // its texture uploads were submitted just before it, with their stamps
    long long submit_ns{};  // CPU steady clock once vkQueueSubmit returned
    long long seen_ns{};    // when a wait for its fence returned; 0 when the fence was already signaled
};

class GpuPhases {
public:
    explicit GpuPhases(double period_ns) noexcept : period_ns_(period_ns) {}
    void add(const GpuFrameTimes &frame) noexcept;
    // The first call starts the window; once 10 s have passed and frames came in, returns
    // "[gpu-phases] frames=N clouds=.. scene=.. bloom=.. aa=.. grade=.. copy=.. total=.. uploads=N upload=..
    // gap=.. busy=P% start_lag=.. end_lag=.. waited=N" (ms, per frame; upload per frame that had uploads; gap from the
    // previous frame's end to this one's start on the GPU's clock; busy is the share of the GPU's time in frames;
    // start_lag and end_lag are above the window's quickest start after a submit and quickest sighting of an end)
    // and restarts.
    [[nodiscard]] std::optional<std::string> take_report_if_due(long long now_ms);

private:
    [[nodiscard]] double ns(std::uint64_t ticks) const noexcept { return static_cast<double>(ticks) * period_ns_; }

    double period_ns_;
    std::array<double, 6> pass_ns_{};
    double total_ns_{}, upload_ns_{}, gap_ns_{};
    long long frames_{}, uploads_{}, gaps_{}, waited_{};
    double start_sum_{}, start_min_{}, end_sum_{}, end_min_{};
    std::uint64_t previous_end_{};
    bool have_previous_{};
    long long window_start_ms_{-1};
};

// The post passes one by one (2026-10-17, part 4 of the native renderer): where bloom, SMAA and grading spend their
// time, and how much goes to the layout transitions and barriers between the passes rather than to the passes.
class GpuPostPhases {
public:
    explicit GpuPostPhases(double period_ns) noexcept : period_ns_(period_ns) {}
    void add(const GpuFrameTimes &frame) noexcept;
    // Like GpuPhases: "[gpu-post] frames=N glow=.. add=.. edge=.. weights=.. blend=.. grade=.. barriers=.." (ms per
    // frame) once 10 s have passed and frames came in.
    [[nodiscard]] std::optional<std::string> take_report_if_due(long long now_ms);

private:
    double period_ns_;
    std::array<double, 7> ns_{};  // the six passes, then the barriers
    long long frames_{};
    long long window_start_ms_{-1};
};

} // namespace vcsnx
