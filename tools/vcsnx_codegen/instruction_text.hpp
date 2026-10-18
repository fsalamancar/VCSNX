#pragma once
// What each Allegrex instruction does, as C++ statements over AllegrexContext (2026-10-15, fps stage 3). The text
// is PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp (f6e7d41, MIT: LICENSE.upstream) unchanged, except that
// add and sub use the one-line form of the published corpus, so --classic reproduces it byte for byte.

#include "psprecomp/decoder.hpp"

#include <cstdint>
#include <sstream>
#include <string>

namespace vcsnx::codegen {

[[nodiscard]] std::string reg(std::uint32_t index);
[[nodiscard]] std::string cpp_escape(const std::string &text);

// vendor/'s decoder knows `break` (OpcodeKind::Break); the decoder that made the published corpus did not and called
// it an unsupported "special?". This keeps the published behavior: the runtime stops there.
[[nodiscard]] psprecomp::DecodedInstruction decode_as_upstream(std::uint32_t word);

[[nodiscard]] std::string emit_regular(const psprecomp::DecodedInstruction &d, std::uint32_t pc);

// emit_regular's three parts: each writes the instruction's statements and returns true, or returns false when the
// instruction belongs to another part.
bool emit_integer_fpu(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out);
bool emit_vfpu_setup(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out);
bool emit_vfpu_math(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out);

[[nodiscard]] bool is_branch(psprecomp::OpcodeKind kind);
[[nodiscard]] bool is_likely_branch(psprecomp::OpcodeKind kind);
[[nodiscard]] bool is_link_branch(psprecomp::OpcodeKind kind);
[[nodiscard]] std::string branch_condition(const psprecomp::DecodedInstruction &d);

}  // namespace vcsnx::codegen
