// The unit IR and its classic text (tools/vcsnx_codegen/unit_ir.hpp, render_classic.hpp), on a made-up unit:
// addiu, a beq with its delay slot, jr $ra, a jal into the next unit, and add / mul.s for the fast text.
#include "render_classic.hpp"
#include "unit_ir.hpp"
#include "test_support.hpp"

#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <set>

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

constexpr std::uint32_t kBase = 0x08804000u;

struct TinyUnit {
    psprecomp::GuestMemory memory;
    std::map<std::uint32_t, std::uint16_t> ids{{0x08808000u, 1u}};
    std::set<std::uint32_t> imports;
    std::set<std::uint32_t> units{0u, 1u};
    UnitInput input;

    explicit TinyUnit(std::initializer_list<std::uint32_t> words, std::set<std::uint32_t> labels) {
        std::uint32_t pc = kBase;
        for (const std::uint32_t word : words) {
            memory.store32(pc, word);
            input.instructions.insert(pc);
            pc += 4u;
        }
        input.name = "recomp_unit_0000";
        input.address = kBase;
        input.entry_labels = std::move(labels);
        input.executable_base = kBase;
        input.unit_span_bytes = 16384u;
        input.direct_entry_ids = &ids;
        input.import_stubs = &imports;
        input.generated_units = &units;
    }
};

// 08804000 addiu a0,a0,1 / beq a0,a1,08804014 / (addiu v0,zero,7) / 0880400C jr ra / (nop) /
// 08804014 jal 08808000 / (nop) / 0880401C jr ra / (nop)
TinyUnit branchy() {
    return TinyUnit({0x24840001u, 0x10850003u, 0x24020007u, 0x03E00008u, 0x00000000u, 0x0E202000u, 0x00000000u,
                     0x03E00008u, 0x00000000u},
                    {0x08804000u, 0x0880400Cu, 0x08804014u, 0x0880401Cu});
}

const char *const kBranchyClassic =
    "static const std::uint16_t kEntryIds_recomp_unit_0000[8] = {\n"
    "    1, 0, 0, 2, 0, 3, 0, 4,\n"
    "};\n"
    "void recomp_unit_0000_entry(Runtime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, GuestMemory::AotFastView &aot_mem) {\n"
    "    std::uint32_t jump_target = 0u;\n"
    "    std::uint32_t local_transfers = 0u;\n"
    "    std::uint32_t local_pc = ctx.pc;\n"
    "    std::uint32_t entry_id = direct_entry_id;\n"
    "LOCAL_DISPATCH:\n"
    "    {\n"
    "    if (entry_id == 0u) {\n"
    "        const std::uint32_t entry_delta = local_pc - 0x08804000u;\n"
    "        entry_id = (entry_delta < 32u && (entry_delta & 3u) == 0u) ? kEntryIds_recomp_unit_0000[entry_delta >> 2u] : 0u;\n"
    "    }\n"
    "    switch (entry_id) {\n"
    "    case 1u: goto L_08804000;\n"
    "    case 2u: goto L_0880400C;\n"
    "    case 3u: goto L_08804014;\n"
    "    case 4u: goto L_0880401C;\n"
    "    default:\n"
    "        if (local_transfers == 0u) rt.unsupported(ctx.pc, 0u, \"invalid internal function entry\");\n"
    "        else ctx.pc = local_pc;\n"
    "        return;\n"
    "    }\n"
    "    }\n"
    "L_08804000:\n"
    "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"
    "    { const bool branch_taken = ctx.gpr[4] == ctx.gpr[5];\n"
    "    ctx.set_gpr(2, 0u + static_cast<std::uint32_t>(7));\n"
    "      if (branch_taken) {\n"
    "          goto L_08804014;\n"
    "      }\n"
    "      goto L_0880400C;\n"
    "    }\n"
    "L_0880400C:\n"
    "    jump_target = ctx.gpr[31];\n"
    "    // nop\n"
    "    local_pc = jump_target;\n"
    "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
    "    ctx.pc = jump_target;\n"
    "    return;\n"
    "L_08804014:\n"
    "    ctx.set_gpr(31, 0x0880401Cu);\n"
    "    // nop\n"
    "    if (rt.invoke_chained_direct<&recomp_unit_0001_entry, 1u, 1u, 0x08808000u>(ctx, &aot_mem) && ctx.pc == 0x0880401Cu) goto L_0880401C;\n"
    "    return;\n"
    "L_0880401C:\n"
    "    jump_target = ctx.gpr[31];\n"
    "    // nop\n"
    "    local_pc = jump_target;\n"
    "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
    "    ctx.pc = jump_target;\n"
    "    return;\n"
    "}\n"
    "\n"
    "void recomp_unit_0000(Runtime &rt, AllegrexContext &ctx) {\n"
    "    auto aot_mem = rt.memory().aot_fast_view();\n"
    "    recomp_unit_0000_entry(rt, ctx, 0u, aot_mem);\n"
    "}\n"
    "\n";

}  // namespace

