#include "gpu_frame_hold.hpp"
#include "test_support.hpp"

#include <cstdint>
#include <vector>

namespace {
// Runs `vblanks` vblanks with the same inputs; returns the final holding state.
bool run_vblanks(bool &holding, std::uint64_t &idle, int vblanks, bool ready, bool in_flight,
                 bool guest_changed = true) {
    for (int i = 0; i < vblanks; ++i) vcsnx::step_gpu_frame_hold(holding, idle, ready, in_flight, guest_changed);
    return holding;
}

// A 480x272 RGB565 guest framebuffer with a 512-pixel stride, filled with one value.
std::vector<std::uint8_t> frame565(std::uint8_t value) {
    return std::vector<std::uint8_t>(512u * 272u * 2u, value);
}

std::uint64_t signature565(const std::vector<std::uint8_t> &frame) {
    return vcsnx::guest_frame_signature(frame, 480u, 272u, 512u, 2u);
}
} // namespace

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"a new GPU frame starts the hold", [] {
             bool holding = false;
             std::uint64_t idle = 7u;
             vcsnx::step_gpu_frame_hold(holding, idle, true, false, true);
             require(holding && idle == 0u, "holding with a fresh idle count");
         }},
        {"an idle GE releases the hold after 4 vblanks when the guest frame changed, as upstream does", [] {
             bool holding = false;
             std::uint64_t idle = 0u;
             vcsnx::step_gpu_frame_hold(holding, idle, true, false, false);
             require(run_vblanks(holding, idle, 4, false, false), "4 idle vblanks still hold");
             require(!run_vblanks(holding, idle, 1, false, false), "the 5th idle vblank hands back to software");
         }},
        {"an unchanged guest frame keeps the hold however long the GE is idle", [] {
             // Entering and leaving the pause menu, VCS spends 6-7 vblanks only clearing on the GPU; the guest
             // framebuffer in RAM is never drawn on this path, so showing it flashed black (2026-10-18).
             bool holding = false;
             std::uint64_t idle = 0u;
             vcsnx::step_gpu_frame_hold(holding, idle, true, false, false);
             require(run_vblanks(holding, idle, 30, false, false, false), "30 idle vblanks still hold");
             require(idle == 0u, "nothing new in RAM is not idle");
             require(run_vblanks(holding, idle, 4, false, false, true), "a video frame: the usual 4 vblanks");
             require(!run_vblanks(holding, idle, 1, false, false, true), "then the RAM frame is shown");
         }},
        {"lists in flight keep the hold however long the GE takes", [] {
             // A Switch frame takes 43-134 ms on the GE worker: 3-8 vblanks with nothing new.
             bool holding = false;
             std::uint64_t idle = 0u;
             vcsnx::step_gpu_frame_hold(holding, idle, true, false, true);
             require(run_vblanks(holding, idle, 10, false, true), "busy GE holds for 10 vblanks");
             require(idle == 0u, "busy vblanks are not idle");
             require(run_vblanks(holding, idle, 4, false, false), "then the usual 4 idle vblanks");
             require(!run_vblanks(holding, idle, 1, false, false), "and release on the 5th");
         }},
        {"only a new GPU frame is published to the window", [] {
             // The window keeps showing a held frame; publishing it again every vblank cost a
             // 921,600-pixel swizzle on the guest thread and a 3.6 MB upload (Plan 2 review).
             require(vcsnx::gpu_frame_needs_publish(true), "new frame");
             require(!vcsnx::gpu_frame_needs_publish(false), "held frame");
         }},
        {"nothing to hold before the first GPU frame", [] {
             bool holding = false;
             std::uint64_t idle = 0u;
             require(!run_vblanks(holding, idle, 3, false, true), "software keeps the window");
         }},
        {"the guest frame signature sees a change in the picture", [] {
             std::vector<std::uint8_t> frame = frame565(0x10u);
             const std::uint64_t before = signature565(frame);
             require(signature565(frame) == before, "same bytes, same signature");
             const std::size_t row200 = 200u * 512u * 2u;
             for (std::size_t x = 0u; x < 480u * 2u; ++x) frame[row200 + x] = 0x77u;  // one line across the picture
             require(signature565(frame) != before, "a changed line changes the signature");
         }},
        {"the guest frame signature ignores the reflection map at the start of the buffer", [] {
             // VCS rebuilds a 64x64 RGB565 car reflection map (8 KB) at the start of the back buffer every frame.
             std::vector<std::uint8_t> frame = frame565(0x10u);
             const std::uint64_t before = signature565(frame);
             for (std::size_t i = 0u; i < 64u * 64u * 2u; ++i) frame[i] = static_cast<std::uint8_t>(i);
             require(signature565(frame) == before, "the first 8 KB do not count");
         }},
        {"the guest frame signature of a short buffer is zero", [] {
             const std::vector<std::uint8_t> small(100u, 1u);
             require(vcsnx::guest_frame_signature(small, 480u, 272u, 512u, 2u) == 0u, "too small to read");
         }},
        {"the watch compares each display buffer with what it held at the last GPU frame", [] {
             vcsnx::GuestFrameWatch watch;
             require(watch.changed(0x04000000u, 5u), "an address never seen counts as changed");
             watch.note_gpu_frame(0x04000000u, 5u);
             watch.note_gpu_frame(0x04044000u, 9u);
             require(!watch.changed(0x04000000u, 5u), "same buffer, same bytes");
             require(!watch.changed(0x04044000u, 9u), "the other display buffer is tracked too");
             require(watch.changed(0x04000000u, 6u), "new bytes in a known buffer");
             watch.note_gpu_frame(0x04000000u, 6u);
             require(!watch.changed(0x04000000u, 6u), "updated at the next GPU frame");
         }},
    });
}
