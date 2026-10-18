// The validation of native game functions (platform/switch/native_check.hpp): what a native replacement must
// reproduce of the generated original, run from the same input.
#include "native_check.hpp"
#include "test_support.hpp"

#include "psprecomp/allegrex_context.hpp"

#include <vector>

namespace {

constexpr std::uint32_t kRam = 0x08000000u;
constexpr std::uint32_t kSp = kRam + 0x20000u;

}  // namespace

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the same result has no difference", [] {
             psprecomp::AllegrexContext a;
             const std::vector<std::uint8_t> ram(0x30000u, 0u);
             require(vcsnx::native_difference(a, a, ram, ram, kSp).empty(), "same");
         }},
        {"scratch registers may differ", [] {
             psprecomp::AllegrexContext a, b;
             b.gpr[8] = 1u;    // t0
             b.gpr[1] = 2u;    // at
             b.fpr[4] = 3.0f;  // a scratch float
             b.vfpu[5] = 4.0f;
             b.hi = 5u;
             const std::vector<std::uint8_t> ram(0x30000u, 0u);
             require(vcsnx::native_difference(a, b, ram, ram, kSp).empty(), "scratch");
         }},
        {"results and saved registers must match", [] {
             const std::vector<std::uint8_t> ram(0x30000u, 0u);
             psprecomp::AllegrexContext a, b;
             b.gpr[2] = 7u;
             require(vcsnx::native_difference(a, b, ram, ram, kSp) == "gpr[2] reference=0x00000000 native=0x00000007",
                     "v0");
             b = a;
             b.gpr[16] = 1u;
             require(!vcsnx::native_difference(a, b, ram, ram, kSp).empty(), "s0");
             b = a;
             b.gpr[29] = 1u;
             require(!vcsnx::native_difference(a, b, ram, ram, kSp).empty(), "sp");
             b = a;
             b.pc = 1u;
             require(!vcsnx::native_difference(a, b, ram, ram, kSp).empty(), "pc");
             b = a;
             b.fpr[0] = 1.0f;
             require(vcsnx::native_difference(a, b, ram, ram, kSp) == "fpr[0] reference=0x00000000 native=0x3F800000",
                     "f0");
             b = a;
             b.fpr[20] = 1.0f;
             require(!vcsnx::native_difference(a, b, ram, ram, kSp).empty(), "f20");
         }},
        {"with the VFPU compared, its registers and condition bits must match", [] {
             const std::vector<std::uint8_t> ram(0x30000u, 0u);
             psprecomp::AllegrexContext a, b;
             b.vfpu[59] = 1.0f;
             require(vcsnx::native_difference(a, b, ram, ram, kSp, true) ==
                         "vfpu[59] reference=0x00000000 native=0x3F800000",
                     "vfpu register");
             b = a;
             b.vfpu_ctrl[3] = 0x31u;
             require(vcsnx::native_difference(a, b, ram, ram, kSp, true) ==
                         "vfpu_ctrl[3] reference=0x00000000 native=0x00000031",
                     "condition bits");
             require(vcsnx::native_difference(a, b, ram, ram, kSp).empty(), "not compared by default");
         }},
        {"RAM must match except the free stack below the input sp", [] {
             psprecomp::AllegrexContext a;
             const std::vector<std::uint8_t> ram(0x30000u, 0u);
             std::vector<std::uint8_t> below = ram, above = ram;
             below[0x20000u - 8u] = 0x11u;   // a spill slot of the original
             above[0x20000u + 4u] = 0x22u;   // the caller's frame
             require(vcsnx::native_difference(a, a, ram, below, kSp).empty(), "free stack");
             require(vcsnx::native_difference(a, a, ram, above, kSp) == "ram 0x08020004 reference=0x00000000 native=0x00000022",
                     "caller frame");
         }},
    });
}
