#pragma once
// The frame readback in a ring of buffers (ge_gpu_backend_vulkan.cpp, 2026-10-14). The game thread copied every
// finished frame twice (3.6 MB from the readback buffer, then again for the window): 6.8% of its time on the Switch.
// Now the GPU writes each frame into one of kReadbackSlots buffers, mapped once; the window leases the last finished
// one and the main thread uploads it from there. A slot is not written while it is the last finished frame, still on
// the GPU, or leased.

#include <array>

namespace vcsnx {

// Four: the last finished frame, the frame still on the GPU (the render thread records the next one meanwhile,
// 2026-10-14), the one being written, and one the window may still hold.
inline constexpr int kReadbackSlots = 4;

// The slot the GPU writes the next frame into: the first after `latest` (the last finished frame, -1 before the
// first) that is neither `busy` (the frame still on the GPU, -1 for none) nor leased; if every such slot is leased,
// the first after `latest` that is not busy (the oldest lease loses its frame).
[[nodiscard]] constexpr int pick_readback_slot(int latest, int busy,
                                               const std::array<int, kReadbackSlots> &leases) noexcept {
    const int base = latest < 0 ? -1 : latest;
    for (int step = 1; step <= kReadbackSlots; ++step) {
        const int slot = (base + step) % kReadbackSlots;
        if (slot != latest && slot != busy && leases[static_cast<std::size_t>(slot)] == 0) return slot;
    }
    for (int step = 1; step <= kReadbackSlots; ++step) {
        const int slot = (base + step) % kReadbackSlots;
        if (slot != latest && slot != busy) return slot;
    }
    return (base + 1) % kReadbackSlots;
}

} // namespace vcsnx
