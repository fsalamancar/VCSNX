#pragma once
// Textures that live in VRAM and that the game rewrites on the CPU, chiefly the 64x64 car reflection map VCS rebuilds at
// the start of the back buffer every frame. The GPU texture cache keys a texture by its address and format, not its
// bytes, so such a texture kept its first upload and every car reflected a frozen picture (2026-10-18: 3,300 of 4,800
// VRAM texture draws every 10 s sampled stale bytes). Their bytes are fingerprinted at every draw and, when they change,
// the new pixels are copied into the cached image (ge_gpu_backend_vulkan.cpp's refresh_texture_in_place).

#include <cstdint>

namespace vcsnx {

// The PSP's VRAM: 0x04000000-0x041FFFFF, and its uncached mirror 0x44000000.
[[nodiscard]] constexpr bool is_vram_texture(std::uint32_t address) noexcept {
    return (address & 0x0F000000u) == 0x04000000u;
}

// Whether a cached VRAM texture no longer matches its bytes: uploaded_signature is the fingerprint of the bytes its
// image was made from, current_signature the one at this draw (0 when they could not be read).
[[nodiscard]] constexpr bool vram_texture_stale(std::uint32_t address, std::uint64_t uploaded_signature,
                                                std::uint64_t current_signature) noexcept {
    return is_vram_texture(address) && current_signature != 0u && uploaded_signature != current_signature;
}

} // namespace vcsnx
