#include "register_flow.hpp"

#include "psprecomp/common.hpp"

#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>

namespace vcsnx::codegen {
namespace {

struct Mention {
    std::size_t reg{};
    bool read{};
    bool write{};
    std::size_t at{};
};

bool identifier_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

bool starts_with_any(std::string_view name, std::initializer_list<std::string_view> prefixes) {
    for (const std::string_view prefix : prefixes)
        if (name.starts_with(prefix)) return true;
    return false;
}

// ctx members the translated code may use that hold no GPR, FPR, HI or LO.
bool other_state(std::string_view name) {
    return name == "fcr31" || name == "vfpu" || name == "vfpu_ctrl" || name == "fpu_condition" ||
           name == "set_fpu_condition" ||
           starts_with_any(name, {"read_vfpu", "write_vfpu", "apply_vfpu", "execute_vfpu", "eat_vfpu",
                                  "vfpu_scalar_bits", "set_vfpu_scalar_bits", "fpu_float_to_word"});
}

bool transfer(PieceKind kind) {
    return kind == PieceKind::Goto || kind == PieceKind::Exit || kind == PieceKind::TailCall ||
           kind == PieceKind::CallReturn || kind == PieceKind::Dispatch;
}

bool calls(PieceKind kind) { return kind == PieceKind::TailCall || kind == PieceKind::CallReturn; }

[[noreturn]] void fail(const Piece &piece, const std::string &why) {
    throw psprecomp::Error("register flow at " + psprecomp::hex32(piece.pc) + ": " + why);
}

bool parse_index(std::string_view text, std::size_t &i, std::uint32_t &value) {
    const std::size_t start = i;
    value = 0u;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
        value = value * 10u + static_cast<std::uint32_t>(text[i] - '0');
        ++i;
    }
    return i > start;
}

// After "ctx.<field>" ends at `i`: assigned ("="), updated ("+=", "<<=", "++"...) or only read.
void access_kind(std::string_view text, std::size_t i, bool &read, bool &write) {
    while (i < text.size() && text[i] == ' ') ++i;
    read = true;
    write = false;
    const auto at = [&](std::size_t k) { return i + k < text.size() ? text[i + k] : '\0'; };
    if ((at(0) == '+' && at(1) == '+') || (at(0) == '-' && at(1) == '-')) {
        write = true;
    } else if (at(0) == '=' && at(1) != '=') {
        read = false;
        write = true;
    } else if (at(1) == '=' && at(0) != '\0' && std::string_view("+-*/%&|^").find(at(0)) != std::string_view::npos) {
        write = true;
    } else if (at(2) == '=' && ((at(0) == '<' && at(1) == '<') || (at(0) == '>' && at(1) == '>'))) {
        write = true;
    }
}

std::vector<Mention> scan(const Piece &piece, std::string_view text) {
    std::vector<Mention> out;
    for (std::size_t at = text.find("ctx"); at != std::string_view::npos; at = text.find("ctx", at + 3u)) {
        if (at > 0u && identifier_char(text[at - 1u])) continue;
        const std::size_t after = at + 3u;
        if (after < text.size() && identifier_char(text[after])) continue;
        if (at > 0u && text[at - 1u] == '&' && (at < 2u || text[at - 2u] != '&')) fail(piece, "the address of ctx is taken");
        if (after >= text.size() || text[after] != '.') {
            if (!calls(piece.kind)) fail(piece, "ctx is passed whole");
            continue;
        }
        std::size_t i = after + 1u;
        const std::size_t name_start = i;
        while (i < text.size() && identifier_char(text[i])) ++i;
        const std::string_view name = text.substr(name_start, i - name_start);
        std::uint32_t index = 0u;
        bool read = false, write = false;
        if (name == "gpr" || name == "fpr") {
            if (i >= text.size() || text[i] != '[') fail(piece, "ctx." + std::string(name) + " without an index");
            ++i;
            if (!parse_index(text, i, index) || i >= text.size() || text[i] != ']' || index >= 32u)
                fail(piece, "ctx." + std::string(name) + " without a constant index");
            ++i;
            access_kind(text, i, read, write);
            if (name == "gpr" && index == 0u) continue;
            out.push_back({name == "gpr" ? index : kFprBase + index, read, write, at});
        } else if (name == "hi" || name == "lo") {
            access_kind(text, i, read, write);
            out.push_back({name == "hi" ? kHi : kLo, read, write, at});
        } else if (name == "set_gpr" || name == "set_fpr_bits" || name == "fpr_bits") {
            if (i >= text.size() || text[i] != '(') fail(piece, "ctx." + std::string(name) + " without arguments");
            ++i;
            if (!parse_index(text, i, index) || index >= 32u) fail(piece, "ctx." + std::string(name) + " without a constant index");
            if (name == "set_gpr") {
                if (index != 0u) out.push_back({index, false, true, at});
            } else if (name == "set_fpr_bits") {
                out.push_back({kFprBase + index, false, true, at});
            } else {
                out.push_back({kFprBase + index, true, false, at});
            }
        } else if (name == "execute_signed_add" || name == "execute_signed_sub") {
            // (destination u, source_a u, source_b u)
            std::uint32_t d = 0u, a = 0u, b = 0u;
            ++i;
            if (!parse_index(text, i, d) || text.substr(i, 3u) != "u, ") fail(piece, "execute_signed_*");
            i += 3u;
            if (!parse_index(text, i, a) || text.substr(i, 3u) != "u, ") fail(piece, "execute_signed_*");
            i += 3u;
            if (!parse_index(text, i, b)) fail(piece, "execute_signed_*");
            if (a != 0u) out.push_back({a, true, false, at});
            if (b != 0u) out.push_back({b, true, false, at});
            if (d != 0u) out.push_back({d, false, true, at});
        } else if (name == "pc") {
            if (!transfer(piece.kind)) fail(piece, "ctx.pc outside a transfer piece");
        } else if (!other_state(name)) {
            fail(piece, "unknown ctx member ctx." + std::string(name));
        }
    }
    return out;
}

void check_runtime_calls(const Piece &piece, std::string_view text) {
    if (piece.kind != PieceKind::Code && piece.kind != PieceKind::Scaffold) return;
    for (std::size_t at = text.find("rt."); at != std::string_view::npos; at = text.find("rt.", at + 3u)) {
        if (at > 0u && identifier_char(text[at - 1u])) continue;
        const std::string_view rest = text.substr(at + 3u);
        if (!rest.starts_with("memory()") && !rest.starts_with("unsupported(") && !rest.starts_with("arithmetic_overflow("))
            fail(piece, "a Runtime call the analysis does not know");
    }
}

bool single_statement(std::string_view text) {
    std::size_t semicolons = 0u, newlines = 0u;
    for (const char c : text) {
        semicolons += c == ';' ? 1u : 0u;
        newlines += c == '\n' ? 1u : 0u;
    }
    return semicolons == 1u && newlines == 1u && text.ends_with(";\n") && text.starts_with("    ctx.");
}

std::vector<std::uint32_t> gotos_in(std::string_view text) {
    std::vector<std::uint32_t> out;
    for (std::size_t at = text.find("goto L_"); at != std::string_view::npos; at = text.find("goto L_", at + 7u)) {
        const std::string_view digits = text.substr(at + 7u, 8u);
        if (digits.size() != 8u) continue;
        std::uint32_t value = 0u;
        bool hex = true;
        for (const char c : digits) {
            const int v = std::isdigit(static_cast<unsigned char>(c)) != 0 ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (v < 0) {
                hex = false;
                break;
            }
            value = value * 16u + static_cast<std::uint32_t>(v);
        }
        if (hex) out.push_back(value);
    }
    return out;
}

bool merge(RegSet &into, const RegSet &from) {
    const RegSet before = into;
    into |= from;
    return into != before;
}

}  // namespace

