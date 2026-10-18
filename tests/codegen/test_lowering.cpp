// The --fast text pass (tools/vcsnx_codegen/lowering.hpp): vtfm's write with a constexpr size becomes the template.
#include "lowering.hpp"
#include "test_support.hpp"

int main() {
    using vcsnx::codegen::lower_fast_vfpu_writes;
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"vtfm's write takes the template with its constexpr side", [] {
             require(lower_fast_vfpu_writes("      ctx.write_vfpu_vector_with_destination_prefix(vfpu_result, 12u, vfpu_side);\n") ==
                         "      ctx.write_vfpu_vector_with_destination_prefix_ct<12u, vfpu_side>(vfpu_result);\n",
                     "template");
         }},
        {"other writes are left as they are", [] {
             const std::string text = "    ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, 4u, length);\n";
             require(lower_fast_vfpu_writes(text) == text, "unchanged");
         }},
    });
}
