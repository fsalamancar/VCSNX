// build_unit_ir(): the decisions of PSPRecomp's emit_function_source / emit_target (profiles/vcs/tools/
// vcs_codegen_main.cpp lines 829-1238, f6e7d41, MIT: LICENSE.upstream), kept as pieces. Same texts, same order.
#include "unit_ir.hpp"

#include "instruction_text.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"

#include <iomanip>
#include <sstream>
#include <utility>

namespace vcsnx::codegen {
namespace {

using psprecomp::hex32;
using Kind = psprecomp::OpcodeKind;

// VCS sites the original generator handles by address; its comments explain each one.
constexpr std::uint32_t kDeflateHotLoop = 0x08B64AD8u;
constexpr std::uint32_t kDeflateHotLoopExit = 0x08B64A90u;
constexpr std::uint32_t kCollisionReturn = 0x08931438u;
constexpr std::uint32_t kDeflateEntry = 0x08B648B0u;
constexpr std::uint32_t kNativeVfpu = 0x088B1780u;
constexpr std::uint32_t kNativeVfpuIndirect = 0x0886269Cu;

// The original generator's text for the raw-DEFLATE hot loop, without its final "goto L_08B64A90;".
constexpr const char *kDeflateHookText =
    "    ctx.set_gpr(10, ctx.gpr[14] < ctx.gpr[20] ? 1u : 0u);\n"
    "    if (ctx.gpr[10] == 0u) {\n"
    "        ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"
    "        goto L_08B64E58;\n"
    "    }\n"
    "    { const std::uint32_t lz_destination = ctx.gpr[4];\n"
    "      const std::uint32_t lz_source_cursor = ctx.gpr[20];\n"
    "      const std::uint32_t lz_source = lz_source_cursor - static_cast<std::uint32_t>(1);\n"
    "      const std::uint32_t lz_length = ctx.gpr[1] - lz_destination;\n"
    "      rt.memory().aot_copy_lz_match(lz_destination, lz_source, lz_length);\n"
    "      ctx.set_gpr(4, ctx.gpr[1]);\n"
    "      ctx.set_gpr(20, lz_source_cursor + lz_length); }\n";

// The original generator's ped-vs-building collision fix, written before the instruction at kCollisionReturn.
constexpr const char *kCollisionHookText =
    "    if (ctx.gpr[2] != 0u &&\n"
    "        (rt.memory().aot_load32(ctx.gpr[16] + 72u) & 14u) == 6u &&\n"
    "        (rt.memory().aot_load32(ctx.gpr[18] + 72u) & 14u) == 2u) {\n"
    "        const float ped_vz = std::bit_cast<float>(rt.memory().aot_load32(ctx.gpr[16] + 328u));\n"
    "        if (ped_vz <= 0.0f) {\n"
    "            const std::uint32_t count = ctx.gpr[2] > 32u ? 32u : ctx.gpr[2];\n"
    "            for (std::uint32_t i = 0; i < count; ++i) {\n"
    "                const std::uint32_t point = ctx.gpr[17] + i * 32u;\n"
    "                const float nz = std::bit_cast<float>(rt.memory().aot_load32(point + 24u));\n"
    "                if (nz < -0.5f) {\n"
    "                    for (std::uint32_t component = 16u; component <= 24u; component += 4u) {\n"
    "                        const std::uint32_t bits = rt.memory().aot_load32(point + component);\n"
    "                        rt.memory().aot_store32(point + component, bits ^ 0x80000000u);\n"
    "                    }\n"
    "                }\n"
    "            }\n"
    "        }\n"
    "    }\n";

Piece make(PieceKind kind, std::uint32_t pc, std::string text, bool conditional = false) {
    Piece piece;
    piece.kind = kind;
    piece.pc = pc;
    piece.text = std::move(text);
    piece.conditional = conditional;
    return piece;
}

Piece goto_piece(std::uint32_t pc, std::uint32_t target, const std::string &indent, bool conditional) {
    Piece piece = make(PieceKind::Goto, pc, indent + "goto " + label_name(target) + ";\n", conditional);
    piece.target = target;
    return piece;
}

// --fast leaves out the infinity-times-zero test: AArch64 FMUL already returns the default NaN 0x7FC00000 there.
std::string fast_mul_s(const psprecomp::DecodedInstruction &d) {
    return "    ctx.fpr[" + std::to_string(d.sa) + "] = ctx.fpr[" + std::to_string(d.rd) + "] * ctx.fpr[" +
           std::to_string(d.rt) + "];\n";
}

// --fast writes add / sub over the locals. @@EXIT_STORE@@ is where render_fast() writes the dirty registers back
// before the overflow is reported (the destination is not written then, as in execute_signed_add).
std::string fast_signed(const psprecomp::DecodedInstruction &d, std::uint32_t pc, bool subtract) {
    return std::string("    { const std::int64_t signed_result = static_cast<std::int64_t>(static_cast<std::int32_t>(") +
           reg(d.rs) + ")) " + (subtract ? "-" : "+") + " static_cast<std::int64_t>(static_cast<std::int32_t>(" +
           reg(d.rt) + "));\n"
           "      if (signed_result < -2147483648LL || signed_result > 2147483647LL) { @@EXIT_STORE@@ rt.arithmetic_overflow(" +
           hex32(pc) + "u, " + hex32(d.word) + "u); return; }\n"
           "      ctx.set_gpr(" + std::to_string(d.rd) +
           ", static_cast<std::uint32_t>(static_cast<std::int32_t>(signed_result))); }\n";
}

Piece instruction_piece(const psprecomp::DecodedInstruction &d, std::uint32_t pc, bool conditional) {
    Piece piece = make(PieceKind::Code, pc, emit_regular(d, pc), conditional);
    piece.instruction = true;
    if (d.kind == Kind::MulS) piece.fast_text = fast_mul_s(d);
    else if (d.kind == Kind::Add) piece.fast_text = fast_signed(d, pc, false);
    else if (d.kind == Kind::Sub) piece.fast_text = fast_signed(d, pc, true);
    return piece;
}

class Builder {
public:
    Builder(const UnitInput &input, const psprecomp::GuestMemory &memory) : input_(input), memory_(memory) {}
    [[nodiscard]] Block block(std::uint32_t start) const;

private:
    [[nodiscard]] bool direct_unit(std::uint32_t target) const;
    [[nodiscard]] std::string chain_expression(std::uint32_t target) const;
    void edge(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t target, const std::string &indent,
              bool conditional) const;
    void branch(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                const psprecomp::DecodedInstruction &slot) const;
    void jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
              const psprecomp::DecodedInstruction &slot) const;
    void register_jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                       const psprecomp::DecodedInstruction &slot) const;
    void native_call(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t address, const std::string &pc_text) const;

