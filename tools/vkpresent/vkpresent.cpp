// VCSNX present probe (2026-10-15): checks on this console that mesa-switch's NVK can present straight to the screen
// through VK_NN_vi_surface, after SDL (the game's window today, OpenGL through EGL) has had the same window and let it
// go, and that SDL can take it back afterwards. The game's frames could then skip the copy to the CPU and SDL's
// OpenGL pass (Switch session H: ~4 ms of GPU per frame). Shows red (SDL), then cycling colours (Vulkan), then green
// (SDL again), and writes sdmc:/switch/vcsnx/vkpresent.log.

#define VK_USE_PLATFORM_VI_NN
#include <switch.h>
#include <SDL.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_vi.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

std::FILE *g_log = nullptr;

void say(const char *format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (g_log != nullptr) {
        std::fprintf(g_log, "%s\n", line);
        std::fflush(g_log);
    }
}

bool check(VkResult result, const char *what) {
    if (result == VK_SUCCESS) return true;
    say("FAIL %s -> %d", what, static_cast<int>(result));
    return false;
}

double ms_since(std::uint64_t tick) { return static_cast<double>(armTicksToNs(armGetSystemTick() - tick)) / 1e6; }

// The game's window: SDL's Switch port, a renderer with vsync, `frames` frames of one colour, then everything released.
bool sdl_phase(const char *name, Uint8 r, Uint8 g, Uint8 b, int frames) {
    const std::uint64_t start = armGetSystemTick();
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        say("FAIL %s: SDL video init: %s", name, SDL_GetError());
        return false;
    }
    SDL_Window *window = SDL_CreateWindow("vkpresent", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
                                          SDL_WINDOW_RESIZABLE);
    SDL_Renderer *renderer =
        window != nullptr ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : nullptr;
    if (renderer == nullptr) {
        say("FAIL %s: SDL window/renderer: %s", name, SDL_GetError());
        if (window != nullptr) SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return false;
    }
    for (int i = 0; i < frames && appletMainLoop(); ++i) {
        SDL_SetRenderDrawColor(renderer, r, g, b, 255);
        SDL_RenderClear(renderer);
        SDL_RenderPresent(renderer);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    say("OK %s: %d SDL frames and release in %.1f ms", name, frames, ms_since(start));
    return true;
}

