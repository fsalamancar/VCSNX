#pragma once
// A translated unit as blocks of pieces (2026-10-15, fps stage 3). The original generator's emit_function_source
// wrote the text in one pass; build_unit_ir() makes the same decisions but keeps each instruction, branch arm and
// exit as a piece, so render_classic() writes the original text byte for byte and render_fast() knows where control
// leaves the unit.

#include "psprecomp/guest_memory.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace vcsnx::codegen {

enum class PieceKind {
    Code,        // a guest instruction's statements (emit_regular), a link-register write, a profile hook or patch
    Scaffold,    // braces, branch conditions and "jump_target = ..." around a delay slot: reads, never writes
    Goto,        // "goto L_x;" to a label of this unit
    Exit,        // leaves the unit without a call: "ctx.pc = X; return;" or rt.unsupported(...)
    TailCall,    // a chained or native call whose result is ignored, then "return;"
    CallReturn,  // a call that resumes at `target` when it comes back there, otherwise "return;"
    Dispatch,    // jr: back through LOCAL_DISPATCH, or out once the local-transfer limit is reached
};

struct Piece {
    PieceKind kind{};
    std::uint32_t pc{};        // the guest instruction the piece comes from
    std::string text;          // the original generator's text, before the text passes
    bool conditional{};        // inside a branch arm: may not run when the block runs
    bool instruction{};        // Code written by emit_regular for the instruction at `pc`
    bool patched{};            // inserted or rewritten by a patch (patches.hpp)
    std::uint32_t target{};    // Goto, CallReturn: the label
    bool call{};               // Goto: a jal into this unit; --fast moves registers through ctx there
    std::string fast_text;     // Code: what --fast writes instead (mul.s, add, sub); empty: the same text
};

struct Block {
    std::uint32_t label{};
    std::vector<Piece> pieces;
};

struct UnitIr {
    std::string name;                      // recomp_unit_XXXX
    std::set<std::uint32_t> entry_labels;
    std::vector<Block> blocks;             // one per entry label, in address order
};

// emit_function_source's input in the original generator, plus the units that exist: a fixed call into a unit that
// was not generated goes through the generic chain, as in the published corpus.
struct UnitInput {
    std::string name;
    std::uint32_t address{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entry_labels;
    std::uint32_t executable_base{};
    std::uint32_t unit_span_bytes{};
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids{};
    const std::set<std::uint32_t> *import_stubs{};
    const std::set<std::uint32_t> *generated_units{};
    // VCSNX: functions with native code (vcs_native_fast_paths.cpp); a jal to one, even inside its own unit, calls
    // Runtime::invoke_native_fast_path, which runs the generated body when no native code is registered.
    const std::set<std::uint32_t> *native_targets{};
};

[[nodiscard]] UnitIr build_unit_ir(const UnitInput &input, const psprecomp::GuestMemory &memory);

[[nodiscard]] std::string generated_unit_cpp_name(std::uint32_t unit);
[[nodiscard]] std::string generated_unit_cpp_entry_name(std::uint32_t unit);
[[nodiscard]] std::string label_name(std::uint32_t pc);   // "L_088CCAF0"

}  // namespace vcsnx::codegen