PieceFlow piece_flow(const Piece &piece) {
    const std::string &text = piece.kind == PieceKind::Code && !piece.fast_text.empty() ? piece.fast_text : piece.text;
    check_runtime_calls(piece, text);
    const std::vector<Mention> mentions = scan(piece, text);
    PieceFlow flow;
    const bool simple = piece.kind == PieceKind::Code && !piece.conditional && single_statement(text) &&
                        !mentions.empty() && mentions.front().at == 4u && mentions.front().write && !mentions.front().read;
    for (const Mention &mention : mentions) {
        if (mention.read) flow.uses.set(mention.reg);
        if (mention.write) flow.writes.set(mention.reg);
    }
    if (simple) flow.kills.set(mentions.front().reg);
    if (piece.kind == PieceKind::Code || piece.kind == PieceKind::Scaffold) {
        flow.gotos = gotos_in(text);
        flow.exits = text.find("return;") != std::string::npos;
    }
    if (piece.kind == PieceKind::Scaffold && (flow.writes.any() || flow.exits)) fail(piece, "a scaffold piece writes or returns");
    if (piece.kind == PieceKind::Code && flow.exits && flow.writes.any() && text.find("@@EXIT_STORE@@") == std::string::npos)
        fail(piece, "a piece writes registers and returns");
    return flow;
}