int main() {
    return vcsnx_test::run({
        {"the classic text is the original generator's", [] {
             TinyUnit tiny = branchy();
             require(render_classic(build_unit_ir(tiny.input, tiny.memory)) == kBranchyClassic, "text");
         }},
        {"one block per entry label, in address order", [] {
             TinyUnit tiny = branchy();
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             require(ir.blocks.size() == 4u && ir.blocks[0].label == 0x08804000u && ir.blocks[3].label == 0x0880401Cu,
                     "blocks");
         }},
        {"a beq is a scaffold, its delay slot and two edges", [] {
             TinyUnit tiny = branchy();
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const auto &p = ir.blocks[0].pieces;
             require(p.size() == 8u, "eight pieces");
             require(p[0].kind == PieceKind::Code && p[0].instruction && p[0].pc == 0x08804000u, "addiu");
             require(p[1].kind == PieceKind::Scaffold && p[1].pc == 0x08804004u, "condition");
             require(p[2].kind == PieceKind::Code && p[2].pc == 0x08804008u && !p[2].conditional, "delay slot");
             require(p[4].kind == PieceKind::Goto && p[4].conditional && p[4].target == 0x08804014u, "taken");
             require(p[6].kind == PieceKind::Goto && !p[6].conditional && p[6].target == 0x0880400Cu, "fallthrough");
         }},
        {"a jr goes back through the dispatcher", [] {
             TinyUnit tiny = branchy();
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const auto &p = ir.blocks[1].pieces;
             require(p.size() == 3u && p[0].kind == PieceKind::Scaffold && p[2].kind == PieceKind::Dispatch, "jr");
         }},
        {"a jal into the same unit is a goto marked as a call", [] {
             // 08804000 jal 08804010 / (nop) / 08804008 jr ra / (nop) / 08804010 jr ra / (nop)
             TinyUnit tiny({0x0E201004u, 0x00000000u, 0x03E00008u, 0x00000000u, 0x03E00008u, 0x00000000u},
                           {0x08804000u, 0x08804008u, 0x08804010u});
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const Piece &call = ir.blocks[0].pieces[2];
             require(call.kind == PieceKind::Goto && call.call && call.target == 0x08804010u, "same-unit call");
             require(call.text == "    goto L_08804010;\n", "classic text unchanged");
             require(!ir.blocks[1].pieces.empty() && ir.blocks[1].pieces.back().kind == PieceKind::Dispatch, "jr");
         }},
        {"a jal into another unit resumes at its return address", [] {
             TinyUnit tiny = branchy();
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const auto &p = ir.blocks[2].pieces;
             require(p[0].kind == PieceKind::Code && !p[0].instruction, "$ra write");
             require(p[2].kind == PieceKind::CallReturn && p[2].target == 0x0880401Cu, "call");
         }},
        {"a call into a unit that was not generated takes the generic chain", [] {
             TinyUnit tiny = branchy();
             tiny.units = {0u};
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const auto &call = ir.blocks[2].pieces[2];
             require(call.text == "    ctx.pc = 0x08808000u;\n"
                                  "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == 0x0880401Cu) goto L_0880401C;\n"
                                  "    return;\n",
                     "generic chain");
         }},
        {"a jal to a native target calls the native code, even inside its own unit", [] {
             // 08804000 jal 08804010 / (nop) / 08804008 jr ra / (nop) / 08804010 jr ra / (nop)
             TinyUnit tiny({0x0E201004u, 0x00000000u, 0x03E00008u, 0x00000000u, 0x03E00008u, 0x00000000u},
                           {0x08804000u, 0x08804008u, 0x08804010u});
             const std::set<std::uint32_t> native{0x08804010u};
             tiny.input.native_targets = &native;
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const Piece &call = ir.blocks[0].pieces[2];
             require(call.kind == PieceKind::CallReturn && call.target == 0x08804008u, "call returns");
             require(call.text == "    ctx.pc = 0x08804010u;\n"
                                  "    rt.invoke_native_fast_path(0x08804010u, ctx);\n"
                                  "    if (ctx.pc == 0x08804008u) goto L_08804008;\n"
                                  "    return;\n",
                     "native call");
         }},
        {"a jal to a native target in another unit calls the native code", [] {
             TinyUnit tiny = branchy();
             const std::set<std::uint32_t> native{0x08808000u};
             tiny.input.native_targets = &native;
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const auto &call = ir.blocks[2].pieces[2];
             require(call.text == "    ctx.pc = 0x08808000u;\n"
                                  "    rt.invoke_native_fast_path(0x08808000u, ctx);\n"
                                  "    if (ctx.pc == 0x0880401Cu) goto L_0880401C;\n"
                                  "    return;\n",
                     "native call");
         }},
        {"the fast classic text swaps only mul.s", [] {
             TinyUnit tiny({0x46062082u, 0x00851020u, 0x03E00008u, 0x00000000u}, {0x08804000u});
             const std::string text = render_classic(build_unit_ir(tiny.input, tiny.memory), nullptr, true);
             require(text.find("    ctx.fpr[2] = ctx.fpr[4] * ctx.fpr[6];\n") != std::string::npos, "mul.s");
             require(text.find("isinf") == std::string::npos, "no infinity test");
             require(text.find("    if (!ctx.execute_signed_add(2u, 4u, 5u))") != std::string::npos, "add stays classic");
             require(text.find("@@") == std::string::npos, "no marks");
         }},
        {"mul.s and add carry their fast text", [] {
             // 08804000 mul.s f2,f4,f6 / add v0,a0,a1 / jr ra / (nop)
             TinyUnit tiny({0x46062082u, 0x00851020u, 0x03E00008u, 0x00000000u}, {0x08804000u});
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             const auto &p = ir.blocks[0].pieces;
             require(p[0].fast_text == "    ctx.fpr[2] = ctx.fpr[4] * ctx.fpr[6];\n", "mul.s");
             require(p[1].text == "    if (!ctx.execute_signed_add(2u, 4u, 5u)) { rt.arithmetic_overflow(0x08804004u, 0x00851020u); return; }\n",
                     "add, classic");
             require(p[1].fast_text.find("@@EXIT_STORE@@ rt.arithmetic_overflow(0x08804004u, 0x00851020u); return; }") !=
                         std::string::npos,
                     "add, fast");
         }},
        {"each line of the classic text has its owner", [] {
             TinyUnit tiny = branchy();
             std::vector<LineOwner> owners;
             const std::string text = render_classic(build_unit_ir(tiny.input, tiny.memory), &owners);
             require(owners.size() == static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')), "one per line");
             require(owners[25].piece == -1 && owners[26].piece == 0 && owners[26].pc == 0x08804000u, "addiu line");
         }},
    });
}
