// What each piece reads and writes, and the unit's live and dirty registers (tools/vcsnx_codegen/register_flow.hpp).
#include "register_flow.hpp"
#include "test_support.hpp"

#include "psprecomp/common.hpp"

#include <initializer_list>
#include <string>

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

Piece piece(PieceKind kind, std::string text, bool conditional = false, std::uint32_t target = 0u) {
    Piece p;
    p.kind = kind;
    p.pc = 0x08900000u;
    p.text = std::move(text);
    p.conditional = conditional;
    p.target = target;
    return p;
}
Piece code(std::string text, bool conditional = false) { return piece(PieceKind::Code, std::move(text), conditional); }
Piece go(std::uint32_t target, bool conditional = false) {
    return piece(PieceKind::Goto, "    goto " + label_name(target) + ";\n", conditional, target);
}
Piece out() { return piece(PieceKind::Exit, "    ctx.pc = 0x08A00000u; return;\n"); }
Piece call_back(std::uint32_t target) {
    return piece(PieceKind::CallReturn,
                 "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == " + psprecomp::hex32(target) + "u) goto " +
                     label_name(target) + ";\n    return;\n",
                 false, target);
}

RegSet regs(std::initializer_list<std::size_t> list) {
    RegSet set;
    for (const std::size_t r : list) set.set(r);
    return set;
}

UnitIr unit_of(std::vector<Block> blocks) {
    UnitIr unit;
    unit.name = "recomp_unit_0000";
    for (const Block &block : blocks) unit.entry_labels.insert(block.label);
    unit.blocks = std::move(blocks);
    return unit;
}

bool throws(const Piece &p) {
    try {
        (void)piece_flow(p);
    } catch (const psprecomp::Error &) {
        return true;
    }
    return false;
}

constexpr std::uint32_t A = 0x08900000u, B = 0x08900010u, C = 0x08900020u;

}  // namespace

