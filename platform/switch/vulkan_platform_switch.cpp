// The Switch's surface for the Vulkan backend (spec 2026-10-15 §2.1): VK_NN_vi_surface on the window SDL let go of
// (nwindowGetDefault()). Probe C (tools/vkpresent, 2026-10-15): 1280x720, 3 images, FIFO at 60 frames/s.
#define VK_USE_PLATFORM_VI_NN
#include "vulkan_platform.hpp"

#include "native_present.hpp"

#include <vulkan/vulkan_vi.h>

#include <cstdlib>

namespace vcs::vkplat {

const char *platform_name() noexcept { return "switch"; }

std::vector<const char *> surface_instance_extensions() {
    return {VK_KHR_SURFACE_EXTENSION_NAME, VK_NN_VI_SURFACE_EXTENSION_NAME};
}

VkResult create_surface(VkInstance instance, void *native_window, VkSurfaceKHR &surface) {
    const auto create =
        reinterpret_cast<PFN_vkCreateViSurfaceNN>(vkGetInstanceProcAddr(instance, "vkCreateViSurfaceNN"));
    if (create == nullptr) return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkViSurfaceCreateInfoNN info{VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN};
    info.window = native_window;
    return create(instance, &info, nullptr, &surface);
}

bool swapchain_default_enabled() noexcept { return vcsnx::native_present_wanted(std::getenv("VCSNX_NATIVE_PRESENT")); }

// The window stays 1280x720; docked, the console scales it, as it does SDL's.
bool surface_extent_can_change() noexcept { return false; }

} // namespace vcs::vkplat
