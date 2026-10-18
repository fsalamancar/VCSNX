// --fast text (tools/vcsnx_codegen/render_fast.hpp): registers in locals, read where a dispatcher or a call enters
// a label, written back before control leaves the unit.
#include "lowering.hpp"
#include "register_flow.hpp"
#include "render_fast.hpp"
#include "unit_ir.hpp"
#include "test_support.hpp"

#include "psprecomp/guest_memory.hpp"

#include <set>

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

std::string fast_text(const UnitIr &unit) {
    const UnitFlow flow = analyze_unit(unit);
    const FastText fast = render_fast(unit, flow);
    return finish_fast_text(lower_unit_text(fast.text), fast);
}

Piece piece(PieceKind kind, std::uint32_t pc, std::string text, std::uint32_t target = 0u) {
    Piece p;
    p.kind = kind;
    p.pc = pc;
    p.text = std::move(text);
    p.target = target;
    return p;
}

// A: $4 += 1, then a call that comes back to B. B: $2 = $4, then leave.
UnitIr call_unit() {
    UnitIr unit;
    unit.name = "recomp_unit_0000";
    unit.entry_labels = {0x08804000u, 0x08804010u};
    unit.blocks = {
        {0x08804000u,
         {piece(PieceKind::Code, 0x08804000u, "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"),
          piece(PieceKind::CallReturn, 0x08804004u,
                "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == 0x08804010u) goto L_08804010;\n"
                "    return;\n",
                0x08804010u)}},
        {0x08804010u,
         {piece(PieceKind::Code, 0x08804010u, "    ctx.set_gpr(2, ctx.gpr[4]);\n"),
          piece(PieceKind::Exit, 0x08804014u, "    ctx.pc = 0x08900000u; return;\n")}},
    };
    return unit;
}

bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

}  // namespace

int main() {
    return vcsnx_test::run({
        {"the dispatcher reads what each label needs", [] {
             const std::string text = fast_text(call_unit());
             require(has(text, "    case 1u: g4 = ctx.gpr[4];  goto L_08804000;\n"), "entry A");
             require(has(text, "    case 2u: g4 = ctx.gpr[4];  goto L_08804010;\n"), "entry B");
         }},
        {"registers are locals between the moves", [] {
             const std::string text = fast_text(call_unit());
             require(has(text, "    g4 = (g4 + static_cast<std::uint32_t>(1));\n"), "addiu");
             require(has(text, "    g2 = (g4);\n"), "move");
         }},
        {"a call writes back what is dirty and its return reads what comes next", [] {
             const std::string text = fast_text(call_unit());
             require(has(text, "    ctx.gpr[4] = g4; \n"
                               "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == 0x08804010u) { g4 = ctx.gpr[4];  goto L_08804010; }\n"),
                     "call");
         }},
        {"the call that does not come back leaves without writing anything", [] {
             require(has(fast_text(call_unit()), "goto L_08804010; }\n    return;\n"), "straight to return");
         }},
        {"an exit writes back first", [] {
             require(has(fast_text(call_unit()), "    ctx.gpr[2] = g2; \n    ctx.pc = 0x08900000u; return;\n"), "exit");
         }},
        {"the dispatcher reads and the jr writes back", [] {
             UnitIr unit = call_unit();
             unit.blocks[1].pieces[1] = piece(PieceKind::Dispatch, 0x08804014u,
                                              "    local_pc = jump_target;\n"
                                              "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
                                              "    ctx.pc = jump_target;\n"
                                              "    return;\n");
             require(has(fast_text(unit), "    ctx.gpr[2] = g2; \n    local_pc = jump_target;\n"), "jr");
         }},
        {"no register is reached through ctx any other way", [] {
             const std::string text = fast_text(call_unit());
             require(!has(text, "ctx.set_gpr(") && !has(text, "ctx.fpr_bits(") && !has(text, "@@"), "forms");
         }},
        {"a call into the same unit writes back, then loads what the callee reads", [] {
             UnitIr unit = call_unit();
             Piece call = piece(PieceKind::Goto, 0x08804004u, "    goto L_08804010;\n", 0x08804010u);
             call.call = true;
             unit.blocks[0].pieces[1] = call;
             require(has(fast_text(unit), "    ctx.gpr[4] = g4; \n    { g4 = ctx.gpr[4];  goto L_08804010; }\n"), "call site");
         }},
        {"add writes back before reporting an overflow; mul.s has no infinity test", [] {
             psprecomp::GuestMemory memory;
             // addiu a0,a0,1 / add v0,a0,a1 / mul.s f2,f4,f6 / jr ra / (nop)
             const std::uint32_t words[] = {0x24840001u, 0x00851020u, 0x46062082u, 0x03E00008u, 0x00000000u};
             UnitInput input;
             for (std::uint32_t i = 0; i < 5u; ++i) {
                 memory.store32(0x08804000u + i * 4u, words[i]);
                 input.instructions.insert(0x08804000u + i * 4u);
             }
             input.name = "recomp_unit_0000";
             input.address = 0x08804000u;
             input.entry_labels = {0x08804000u};
             input.executable_base = 0x08804000u;
             input.unit_span_bytes = 16384u;
             const std::string text = fast_text(build_unit_ir(input, memory));
             require(has(text, "{ ctx.gpr[4] = g4;  rt.arithmetic_overflow(0x08804004u, 0x00851020u); return; }"), "add");
             require(has(text, "    f2 = f4 * f6;\n") && !has(text, "isinf"), "mul.s");
         }},
    });
}
