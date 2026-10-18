#include "render_fast.hpp"

#include "render_classic.hpp"

#include "psprecomp/common.hpp"

#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace vcsnx::codegen {
namespace {

constexpr std::string_view kExitStore = "@@EXIT_STORE@@";

std::string mark(FastText &fast, bool store, const RegSet &regs) {
    if (regs.none()) return {};
    fast.marks.emplace_back(store, regs);
    return "@@SYNC" + std::to_string(fast.marks.size() - 1u) + "@@";
}

std::string own_line(const std::string &text) { return text.empty() ? std::string() : "    " + text + "\n"; }

std::string locals() {
    std::string text = "    [[maybe_unused]] const std::uint32_t g0 = 0u;\n    std::uint32_t";
    for (int i = 1; i < 32; ++i) text += (i == 1 ? " g" : ", g") + std::to_string(i) + " = 0u";
    text += ";\n    float";
    for (int i = 0; i < 32; ++i) text += (i == 0 ? " f" : ", f") + std::to_string(i) + " = 0.0f";
    text += ";\n    std::uint32_t hi_reg = 0u, lo_reg = 0u;\n";
    return text;
}

std::string local_name(std::size_t reg) {
    if (reg < kFprBase) return "g" + std::to_string(reg);
    if (reg < kHi) return "f" + std::to_string(reg - kFprBase);
    return reg == kHi ? "hi_reg" : "lo_reg";
}

std::string field_name(std::size_t reg) {
    if (reg < kFprBase) return "ctx.gpr[" + std::to_string(reg) + "]";
    if (reg < kHi) return "ctx.fpr[" + std::to_string(reg - kFprBase) + "]";
    return reg == kHi ? "ctx.hi" : "ctx.lo";
}

std::string moves(const std::pair<bool, RegSet> &mark) {
    std::string out;
    for (std::size_t reg = 1u; reg < mark.second.size(); ++reg) {
        if (!mark.second.test(reg)) continue;
        out += mark.first ? field_name(reg) + " = " + local_name(reg) + "; " : local_name(reg) + " = " + field_name(reg) + "; ";
    }
    return out;
}

bool identifier_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

}  // namespace

FastText render_fast(const UnitIr &unit, const UnitFlow &flow) {
    FastText fast;
    std::string text = entry_head(unit) + locals() + dispatch_open(unit);
    for (const auto &[label, id] : entry_ids(unit))
        text += "    case " + std::to_string(id) + "u: " + mark(fast, false, flow.live_in.at(label)) + " goto " +
                label_name(label) + ";\n";
    text += dispatch_close();
    for (std::size_t b = 0; b < unit.blocks.size(); ++b) {
        const Block &block = unit.blocks[b];
        text += label_name(block.label) + ":\n";
        for (std::size_t i = 0; i < block.pieces.size(); ++i) {
            const Piece &piece = block.pieces[i];
            const RegSet &dirty = flow.dirty_before[b][i];
            switch (piece.kind) {
            case PieceKind::Code: {
                std::string body = piece.fast_text.empty() ? piece.text : piece.fast_text;
                const auto token = body.find(kExitStore);
                if (token != std::string::npos) body.replace(token, kExitStore.size(), mark(fast, true, dirty));
                else if (body.find("return;") != std::string::npos) body = own_line(mark(fast, true, dirty)) + body;
                text += body;
                break;
            }
            case PieceKind::Scaffold:
                text += piece.text;
                break;
            case PieceKind::Goto:
                if (piece.call)  // a jal into this unit: the callee starts clean, with its own registers loaded
                    text += own_line(mark(fast, true, dirty)) + "    { " + mark(fast, false, flow.live_in.at(piece.target)) +
                            " goto " + label_name(piece.target) + "; }\n";
                else
                    text += piece.text;
                break;
            case PieceKind::Exit:
            case PieceKind::TailCall:
            case PieceKind::Dispatch:
                text += own_line(mark(fast, true, dirty)) + piece.text;
                break;
            case PieceKind::CallReturn: {
                std::string body = piece.text;
                const std::string jump = "goto " + label_name(piece.target) + ";";
                const auto at = body.find(jump);
                if (at == std::string::npos || body.find(jump, at + 1u) != std::string::npos)
                    throw psprecomp::Error(unit.name + ": a call piece without exactly one return jump");
                body.replace(at, jump.size(), "{ " + mark(fast, false, flow.live_in.at(piece.target)) + " " + jump + " }");
                text += own_line(mark(fast, true, dirty)) + body;
                break;
            }
            }
        }
    }
    text += "}\n\n" + unit_wrapper(unit);
    fast.text = std::move(text);
    return fast;
}

std::string finish_fast_text(const std::string &lowered, const FastText &fast) {
    std::string out;
    out.reserve(lowered.size());
    std::size_t i = 0;
    while (i < lowered.size()) {
        const bool boundary = i == 0u || !identifier_char(lowered[i - 1u]);
        if (boundary && (lowered.compare(i, 8u, "ctx.gpr[") == 0 || lowered.compare(i, 8u, "ctx.fpr[") == 0)) {
            std::size_t j = i + 8u;
            std::uint32_t index = 0u;
            while (j < lowered.size() && std::isdigit(static_cast<unsigned char>(lowered[j])) != 0)
                index = index * 10u + static_cast<std::uint32_t>(lowered[j++] - '0');
            if (j == i + 8u || j >= lowered.size() || lowered[j] != ']')
                throw psprecomp::Error("fast text: a register without a constant index");
            out += lowered[i + 4u] == 'g' ? 'g' : 'f';
            out += std::to_string(index);
            i = j + 1u;
            continue;
        }
        if (boundary && (lowered.compare(i, 6u, "ctx.hi") == 0 || lowered.compare(i, 6u, "ctx.lo") == 0) &&
            (i + 6u >= lowered.size() || !identifier_char(lowered[i + 6u]))) {
            out += lowered[i + 4u] == 'h' ? "hi_reg" : "lo_reg";
            i += 6u;
            continue;
        }
        if (lowered.compare(i, 6u, "@@SYNC") == 0) {
            std::size_t j = i + 6u;
            std::size_t n = 0u;
            while (j < lowered.size() && std::isdigit(static_cast<unsigned char>(lowered[j])) != 0)
                n = n * 10u + static_cast<std::size_t>(lowered[j++] - '0');
            if (lowered.compare(j, 2u, "@@") != 0 || n >= fast.marks.size()) throw psprecomp::Error("fast text: a bad mark");
            out += moves(fast.marks[n]);
            i = j + 2u;
            continue;
        }
        out += lowered[i++];
    }
    for (const char *form : {"ctx.set_gpr(", "ctx.fpr_bits(", "ctx.set_fpr_bits(", "ctx.execute_signed_", "@@"})
        if (out.find(form) != std::string::npos) throw psprecomp::Error(std::string("fast text still holds ") + form);
    return out;
}

}  // namespace vcsnx::codegen
