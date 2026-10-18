#include "render_classic.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <sstream>

namespace vcsnx::codegen {
namespace {

// The original generator's dense-dispatch bound. 16 KiB units need at most 4096 slots.
constexpr std::uint64_t kMaximumDenseSlots = 8192u;

std::uint32_t dense_base(const UnitIr &unit) { return *unit.entry_labels.begin(); }
std::uint32_t dense_span(const UnitIr &unit) { return *unit.entry_labels.rbegin() - dense_base(unit) + 4u; }

void note_lines(std::vector<LineOwner> *owners, const std::string &text, const LineOwner &owner) {
    if (owners == nullptr) return;
    owners->insert(owners->end(), static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')), owner);
}

}  // namespace

std::map<std::uint32_t, std::uint32_t> entry_ids(const UnitIr &unit) {
    std::map<std::uint32_t, std::uint32_t> ids;
    std::uint32_t next = 1u;
    for (const auto label : unit.entry_labels) ids[label] = next++;
    return ids;
}

std::string entry_head(const UnitIr &unit) {
    if (unit.entry_labels.empty() || static_cast<std::uint64_t>(dense_span(unit)) / 4u > kMaximumDenseSlots)
        throw psprecomp::Error(unit.name + ": its entries do not fit the dense dispatcher");
    const std::uint32_t base = dense_base(unit);
    const std::uint32_t span = dense_span(unit);
    const auto ids = entry_ids(unit);
    std::ostringstream body;
    body << "static const std::uint16_t kEntryIds_" << unit.name << "[" << (span / 4u) << "] = {";
    for (std::uint32_t offset = 0u; offset < span; offset += 4u) {
        const auto found = ids.find(base + offset);
        if ((offset / 4u) % 32u == 0u) body << "\n   ";
        body << ' ' << (found != ids.end() ? found->second : 0u) << ',';
    }
    body << "\n};\n";
    body << "void " << unit.name
         << "_entry(Runtime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, GuestMemory::AotFastView &aot_mem) {\n"
         << "    std::uint32_t jump_target = 0u;\n"
         << "    std::uint32_t local_transfers = 0u;\n"
         << "    std::uint32_t local_pc = ctx.pc;\n"
         << "    std::uint32_t entry_id = direct_entry_id;\n";
    return body.str();
}

std::string dispatch_open(const UnitIr &unit) {
    std::ostringstream body;
    body << "LOCAL_DISPATCH:\n"
         << "    {\n"
         << "    if (entry_id == 0u) {\n"
         << "        const std::uint32_t entry_delta = local_pc - " << psprecomp::hex32(dense_base(unit)) << "u;\n"
         << "        entry_id = (entry_delta < " << dense_span(unit) << "u && (entry_delta & 3u) == 0u) ? kEntryIds_"
         << unit.name << "[entry_delta >> 2u] : 0u;\n"
         << "    }\n"
         << "    switch (entry_id) {\n";
    return body.str();
}

std::string dispatch_close() {
    return "    default:\n"
           "        if (local_transfers == 0u) rt.unsupported(ctx.pc, 0u, \"invalid internal function entry\");\n"
           "        else ctx.pc = local_pc;\n"
           "        return;\n"
           "    }\n"
           "    }\n";
}

std::string unit_wrapper(const UnitIr &unit) {
    return "void " + unit.name + "(Runtime &rt, AllegrexContext &ctx) {\n"
           "    auto aot_mem = rt.memory().aot_fast_view();\n"
           "    " + unit.name + "_entry(rt, ctx, 0u, aot_mem);\n}\n\n";
}

std::string render_classic(const UnitIr &unit, std::vector<LineOwner> *owners, bool fast_mul) {
    std::string text = entry_head(unit) + dispatch_open(unit);
    for (const auto &[label, id] : entry_ids(unit))
        text += "    case " + std::to_string(id) + "u: goto " + label_name(label) + ";\n";
    text += dispatch_close();
    note_lines(owners, text, {});
    for (const Block &block : unit.blocks) {
        const std::string label_line = label_name(block.label) + ":\n";
        text += label_line;
        note_lines(owners, label_line, {});
        for (std::size_t i = 0; i < block.pieces.size(); ++i) {
            const Piece &piece = block.pieces[i];
            // mul.s's fast text keeps the registers in ctx; add / sub's fast text needs render_fast()'s locals.
            const bool fast = fast_mul && !piece.fast_text.empty() && piece.fast_text.find("@@") == std::string::npos;
            const std::string &body = fast ? piece.fast_text : piece.text;
            text += body;
            note_lines(owners, body, LineOwner{block.label, static_cast<int>(i), piece.pc});
        }
    }
    const std::string tail = "}\n\n" + unit_wrapper(unit);
    text += tail;
    note_lines(owners, tail, {});
    return text;
}

}  // namespace vcsnx::codegen
