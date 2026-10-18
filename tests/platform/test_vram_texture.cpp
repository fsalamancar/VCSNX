// VRAM textures the game rewrites (the car reflection map) are refreshed when their bytes change
// (platform/switch/vram_texture.hpp).
#include "vram_texture.hpp"
#include "test_support.hpp"

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"VRAM addresses are the PSP's 0x04xxxxxx range, cached or not", [] {
             require(vcsnx::is_vram_texture(0x04000000u), "start of VRAM");
             require(vcsnx::is_vram_texture(0x04044000u), "the second display buffer");
             require(vcsnx::is_vram_texture(0x44000000u), "the uncached mirror");
             require(!vcsnx::is_vram_texture(0x08A00000u), "main RAM");
             require(!vcsnx::is_vram_texture(0u), "no texture");
         }},
        {"a VRAM texture whose bytes changed since its upload is stale", [] {
             require(vcsnx::vram_texture_stale(0x04000000u, 5u, 6u), "new bytes");
             require(!vcsnx::vram_texture_stale(0x04000000u, 5u, 5u), "same bytes");
         }},
        {"a texture in main RAM is never refreshed this way", [] {
             require(!vcsnx::vram_texture_stale(0x08A00000u, 5u, 6u), "RAM textures keep today's cache");
         }},
        {"no signature, no refresh", [] {
             require(!vcsnx::vram_texture_stale(0x04000000u, 5u, 0u), "the bytes could not be read");
         }},
    });
}
