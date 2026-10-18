// Presenting through Vulkan on the Switch (platform/switch/native_present.hpp): on unless VCSNX_NATIVE_PRESENT=0, and a
// vblank keeps the GPU's last frame on screen while the backend owns the window and a frame is new or held.
#include "native_present.hpp"
#include "test_support.hpp"

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"on unless the setting is 0", [] {
             require(vcsnx::native_present_wanted(nullptr), "unset");
             require(vcsnx::native_present_wanted(""), "empty");
             require(vcsnx::native_present_wanted("1"), "1");
             require(!vcsnx::native_present_wanted("0"), "0 turns it off");
         }},
        {"the GPU frame stays on screen while new or held and the backend owns the window", [] {
             require(vcsnx::gpu_frame_shown(true, true, false), "a new frame");
             require(vcsnx::gpu_frame_shown(true, false, true), "held: the vblank after it");
             // Review focus 3: after the hold the window shows the guest's frames (videos), not an old GPU one.
             require(!vcsnx::gpu_frame_shown(true, false, false), "nothing new and the hold is over: the video");
             require(!vcsnx::gpu_frame_shown(false, true, true), "SDL owns the window: the readback path decides");
         }},
        {"the window goes back to SDL when Vulkan loses it", [] {
             // Final review #2 (2026-10-15): a swapchain that could not be rebuilt left the screen frozen for good.
             require(vcsnx::give_window_back(true, false), "Vulkan presented and no longer owns it");
             require(!vcsnx::give_window_back(true, true), "still Vulkan's");
             require(!vcsnx::give_window_back(false, false), "SDL already has it");
         }},
    });
}