    const UnitInput &input_;
    const psprecomp::GuestMemory &memory_;
};

bool Builder::direct_unit(std::uint32_t target) const {
    if (input_.unit_span_bytes == 0u || target < input_.executable_base) return false;
    const std::uint32_t unit = (target - input_.executable_base) / input_.unit_span_bytes;
    return input_.generated_units == nullptr || input_.generated_units->contains(unit);
}

std::string Builder::chain_expression(std::uint32_t target) const {
    const std::uint32_t unit = (target - input_.executable_base) / input_.unit_span_bytes;
    if (input_.direct_entry_ids != nullptr) {
        const auto found = input_.direct_entry_ids->find(target);
        if (found != input_.direct_entry_ids->end() && found->second != 0u)
            return "rt.invoke_chained_direct<&" + generated_unit_cpp_entry_name(unit) + ", " + std::to_string(unit) +
                   "u, " + std::to_string(found->second) + "u, " + hex32(target) + "u>(ctx, &aot_mem)";
    }
    return "rt.invoke_chained_direct<&" + generated_unit_cpp_name(unit) + ", " + std::to_string(unit) +
           "u>(ctx, &aot_mem)";
}

// emit_target.
void Builder::edge(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t target, const std::string &indent,
                   bool conditional) const {
    if (input_.entry_labels.contains(target)) {
        out.push_back(goto_piece(pc, target, indent, conditional));
        return;
    }
    if (input_.import_stubs != nullptr && input_.import_stubs->contains(target)) {
        out.push_back(make(PieceKind::Exit, pc, indent + "ctx.pc = " + hex32(target) + "u; return;\n", conditional));
        return;
    }
    if (direct_unit(target))
        out.push_back(make(PieceKind::TailCall, pc, indent + "(void)" + chain_expression(target) + "; return;\n",
                           conditional));
    else
        out.push_back(make(PieceKind::TailCall, pc,
                           indent + "ctx.pc = " + hex32(target) +
                               "u; (void)rt.invoke_chained_call(ctx, &aot_mem); return;\n",
                           conditional));
}