bool vulkan_phase(int frames) {
    std::uint32_t extension_count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, nullptr);
    std::vector<VkExtensionProperties> extensions(extension_count);
    vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, extensions.data());
    for (const VkExtensionProperties &e : extensions) say("instance extension: %s", e.extensionName);

    const char *instance_extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_NN_VI_SURFACE_EXTENSION_NAME};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "vcsnx-vkpresent";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance_info.pApplicationInfo = &app;
    instance_info.enabledExtensionCount = 2u;
    instance_info.ppEnabledExtensionNames = instance_extensions;
    VkInstance instance = VK_NULL_HANDLE;
    if (!check(vkCreateInstance(&instance_info, nullptr, &instance), "vkCreateInstance(surface extensions)")) return false;

    const auto create_vi_surface =
        reinterpret_cast<PFN_vkCreateViSurfaceNN>(vkGetInstanceProcAddr(instance, "vkCreateViSurfaceNN"));
    if (create_vi_surface == nullptr) {
        say("FAIL vkGetInstanceProcAddr(vkCreateViSurfaceNN) is null");
        return false;
    }
    NWindow *nwindow = nwindowGetDefault();
    u32 window_width = 0, window_height = 0;
    nwindowGetDimensions(nwindow, &window_width, &window_height);
    say("default NWindow %ux%u", window_width, window_height);
    VkViSurfaceCreateInfoNN surface_info{VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN};
    surface_info.window = nwindow;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!check(create_vi_surface(instance, &surface_info, nullptr, &surface), "vkCreateViSurfaceNN")) return false;

    std::uint32_t gpu_count = 1;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    vkEnumeratePhysicalDevices(instance, &gpu_count, &gpu);
    std::uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &family_count, families.data());
    std::uint32_t family = UINT32_MAX;
    for (std::uint32_t i = 0; i < family_count && family == UINT32_MAX; ++i) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &present);
        say("queue family %u: flags 0x%x present %u", i, families[i].queueFlags, present);
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u && present == VK_TRUE) family = i;
    }
    if (family == UINT32_MAX) {
        say("FAIL no graphics queue that can present to the surface");
        return false;
    }
    VkSurfaceCapabilitiesKHR caps{};
    if (!check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps), "surface capabilities")) return false;
    say("surface: images %u..%u extent %ux%u usage 0x%x", caps.minImageCount, caps.maxImageCount,
        caps.currentExtent.width, caps.currentExtent.height, caps.supportedUsageFlags);
    std::uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &format_count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &format_count, formats.data());
    for (const VkSurfaceFormatKHR &f : formats) say("surface format %d colorspace %d", f.format, f.colorSpace);
    std::uint32_t mode_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &mode_count, nullptr);
    std::vector<VkPresentModeKHR> modes(mode_count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &mode_count, modes.data());
    for (const VkPresentModeKHR m : modes) say("present mode %d", m);
    if (formats.empty()) {
        say("FAIL no surface formats");
        return false;
    }

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    const char *device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    device_info.enabledExtensionCount = 1u;
    device_info.ppEnabledExtensionNames = device_extensions;
    VkDevice device = VK_NULL_HANDLE;
    if (!check(vkCreateDevice(gpu, &device_info, nullptr, &device), "vkCreateDevice(swapchain)")) return false;
    VkQueue queue = VK_NULL_HANDLE;
    vkGetDeviceQueue(device, family, 0, &queue);

    VkSurfaceFormatKHR chosen = formats[0];
    for (const VkSurfaceFormatKHR &f : formats)
        if (f.format == VK_FORMAT_R8G8B8A8_UNORM || f.format == VK_FORMAT_B8G8R8A8_UNORM) chosen = f;
    const VkExtent2D extent = caps.currentExtent.width != 0xFFFFFFFFu ? caps.currentExtent
                                                                       : VkExtent2D{window_width, window_height};
    std::uint32_t image_count = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount != 0u) image_count = std::min(image_count, caps.maxImageCount);
    VkSwapchainCreateInfoKHR swapchain_info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    swapchain_info.surface = surface;
    swapchain_info.minImageCount = image_count;
    swapchain_info.imageFormat = chosen.format;
    swapchain_info.imageColorSpace = chosen.colorSpace;
    swapchain_info.imageExtent = extent;
    swapchain_info.imageArrayLayers = 1;
    swapchain_info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapchain_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swapchain_info.preTransform = caps.currentTransform;
    swapchain_info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    swapchain_info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    swapchain_info.clipped = VK_TRUE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    if (!check(vkCreateSwapchainKHR(device, &swapchain_info, nullptr, &swapchain), "vkCreateSwapchainKHR")) return false;
    std::uint32_t swap_count = 0;
    vkGetSwapchainImagesKHR(device, swapchain, &swap_count, nullptr);
    std::vector<VkImage> images(swap_count);
    vkGetSwapchainImagesKHR(device, swapchain, &swap_count, images.data());
    say("swapchain: %u images %ux%u format %d", swap_count, extent.width, extent.height, chosen.format);

    VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = family;
    VkCommandPool pool = VK_NULL_HANDLE;
    vkCreateCommandPool(device, &pool_info, nullptr, &pool);
    VkCommandBufferAllocateInfo command_alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    command_alloc.commandPool = pool;
    command_alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_alloc.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(device, &command_alloc, &commands);
    VkSemaphoreCreateInfo semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore acquired = VK_NULL_HANDLE, rendered = VK_NULL_HANDLE;
    vkCreateSemaphore(device, &semaphore_info, nullptr, &acquired);
    vkCreateSemaphore(device, &semaphore_info, nullptr, &rendered);
    VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence = VK_NULL_HANDLE;
    vkCreateFence(device, &fence_info, nullptr, &fence);

    double acquire_ms = 0.0, present_ms = 0.0, frame_ms = 0.0;
    int shown = 0;
    std::uint64_t window_start = armGetSystemTick();
    bool ok = true;
    for (int frame = 0; frame < frames && appletMainLoop(); ++frame) {
        const std::uint64_t frame_start = armGetSystemTick();
        std::uint32_t index = 0;
        const VkResult acquire = vkAcquireNextImageKHR(device, swapchain, 1'000'000'000ull, acquired, VK_NULL_HANDLE, &index);
        acquire_ms += ms_since(frame_start);
        if (acquire != VK_SUCCESS && acquire != VK_SUBOPTIMAL_KHR) {
            ok = check(acquire, "vkAcquireNextImageKHR");
            break;
        }
        vkResetCommandBuffer(commands, 0);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands, &begin);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageMemoryBarrier to_clear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        to_clear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_clear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        to_clear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_clear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_clear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_clear.image = images[index];
        to_clear.subresourceRange = range;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &to_clear);
        const float t = static_cast<float>(frame % 120) / 120.0f;
        const VkClearColorValue color{{t, 1.0f - t, 0.5f, 1.0f}};
        vkCmdClearColorImage(commands, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
        VkImageMemoryBarrier to_present = to_clear;
        to_present.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_present.dstAccessMask = 0;
        to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                             nullptr, 0, nullptr, 1, &to_present);
        vkEndCommandBuffer(commands);
        const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &acquired;
        submit.pWaitDstStageMask = &wait_stage;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &rendered;
        vkResetFences(device, 1, &fence);
        if (!check(vkQueueSubmit(queue, 1, &submit, fence), "vkQueueSubmit")) {
            ok = false;
            break;
        }
        const std::uint64_t present_start = armGetSystemTick();
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &rendered;
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain;
        present.pImageIndices = &index;
        const VkResult presented = vkQueuePresentKHR(queue, &present);
        present_ms += ms_since(present_start);
        if (presented != VK_SUCCESS && presented != VK_SUBOPTIMAL_KHR) {
            ok = check(presented, "vkQueuePresentKHR");
            break;
        }
        vkWaitForFences(device, 1, &fence, VK_TRUE, 1'000'000'000ull);
        frame_ms += ms_since(frame_start);
        ++shown;
        if (shown % 60 == 0) {
            say("frames %d: per frame acquire %.2f ms present %.2f ms total %.2f ms; %.1f frames/s", shown,
                acquire_ms / 60.0, present_ms / 60.0, frame_ms / 60.0, 60.0 * 1000.0 / ms_since(window_start));
            acquire_ms = present_ms = frame_ms = 0.0;
            window_start = armGetSystemTick();
        }
    }
    vkDeviceWaitIdle(device);
    vkDestroyFence(device, fence, nullptr);
    vkDestroySemaphore(device, rendered, nullptr);
    vkDestroySemaphore(device, acquired, nullptr);
    vkDestroyCommandPool(device, pool, nullptr);
    vkDestroySwapchainKHR(device, swapchain, nullptr);
    vkDestroyDevice(device, nullptr);
    vkDestroySurfaceKHR(instance, surface, nullptr);
    vkDestroyInstance(instance, nullptr);
    say("%s Vulkan: %d frames presented, everything released", ok ? "OK" : "FAIL", shown);
    return ok;
}

} // namespace

int main() {
    g_log = std::fopen("sdmc:/switch/vcsnx/vkpresent.log", "w");
    say("VCSNX present probe: SDL (red), then Vulkan straight to the screen (colours), then SDL again (green)");
    const bool first = sdl_phase("SDL before", 255, 0, 0, 60);
    const bool vulkan = first && vulkan_phase(300);
    const bool after = sdl_phase("SDL after", 0, 255, 0, 60);
    say("RESULT: %s (SDL before %s, Vulkan %s, SDL after %s)", first && vulkan && after ? "PASS" : "FAIL",
        first ? "ok" : "fail", vulkan ? "ok" : "fail", after ? "ok" : "fail");
    if (g_log != nullptr) std::fclose(g_log);
    SDL_Quit();
    return first && vulkan && after ? 0 : 1;
}
