#include "gpu_frame_hold.hpp"

namespace vcsnx {

void step_gpu_frame_hold(bool &holding, std::uint64_t &idle_vblanks, bool gpu_frame_ready,
                         bool ge_lists_in_flight, bool guest_frame_changed) noexcept {
    if (gpu_frame_ready) {
        holding = true;
        idle_vblanks = 0u;
    } else if (holding && (ge_lists_in_flight || !guest_frame_changed)) {
        idle_vblanks = 0u; // the GPU is busy, or RAM has nothing new to show
    } else if (holding && ++idle_vblanks > 4u) {
        holding = false;
    }
}

std::uint64_t guest_frame_signature(std::span<const std::uint8_t> bytes, std::uint32_t width, std::uint32_t height,
                                    std::uint32_t stride, std::uint32_t bytes_per_pixel) noexcept {
    constexpr std::size_t kSkippedBytes = 64u * 64u * 2u;  // the car reflection map
    const std::size_t row_bytes = static_cast<std::size_t>(stride) * bytes_per_pixel;
    if (width == 0u || height == 0u || bytes_per_pixel == 0u || stride < width ||
        bytes.size() < row_bytes * height)
        return 0u;
    std::uint64_t hash = 1469598103934665603ull;
    for (std::uint32_t y = 0u; y < height; y += 8u) {
        for (std::uint32_t x = 0u; x < width; x += 8u) {
            const std::size_t at = static_cast<std::size_t>(y) * row_bytes + static_cast<std::size_t>(x) * bytes_per_pixel;
            if (at < kSkippedBytes) continue;
            for (std::uint32_t b = 0u; b < bytes_per_pixel; ++b) {
                hash ^= bytes[at + b];
                hash *= 1099511628211ull;
            }
        }
    }
    return hash == 0u ? 1u : hash;
}

void GuestFrameWatch::note_gpu_frame(std::uint32_t address, std::uint64_t signature) noexcept {
    for (Entry &entry : entries_) {
        if (entry.used && entry.address == address) {
            entry.signature = signature;
            return;
        }
    }
    entries_[next_] = {address, signature, true};
    next_ = (next_ + 1u) % static_cast<std::uint32_t>(entries_.size());
}

bool GuestFrameWatch::changed(std::uint32_t address, std::uint64_t signature) const noexcept {
    for (const Entry &entry : entries_)
        if (entry.used && entry.address == address) return entry.signature != signature;
    return true;
}

} // namespace vcsnx