int main() {
    return vcsnx_test::run({
        {"a single assignment kills its register and reads its sources", [] {
             const PieceFlow f = piece_flow(code("    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"));
             require(f.uses == regs({4}) && f.kills == regs({4}) && f.writes == regs({4}), "addiu");
         }},
        {"a conditional delay slot kills nothing", [] {
             const PieceFlow f = piece_flow(code("    ctx.set_gpr(2, 0u + static_cast<std::uint32_t>(7));\n", true));
             require(f.kills.none() && f.writes == regs({2}), "likely delay slot");
         }},
        {"a block statement kills nothing but says what it may write", [] {
             const PieceFlow f = piece_flow(code(
                 "    { const float fs = ctx.fpr[4]; const float ft = ctx.fpr[6]; if (std::isinf(fs)) ctx.set_fpr_bits(2, "
                 "0x7FC00000u); else ctx.fpr[2] = fs * ft; }\n"));
             require(f.uses == regs({kFprBase + 4, kFprBase + 6}) && f.kills.none() &&
                         f.writes == regs({kFprBase + 2}),
                     "mul.s");
         }},
        {"hi and lo, compound assignments and comparisons", [] {
             const PieceFlow f = piece_flow(code("    { ctx.hi += ctx.gpr[5]; if (ctx.lo == 0u) ctx.gpr[6] = 1u; }\n"));
             require(f.uses == regs({kHi, 5, kLo}) && f.writes == regs({kHi, 6}), "hi/lo");
         }},
        {"fpr_bits reads, set_fpr_bits writes", [] {
             const PieceFlow f = piece_flow(code("    ctx.set_gpr(3, ctx.fpr_bits(7));\n"));
             require(f.uses == regs({kFprBase + 7}) && f.kills == regs({3}), "mfc1");
         }},
        {"$zero is never tracked", [] {
             require(piece_flow(code("    ctx.set_gpr(0, ctx.gpr[0] + 1u);\n")).writes.none(), "zero");
         }},
        {"a goto inside a patch counts as a jump", [] {
             const PieceFlow f = piece_flow(code("    if (vcs::vcs_camera_hook_enabled()) goto L_0898E1BC;\n"));
             require(f.gotos == std::vector<std::uint32_t>{0x0898E1BCu}, "goto");
         }},
        {"what the analysis cannot account for stops the generator", [] {
             require(throws(code("    ctx.cpu_magic = 1u;\n")), "unknown member");
             require(throws(code("    helper(ctx);\n")), "ctx passed whole");
             require(throws(code("    ctx.pc = 0x08900000u;\n")), "ctx.pc in code");
             require(throws(code("    rt.invoke_native_fast_path(0x088B1554u, ctx);\n")), "runtime call in code");
             require(throws(code("    int *p = &ctx.gpr[3];\n")), "address taken");
             require(throws(code("    ctx.set_gpr(3, 1u); return;\n")), "writes and returns");
             require(!throws(code("    ctx.set_fpu_condition(ctx.fpr[1] < ctx.fpr[2]);\n")), "fpu condition is fine");
         }},
        {"a register written before an exit is stored and needs no load", [] {
             const UnitFlow flow = analyze_unit(unit_of({{A, {code("    ctx.set_gpr(4, 1u);\n"), go(B)}}, {B, {out()}}}));
             require(flow.dirty_before[1][0] == regs({4}), "stored at B's exit");
             require(flow.live_in.at(B) == regs({4}) && flow.live_in.at(A).none(), "live");
         }},
        {"a register stored on a path that did not write it must have been loaded", [] {
             // A: branch on $5 to C, else to B. C writes $4 and goes to B. B exits and stores $4.
             const UnitFlow flow = analyze_unit(unit_of({
                 {A, {piece(PieceKind::Scaffold, "    { const bool branch_taken = ctx.gpr[5] == 0u;\n"), go(C, true), go(B)}},
                 {B, {out()}},
                 {C, {code("    ctx.set_gpr(4, 2u);\n"), go(B)}},
             }));
             require(flow.dirty_before[1][0] == regs({4}), "B stores $4");
             require(flow.live_in.at(C).none(), "C writes $4 first");
             require(flow.live_in.at(A) == regs({4, 5}), "A must load $4 for the path that skips C");
         }},
        {"a call stores what is dirty and its return loads what is read next", [] {
             const UnitFlow flow = analyze_unit(unit_of({
                 {A, {code("    ctx.set_gpr(2, 5u);\n"), call_back(B)}},
                 {B, {code("    ctx.set_gpr(3, ctx.gpr[2]);\n"), out()}},
             }));
             require(flow.dirty_before[0][1] == regs({2}), "stored before the call");
             require(flow.live_in.at(B) == regs({2}), "reloaded after it");
             require(flow.live_in.at(A).none(), "nothing loaded at A");
             require(flow.dirty_before[1][1] == regs({3}), "B stores only what it wrote");
         }},
        {"a call into the same unit writes back and starts the callee clean", [] {
             Piece call = go(C);
             call.call = true;
             const UnitFlow flow = analyze_unit(unit_of({
                 {A, {code("    ctx.set_gpr(4, 1u);\n"), call}},
                 {C, {code("    ctx.set_gpr(2, ctx.gpr[5]);\n"), out()}},
             }));
             require(flow.dirty_before[0][1] == regs({4}), "the caller's $4 is written back at the call");
             require(flow.dirty_before[1][1] == regs({2}), "the callee writes back only what it wrote");
             require(flow.live_in.at(C) == regs({5}), "the callee loads only what it reads");
             require(flow.live_in.at(A).none(), "the caller needs nothing of the callee");
         }},
        {"a jump to a label outside the unit stops the generator", [] {
             bool threw = false;
             try {
                 (void)analyze_unit(unit_of({{A, {go(C)}}}));
             } catch (const psprecomp::Error &) {
                 threw = true;
             }
             require(threw, "missing label");
         }},
    });
}