UnitFlow analyze_unit(const UnitIr &unit) {
    const std::size_t n = unit.blocks.size();
    std::map<std::uint32_t, std::size_t> index_of;
    for (std::size_t b = 0; b < n; ++b) index_of[unit.blocks[b].label] = b;
    const auto block_of = [&](std::uint32_t label, const Piece &piece) {
        const auto found = index_of.find(label);
        if (found == index_of.end()) fail(piece, "a jump to " + label_name(label) + ", which is not in the unit");
        return found->second;
    };

    std::vector<std::vector<PieceFlow>> flows(n);
    std::vector<std::size_t> ends(n);   // pieces that can run: up to the first unconditional transfer
    for (std::size_t b = 0; b < n; ++b) {
        const auto &pieces = unit.blocks[b].pieces;
        ends[b] = pieces.size();
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            flows[b].push_back(piece_flow(pieces[i]));
            for (const std::uint32_t target : flows[b].back().gotos) (void)block_of(target, pieces[i]);
            if (pieces[i].kind == PieceKind::Goto || pieces[i].kind == PieceKind::CallReturn)
                (void)block_of(pieces[i].target, pieces[i]);
            if (ends[b] == pieces.size() && transfer(pieces[i].kind) && !pieces[i].conditional) ends[b] = i + 1u;
        }
    }

    UnitFlow result;
    // Dirty, forward. A dispatcher or a call coming back enters a label with nothing dirty.
    std::vector<RegSet> dirty_in(n);
    result.dirty_before.assign(n, {});
    for (std::size_t b = 0; b < n; ++b) result.dirty_before[b].assign(unit.blocks[b].pieces.size(), RegSet{});
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t b = 0; b < n; ++b) {
            const auto &pieces = unit.blocks[b].pieces;
            RegSet dirty = dirty_in[b];
            for (std::size_t i = 0; i < ends[b]; ++i) {
                result.dirty_before[b][i] = dirty;
                const Piece &piece = pieces[i];
                if (piece.kind == PieceKind::Code || piece.kind == PieceKind::Scaffold) {
                    dirty |= flows[b][i].writes;
                    for (const std::uint32_t target : flows[b][i].gotos) changed |= merge(dirty_in[index_of[target]], dirty);
                } else if (piece.kind == PieceKind::Goto && !piece.call) {
                    changed |= merge(dirty_in[index_of[piece.target]], dirty);
                }
                // Exit, TailCall, CallReturn, Dispatch and a same-unit call: written back here (the callee then starts
                // clean); a path that goes on keeps `dirty`.
            }
        }
    }

    // Live, backward. Every write-back reads what it writes back: those locals must hold the real values.
    std::vector<RegSet> live_in(n);
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t b = n; b-- > 0;) {
            const auto &pieces = unit.blocks[b].pieces;
            RegSet live;
            for (std::size_t i = ends[b]; i-- > 0;) {
                const Piece &piece = pieces[i];
                const PieceFlow &flow = flows[b][i];
                const RegSet &stored = result.dirty_before[b][i];
                RegSet before;
                switch (piece.kind) {
                case PieceKind::Code:
                case PieceKind::Scaffold:
                    before = flow.uses | (live & ~flow.kills);
                    for (const std::uint32_t target : flow.gotos) before |= live_in[index_of[target]];
                    if (flow.exits) before |= stored;
                    break;
                case PieceKind::Goto:
                    if (piece.call)  // written back here; the callee's live-in is read from ctx at the call
                        before = piece.conditional ? (live | stored) : stored;
                    else
                        before = piece.conditional ? (live | live_in[index_of[piece.target]]) : live_in[index_of[piece.target]];
                    break;
                case PieceKind::Exit:
                case PieceKind::TailCall:
                case PieceKind::CallReturn:
                case PieceKind::Dispatch:
                    before = piece.conditional ? (live | stored) : stored;
                    break;
                }
                live = before;
            }
            if (live != live_in[b]) {
                live_in[b] = live;
                changed = true;
            }
        }
    }
    for (std::size_t b = 0; b < n; ++b) result.live_in[unit.blocks[b].label] = live_in[b];
    return result;
}

}  // namespace vcsnx::codegen
