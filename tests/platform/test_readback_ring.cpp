// The frame readback in a ring of buffers (platform/switch/readback_ring.hpp): the GPU writes a frame where neither the
// last finished frame, nor the frame still on the GPU, nor a frame the window is still uploading lies, so the game
// thread no longer copies it.
#include "readback_ring.hpp"
#include "test_support.hpp"

#include <array>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the next slot after the last finished frame", [] {
             const std::array<int, vcsnx::kReadbackSlots> none{};
             require(vcsnx::pick_readback_slot(-1, -1, none) == 0, "the first frame");
             require(vcsnx::pick_readback_slot(0, -1, none) == 1, "after slot 0");
             require(vcsnx::pick_readback_slot(vcsnx::kReadbackSlots - 1, -1, none) == 0, "round");
         }},
        {"a slot the window is uploading is skipped", [] {
             std::array<int, vcsnx::kReadbackSlots> leases{};
             leases[1] = 1;
             require(vcsnx::pick_readback_slot(0, -1, leases) == 2, "slot 1 leased");
             for (int slot = 1; slot < vcsnx::kReadbackSlots; ++slot) leases[static_cast<std::size_t>(slot)] = 1;
             require(vcsnx::pick_readback_slot(0, -1, leases) == 1, "every other slot leased: the oldest lease is overwritten");
         }},
        {"the last finished frame is never written while it may still be shown", [] {
             std::array<int, vcsnx::kReadbackSlots> leases{};
             for (int latest = 0; latest < vcsnx::kReadbackSlots; ++latest)
                 require(vcsnx::pick_readback_slot(latest, -1, leases) != latest, "not the latest");
         }},
        {"the frame still on the GPU keeps its slot", [] {
             // The render thread records the next frame while the GPU still draws the previous one (2026-10-14): that
             // frame's slot is published only after the next one is submitted.
             std::array<int, vcsnx::kReadbackSlots> leases{};
             require(vcsnx::pick_readback_slot(0, 1, leases) == 2, "after the busy slot");
             for (int slot = 0; slot < vcsnx::kReadbackSlots; ++slot) leases[static_cast<std::size_t>(slot)] = 1;
             const int picked = vcsnx::pick_readback_slot(0, 1, leases);
             require(picked != 0 && picked != 1, "a lease loses its frame, not the latest or the busy one");
         }},
    });
}
