#pragma once
#include <array>
#include <cstdint>
#include <span>

namespace vcsnx {

// One vblank of vcs_profile.cpp's hold on the last GPU frame. The Vulkan path never draws the
// guest framebuffer in RAM, so showing it instead of the last GPU frame flickers. Upstream lets go
// after 4 vblanks without a new GPU frame (menus, videos); with the GE on its own thread a Switch
// frame takes 3-8 vblanks, so vblanks with display lists in flight do not count as idle. Nor do
// vblanks whose guest framebuffer holds the same bytes as at the last GPU frame (guest_frame_changed
// false): there is nothing new in RAM to show, and VCS spends 6-7 such vblanks entering and leaving
// the pause menu, which flashed black (2026-10-18). A video writes its frames to RAM, so it still shows.
void step_gpu_frame_hold(bool &holding, std::uint64_t &idle_vblanks, bool gpu_frame_ready,
                         bool ge_lists_in_flight, bool guest_frame_changed) noexcept;

// Whether the vblank loop hands the GPU frame to the window. A held frame is already on screen
// (the window keeps its last picture), so only a new one is published.
[[nodiscard]] constexpr bool gpu_frame_needs_publish(bool gpu_frame_ready) noexcept { return gpu_frame_ready; }

// A cheap fingerprint of a guest framebuffer in RAM (`bytes` from its first pixel): every 8th pixel of
// every 8th line, leaving out the first 8 KB, where VCS rebuilds its 64x64 RGB565 car reflection map
// every frame. 0 when the buffer is too short for the picture described.
[[nodiscard]] std::uint64_t guest_frame_signature(std::span<const std::uint8_t> bytes, std::uint32_t width,
                                                  std::uint32_t height, std::uint32_t stride,
                                                  std::uint32_t bytes_per_pixel) noexcept;

// The guest framebuffers' signatures as they were at the last GPU frame shown with each of them on
// display (VCS flips between two), to tell whether anything wrote to the one displayed since.
class GuestFrameWatch {
public:
    void note_gpu_frame(std::uint32_t address, std::uint64_t signature) noexcept;
    // An address not seen with a GPU frame counts as changed (a video's own buffer).
    [[nodiscard]] bool changed(std::uint32_t address, std::uint64_t signature) const noexcept;

private:
    struct Entry {
        std::uint32_t address{};
        std::uint64_t signature{};
        bool used{};
    };
    std::array<Entry, 4> entries_{};
    std::uint32_t next_{};
};

} // namespace vcsnx