void Builder::branch(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                     const psprecomp::DecodedInstruction &slot) const {
    const std::uint32_t target = pc + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4);
    const std::uint32_t fallthrough = pc + 8u;
    const std::string condition = branch_condition(d);
    if (is_link_branch(d.kind)) out.push_back(make(PieceKind::Code, pc, "    ctx.set_gpr(31, " + hex32(pc + 8u) + "u);\n"));
    if (is_likely_branch(d.kind)) {
        out.push_back(make(PieceKind::Scaffold, pc, "    if (" + condition + ") {\n"));
        out.push_back(instruction_piece(slot, pc + 4u, true));
        edge(out, pc, target, "        ", true);
        out.push_back(make(PieceKind::Scaffold, pc, "    }\n"));
        edge(out, pc, fallthrough, "    ", false);
    } else {
        out.push_back(make(PieceKind::Scaffold, pc, "    { const bool branch_taken = " + condition + ";\n"));
        out.push_back(instruction_piece(slot, pc + 4u, false));
        out.push_back(make(PieceKind::Scaffold, pc, "      if (branch_taken) {\n"));
        edge(out, pc, target, "          ", true);
        out.push_back(make(PieceKind::Scaffold, pc, "      }\n"));
        edge(out, pc, fallthrough, "      ", false);
        out.push_back(make(PieceKind::Scaffold, pc, "    }\n"));
    }
}

void Builder::native_call(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t address,
                          const std::string &pc_text) const {
    const std::uint32_t return_pc = pc + 8u;
    const std::string text = pc_text + "    rt.invoke_native_fast_path(" + hex32(address) + "u, ctx);\n";
    if (input_.entry_labels.contains(return_pc)) {
        Piece piece = make(PieceKind::CallReturn, pc,
                           text + "    if (ctx.pc == " + hex32(return_pc) + "u) goto " + label_name(return_pc) +
                               ";\n    return;\n");
        piece.target = return_pc;
        out.push_back(std::move(piece));
    } else {
        out.push_back(make(PieceKind::TailCall, pc, text + "    return;\n"));
    }
}

void Builder::jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                   const psprecomp::DecodedInstruction &slot) const {
    const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
    const std::uint32_t return_pc = pc + 8u;
    const bool link = d.kind == Kind::Jal;
    if (link) out.push_back(make(PieceKind::Code, pc, "    ctx.set_gpr(31, " + hex32(pc + 8u) + "u);\n"));
    out.push_back(instruction_piece(slot, pc + 4u, false));
    if (!link) {
        edge(out, pc, target, "    ", false);
    } else if (target == kDeflateEntry) {
        out.push_back(make(PieceKind::Exit, pc, "    ctx.pc = 0x08B648B0u;\n    return;\n"));
    } else if (input_.native_targets != nullptr && input_.native_targets->contains(target)) {
        native_call(out, pc, target, "    ctx.pc = " + hex32(target) + "u;\n");
    } else if (input_.entry_labels.contains(target)) {
        Piece piece = goto_piece(pc, target, "    ", false);
        piece.call = true;
        out.push_back(std::move(piece));
    } else if (target == kNativeVfpu) {
        native_call(out, pc, kNativeVfpu, "    ctx.pc = " + hex32(target) + "u;\n");
    } else if (input_.import_stubs != nullptr && input_.import_stubs->contains(target)) {
        out.push_back(make(PieceKind::Exit, pc, "    ctx.pc = " + hex32(target) + "u;\n    return;\n"));
    } else {
        const bool direct = direct_unit(target);
        const std::string call = direct ? chain_expression(target) : "rt.invoke_chained_call(ctx, &aot_mem)";
        std::string text = direct ? "" : "    ctx.pc = " + hex32(target) + "u;\n";
        if (input_.entry_labels.contains(return_pc)) {
            Piece piece = make(PieceKind::CallReturn, pc,
                               text + "    if (" + call + " && ctx.pc == " + hex32(return_pc) + "u) goto " +
                                   label_name(return_pc) + ";\n    return;\n");
            piece.target = return_pc;
            out.push_back(std::move(piece));
        } else {
            out.push_back(make(PieceKind::TailCall, pc, text + "    (void)" + call + ";\n    return;\n"));
        }
    }
}

