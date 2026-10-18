#pragma once
// Presenting through Vulkan on the Switch (spec 2026-10-15): the GPU's frames go straight to the screen instead of a
// copy to the CPU and SDL's OpenGL pass (~4 ms of GPU per heavy frame, sessions H-K).
#include <cstring>

namespace vcsnx {

// VCSNX_NATIVE_PRESENT: anything but "0" keeps it on.
[[nodiscard]] inline bool native_present_wanted(const char *setting) noexcept {
    return setting == nullptr || std::strcmp(setting, "0") != 0;
}

// Whether this vblank's screen is the GPU's frame: the backend owns the window and a frame is new or still held
// (platform/switch/gpu_frame_hold.hpp). Otherwise the guest's own frame (videos, screens drawn in RAM) is shown.
[[nodiscard]] constexpr bool gpu_frame_shown(bool owns_window, bool gpu_frame_ready, bool holding) noexcept {
    return owns_window && (gpu_frame_ready || holding);
}

// Whether the window has to go back to SDL: Vulkan presented on it and no longer owns it (a swapchain that could not be
// rebuilt). The screen would otherwise stay frozen while the game runs (final review, 2026-10-15).
[[nodiscard]] constexpr bool give_window_back(bool native, bool owns_window) noexcept { return native && !owns_window; }

} // namespace vcsnx
