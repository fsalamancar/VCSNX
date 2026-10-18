// The Mac comparison build's pure parts (platform/switch/codegen_compare.hpp) and the memory copy it relies on.
#include "codegen_compare.hpp"
#include "test_support.hpp"

#include "psprecomp/guest_memory.hpp"

#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"each pc up to its limit", [] {
             vcsnx::CompareSampler sampler(2u, 100u);
             require(sampler.take(0x08900000u, 0) && sampler.take(0x08900000u, 1), "twice");
             require(!sampler.take(0x08900000u, 2), "not a third time");
             require(sampler.take(0x08900004u, 3) && sampler.distinct_pcs() == 2u, "another pc");
         }},
        {"at most so many a second", [] {
             vcsnx::CompareSampler sampler(100u, 2u);
             require(sampler.take(1u, 0) && sampler.take(2u, 10) && !sampler.take(3u, 20), "two in the first second");
             require(sampler.take(3u, 1000), "the next second");
             require(sampler.distinct_pcs() == 3u, "a refused pc is not counted");
         }},
        {"the same state has no difference", [] {
             psprecomp::AllegrexContext a;
             const std::vector<std::uint8_t> ram(16u, 0u), vram(8u, 0u);
             require(vcsnx::first_difference(a, a, ram, ram, vram, vram).empty(), "same");
         }},
        {"registers first, then RAM, then VRAM", [] {
             psprecomp::AllegrexContext a, b;
             b.gpr[4] = 2u;
             std::vector<std::uint8_t> ram_a(16u, 0u), ram_b(16u, 0u), vram(8u, 0u);
             ram_b[5] = 1u;
             require(vcsnx::first_difference(a, b, ram_a, ram_b, vram, vram) == "gpr[4] classic=0x00000000 fast=0x00000002",
                     vcsnx::first_difference(a, b, ram_a, ram_b, vram, vram));
             require(vcsnx::first_difference(a, a, ram_a, ram_b, vram, vram) == "ram 0x08000004 classic=0x00000000 fast=0x00000100",
                     vcsnx::first_difference(a, a, ram_a, ram_b, vram, vram));
         }},
        {"floats compare by their bits", [] {
             psprecomp::AllegrexContext a, b;
             a.fpr[3] = 0.0f;
             b.fpr[3] = -0.0f;
             const std::vector<std::uint8_t> ram(4u, 0u);
             require(vcsnx::first_difference(a, b, ram, ram, ram, ram) == "fpr[3] classic=0x00000000 fast=0x80000000", "signed zero");
         }},
        {"RAM comes back with the same buffers", [] {
             psprecomp::GuestMemory memory;
             memory.store32(0x08800000u, 1u);
             std::vector<std::uint8_t> ram;
             memory.save_ram(ram);
             auto view = memory.aot_fast_view();
             memory.store32(0x08800000u, 2u);
             memory.restore_ram(ram);
             require(memory.load32(0x08800000u) == 1u && view.aot_load32(0x08800000u) == 1u, "restored");
             require(memory.ram_contents().size() == ram.size(), "same size");
         }},
        {"VRAM is left alone: the GE worker writes it at the same time", [] {
             psprecomp::GuestMemory memory;
             std::vector<std::uint8_t> ram;
             memory.save_ram(ram);
             memory.store32(0x04000000u, 7u);
             memory.restore_ram(ram);
             require(memory.load32(0x04000000u) == 7u, "VRAM kept");
         }},
    });
}
