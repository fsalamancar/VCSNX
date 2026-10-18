#pragma once
// The original generator's four text passes over a unit's text (f6e7d41, MIT: LICENSE.upstream), in its order:
// constant GPR writes, FPR accesses, AOT memory accesses, VFPU templates.

#include <string>

namespace vcsnx::codegen {

[[nodiscard]] std::string lower_constant_gpr_writes(std::string text);
[[nodiscard]] std::string lower_aot_memory_accesses(std::string text);
[[nodiscard]] std::string lower_constant_fpr_accesses(std::string text);
[[nodiscard]] std::string lower_constant_vfpu_accesses(std::string text);

// All four, in the original generator's order.
[[nodiscard]] std::string lower_unit_text(std::string text);

// --fast only, after lower_unit_text(): vtfm writes its result with a constexpr `vfpu_side`, which the VFPU pass
// (constant lengths only) leaves as an out-of-line call; this one takes the inline template instead.
[[nodiscard]] std::string lower_fast_vfpu_writes(std::string text);

}  // namespace vcsnx::codegen
