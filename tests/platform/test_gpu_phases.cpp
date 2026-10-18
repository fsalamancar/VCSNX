// Where the GPU's frame time goes (platform/switch/gpu_phases.hpp): its timestamps in real time on the Switch, each
// pass of the frame, the time between frames, and how late the GPU starts after the submit and is seen done.
#include "gpu_phases.hpp"
#include "test_support.hpp"

#include <string>

namespace {

// Ticks of 2 ns each: a frame whose passes end at the given milliseconds, from `begin_ms` to `end_ms`.
vcsnx::GpuFrameTimes frame_at(double begin_ms, long long submit_ns, long long seen_ns) {
    const auto ticks = [](double ms) { return static_cast<std::uint64_t>(ms * 1'000'000.0 / 2.0); };
    vcsnx::GpuFrameTimes frame;
    frame.ticks[vcsnx::kStampBegin] = ticks(begin_ms);
    frame.ticks[vcsnx::kStampClouds] = ticks(begin_ms + 1.0);
    frame.ticks[vcsnx::kStampScene] = ticks(begin_ms + 6.0);
    frame.ticks[vcsnx::kStampBloom] = ticks(begin_ms + 7.0);
    frame.ticks[vcsnx::kStampAntialias] = ticks(begin_ms + 8.0);
    frame.ticks[vcsnx::kStampGrading] = ticks(begin_ms + 8.5);
    frame.ticks[vcsnx::kStampEnd] = ticks(begin_ms + 9.0);
    frame.submit_ns = submit_ns;
    frame.seen_ns = seen_ns;
    return frame;
}

} // namespace

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the Switch GPU's timestamps tick 384 times per 625 ns", [] {
             // Switch D1 (2026-10-14): the GPU's start time, taken in ns from NVK's timestampPeriod (1 ns), fell
             // 3.86 s behind the CPU's clock every 10 s: 1 - 384/625. Its 14.7 ms frames were 23.9 ms.
             require(vcsnx::gpu_timestamp_period_ns(1.0f, true) == 625.0 / 384.0, "Switch");
             require(vcsnx::gpu_timestamp_period_ns(1.0f, false) == 1.0, "elsewhere as reported");
         }},
        {"each pass, the time between frames and how late the GPU starts and is seen done", [] {
             vcsnx::GpuPhases phases(2.0);
             require(!phases.take_report_if_due(0).has_value(), "starts the window");
             // Submitted at 0, starts at 2 ms on the GPU's clock, ends at 11; a wait for its fence returned at 20.
             phases.add(frame_at(2.0, 0, 20'000'000));
             // Submitted at 16 ms, its uploads run 19-21, it starts at 22: 4 ms later after its submit than the
             // first. Already done when the CPU looked, so it tells nothing about the end.
             vcsnx::GpuFrameTimes second = frame_at(22.0, 16'000'000, 0);
             second.upload = true;
             second.ticks[vcsnx::kStampUploadBegin] = 9'500'000;
             second.ticks[vcsnx::kStampUploadEnd] = 10'500'000;
             phases.add(second);
             require(!phases.take_report_if_due(9'999).has_value(), "not yet");
             const auto line = phases.take_report_if_due(10'000);
             require(line.has_value(), "due at 10 s");
             require(*line == "[gpu-phases] frames=2 clouds=1.00 scene=5.00 bloom=1.00 aa=1.00 grade=0.50 copy=0.50 "
                              "total=9.00 uploads=1 upload=2.00 gap=11.00 busy=62% start_lag=2.00 end_lag=0.00 "
                              "waited=1",
                     "got: " + line.value_or(""));
         }},
        {"the gap is measured from the previous window's last frame too", [] {
             vcsnx::GpuPhases phases(2.0);
             (void)phases.take_report_if_due(0);
             phases.add(frame_at(2.0, 0, 0));
             (void)phases.take_report_if_due(10'000);
             phases.add(frame_at(15.0, 13'000'000, 0));
             const auto line = phases.take_report_if_due(20'000);
             require(line.has_value() && line->find(" gap=4.00 ") != std::string::npos, "got: " + line.value_or(""));
         }},
        {"each post pass and the barriers between them", [] {
             // Ticks of 1 ns: the scene ends at 10 ms; glow 11-13, add 13.5-15, edge 16-17, weights 17.5-19.5,
             // blend 20-21, grade 21.5-23. Barriers: 1 + 0.5 + 1 + 0.5 + 0.5 + 0.5 = 4 ms.
             const auto at = [](double ms) { return static_cast<std::uint64_t>(ms * 1'000'000.0); };
             vcsnx::GpuFrameTimes frame;
             frame.ticks[vcsnx::kStampScene] = at(10.0);
             frame.ticks[vcsnx::kStampGlowStart] = at(11.0);
             frame.ticks[vcsnx::kStampGlowEnd] = at(13.0);
             frame.ticks[vcsnx::kStampAddStart] = at(13.5);
             frame.ticks[vcsnx::kStampBloom] = at(15.0);
             frame.ticks[vcsnx::kStampEdgeStart] = at(16.0);
             frame.ticks[vcsnx::kStampEdgeEnd] = at(17.0);
             frame.ticks[vcsnx::kStampWeightsStart] = at(17.5);
             frame.ticks[vcsnx::kStampWeightsEnd] = at(19.5);
             frame.ticks[vcsnx::kStampBlendStart] = at(20.0);
             frame.ticks[vcsnx::kStampAntialias] = at(21.0);
             frame.ticks[vcsnx::kStampGradeStart] = at(21.5);
             frame.ticks[vcsnx::kStampGrading] = at(23.0);
             vcsnx::GpuPostPhases post(1.0);
             require(!post.take_report_if_due(0).has_value(), "starts the window");
             post.add(frame);
             post.add(frame);
             const auto line = post.take_report_if_due(10'000);
             require(line.has_value() && *line == "[gpu-post] frames=2 glow=2.00 add=1.50 edge=1.00 weights=2.00 "
                                                  "blend=1.00 grade=1.50 barriers=4.00",
                     "got: " + line.value_or(""));
             require(!post.take_report_if_due(20'000).has_value(), "a window without frames reports nothing");
         }},
        {"a window without frames reports nothing", [] {
             vcsnx::GpuPhases phases(1.0);
             (void)phases.take_report_if_due(0);
             require(!phases.take_report_if_due(10'000).has_value(), "no frames");
         }},
    });
}