void Builder::register_jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                            const psprecomp::DecodedInstruction &slot) const {
    const std::uint32_t link = d.rd == 0u ? 31u : d.rd;
    const bool jalr = d.kind == Kind::Jalr;
    out.push_back(make(PieceKind::Scaffold, pc, "    jump_target = " + reg(d.rs) + ";\n"));
    if (jalr)
        out.push_back(make(PieceKind::Code, pc, "    ctx.set_gpr(" + std::to_string(link) + ", " + hex32(pc + 8u) + "u);\n"));
    out.push_back(instruction_piece(slot, pc + 4u, false));
    if (jalr && pc == kNativeVfpuIndirect) {
        native_call(out, pc, kNativeVfpu, "    ctx.pc = jump_target;\n");
    } else if (jalr) {
        const std::uint32_t return_pc = pc + 8u;
        const std::string text = "    ctx.pc = jump_target;\n";
        if (input_.entry_labels.contains(return_pc)) {
            Piece piece = make(PieceKind::CallReturn, pc,
                               text + "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == " + hex32(return_pc) +
                                   "u) goto " + label_name(return_pc) + ";\n    return;\n");
            piece.target = return_pc;
            out.push_back(std::move(piece));
        } else {
            out.push_back(make(PieceKind::TailCall, pc, text + "    (void)rt.invoke_chained_call(ctx, &aot_mem);\n    return;\n"));
        }
    } else {
        out.push_back(make(PieceKind::Dispatch, pc,
                           "    local_pc = jump_target;\n"
                           "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
                           "    ctx.pc = jump_target;\n"
                           "    return;\n"));
    }
}

Block Builder::block(std::uint32_t start) const {
    Block block;
    block.label = start;
    auto &out = block.pieces;
    std::uint32_t pc = start;
    while (input_.instructions.contains(pc)) {
        if (pc != start && input_.entry_labels.contains(pc)) {
            out.push_back(goto_piece(pc, pc, "    ", false));
            break;
        }
        if (pc == kDeflateHotLoop) {
            out.push_back(make(PieceKind::Code, pc, kDeflateHookText));
            out.push_back(goto_piece(pc, kDeflateHotLoopExit, "    ", false));
            break;
        }
        if (pc == kCollisionReturn) out.push_back(make(PieceKind::Code, pc, kCollisionHookText));

        const auto decoded = decode_as_upstream(memory_.load32(pc));
        if (decoded.has_delay_slot()) {
            const auto slot = decode_as_upstream(memory_.load32(pc + 4u));
            if (slot.is_control_flow()) {
                out.push_back(make(PieceKind::Exit, pc,
                                   "    rt.unsupported(" + hex32(pc + 4u) + "u, " + hex32(slot.word) +
                                       "u, \"control flow in delay slot\"); return;\n"));
            } else if (is_branch(decoded.kind)) {
                branch(out, pc, decoded, slot);
            } else if (decoded.kind == Kind::J || decoded.kind == Kind::Jal) {
                jump(out, pc, decoded, slot);
            } else {
                register_jump(out, pc, decoded, slot);
            }
            break;
        }
        if (decoded.kind == Kind::Syscall || decoded.kind == Kind::Vfpu || decoded.kind == Kind::Unsupported) {
            out.push_back(make(PieceKind::Exit, pc,
                               "    rt.unsupported(" + hex32(pc) + "u, " + hex32(decoded.word) + "u, \"" +
                                   cpp_escape(decoded.mnemonic) + " not lowered yet\"); return;\n"));
            break;
        }
        out.push_back(instruction_piece(decoded, pc, false));
        const std::uint32_t next = pc + 4u;
        if (!input_.instructions.contains(next)) {
            out.push_back(make(PieceKind::Exit, pc, "    ctx.pc = " + hex32(next) + "u; return;\n"));
            break;
        }
        if (input_.entry_labels.contains(next)) {
            out.push_back(goto_piece(pc, next, "    ", false));
            break;
        }
        pc = next;
    }
    return block;
}

}  // namespace

UnitIr build_unit_ir(const UnitInput &input, const psprecomp::GuestMemory &memory) {
    UnitIr unit;
    unit.name = input.name;
    unit.entry_labels = input.entry_labels;
    const Builder builder(input, memory);
    for (const std::uint32_t label : input.entry_labels) unit.blocks.push_back(builder.block(label));
    return unit;
}

std::string generated_unit_cpp_name(std::uint32_t unit) {
    std::ostringstream name;
    name << "recomp_unit_" << std::setfill('0') << std::setw(4) << unit;
    return name.str();
}

std::string generated_unit_cpp_entry_name(std::uint32_t unit) { return generated_unit_cpp_name(unit) + "_entry"; }

std::string label_name(std::uint32_t pc) { return "L_" + hex32(pc).substr(2); }

}  // namespace vcsnx::codegen
