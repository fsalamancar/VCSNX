// Lines 1313-1506 of PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp (f6e7d41, MIT: LICENSE.upstream).
#include "lowering.hpp"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <regex>
#include <string>
#include <string_view>

namespace vcsnx::codegen {

std::string lower_constant_gpr_writes(std::string text) {
    constexpr std::string_view needle = "ctx.set_gpr(";
    std::size_t search = 0u;
    while ((search = text.find(needle, search)) != std::string::npos) {
        const std::size_t open = search + needle.size() - 1u;
        std::size_t cursor = open + 1u;
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        const std::size_t index_begin = cursor;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor == index_begin) { search += needle.size(); continue; }
        const std::uint32_t index = static_cast<std::uint32_t>(
            std::strtoul(text.substr(index_begin, cursor - index_begin).c_str(), nullptr, 10));
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor >= text.size() || text[cursor] != ',') { search += needle.size(); continue; }
        const std::size_t expression_begin = cursor + 1u;

        int paren_depth = 1;
        bool in_string = false;
        bool in_char = false;
        bool escaped = false;
        std::size_t close = std::string::npos;
        for (cursor = expression_begin; cursor < text.size(); ++cursor) {
            const char ch = text[cursor];
            if (escaped) { escaped = false; continue; }
            if ((in_string || in_char) && ch == '\\') { escaped = true; continue; }
            if (!in_char && ch == '"') { in_string = !in_string; continue; }
            if (!in_string && ch == '\'') { in_char = !in_char; continue; }
            if (in_string || in_char) continue;
            if (ch == '(') ++paren_depth;
            else if (ch == ')' && --paren_depth == 0) { close = cursor; break; }
        }
        if (close == std::string::npos) { search += needle.size(); continue; }

        std::size_t first = expression_begin;
        std::size_t last = close;
        while (first < last && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
        while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1u]))) --last;
        const std::string expression = text.substr(first, last - first);
        std::string replacement;
        if (index == 0u) {
            replacement = "(void)(" + expression + ")";
        } else if (index < 32u) {
            replacement = "ctx.gpr[" + std::to_string(index) + "] = (" + expression + ")";
        } else {
            // Defensive fallback.  Automatic Allegrex decoding should never emit
            // an out-of-range architectural GPR, but preserve validation if it does.
            search = close + 1u;
            continue;
        }
        text.replace(search, close - search + 1u, replacement);
        search += replacement.size();
    }
    return text;
}



std::string lower_aot_memory_accesses(std::string text) {
    // Stage 45.6: the outer generated-unit wrapper creates one AotFastView and
    // compile-time direct chains pass it by reference across unit boundaries.
    // Lower ordinary aligned byte/half/word accesses to that shared view.
    static const std::regex access_pattern(
        R"(rt\.memory\(\)\.aot_(load|store)(8|16|32)\()" );
    return std::regex_replace(text, access_pattern, "aot_mem.aot_$1$2(");
}

std::string lower_constant_fpr_accesses(std::string text) {
    // All Allegrex FPR operands emitted by the decoder are architectural
    // constants in [0,31]. Avoid helper calls/bounds branches in enormous AOT
    // functions so MSVC can keep float lanes in registers across basic blocks.
    const std::regex read_pattern(R"(ctx\.fpr_bits\(([0-9]+)\))");
    std::smatch match;
    std::string lowered;
    lowered.reserve(text.size());
    std::string::const_iterator begin = text.cbegin();
    while (std::regex_search(begin, text.cend(), match, read_pattern)) {
        lowered.append(begin, match[0].first);
        const auto index = static_cast<std::uint32_t>(std::strtoul(match[1].str().c_str(), nullptr, 10));
        if (index < 32u)
            lowered += "std::bit_cast<std::uint32_t>(ctx.fpr[" + std::to_string(index) + "])";
        else
            lowered.append(match[0].first, match[0].second);
        begin = match[0].second;
    }
    lowered.append(begin, text.cend());
    text = std::move(lowered);

    constexpr std::string_view needle = "ctx.set_fpr_bits(";
    std::size_t search = 0u;
    while ((search = text.find(needle, search)) != std::string::npos) {
        std::size_t cursor = search + needle.size();
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        const std::size_t index_begin = cursor;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor == index_begin) { search += needle.size(); continue; }
        const auto index = static_cast<std::uint32_t>(
            std::strtoul(text.substr(index_begin, cursor - index_begin).c_str(), nullptr, 10));
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (index >= 32u || cursor >= text.size() || text[cursor] != ',') {
            search += needle.size(); continue;
        }
        const std::size_t expression_begin = cursor + 1u;
        int depth = 1;
        bool in_string = false, in_char = false, escaped = false;
        std::size_t close = std::string::npos;
        for (cursor = expression_begin; cursor < text.size(); ++cursor) {
            const char ch = text[cursor];
            if (escaped) { escaped = false; continue; }
            if ((in_string || in_char) && ch == '\\') { escaped = true; continue; }
            if (!in_char && ch == '"') { in_string = !in_string; continue; }
            if (!in_string && ch == '\'') { in_char = !in_char; continue; }
            if (in_string || in_char) continue;
            if (ch == '(') ++depth;
            else if (ch == ')' && --depth == 0) { close = cursor; break; }
        }
        if (close == std::string::npos) { search += needle.size(); continue; }
        std::size_t first = expression_begin, last = close;
        while (first < last && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
        while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1u]))) --last;
        const std::string expression = text.substr(first, last - first);
        const std::string replacement = "ctx.fpr[" + std::to_string(index) +
            "] = std::bit_cast<float>(" + expression + ")";
        text.replace(search, close - search + 1u, replacement);
        search += replacement.size();
    }
    return text;
}

// Stage 45.6: VFPU operands in automatic AOT are encoded literals. Convert the
// generic lane/prefix helpers into compile-time templates so row/column mapping,
// scalar-vs-control selection and 1..4-lane loops disappear before MSVC sees the
// giant translation units. Dynamic-size matrix helpers remain untouched.
std::string lower_constant_vfpu_accesses(std::string text) {
    const std::regex read_prefix(
        R"(ctx\.read_vfpu_vector_with_source_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u, ([01])u\);)" );
    text = std::regex_replace(text, read_prefix,
        "ctx.read_vfpu_vector_with_source_prefix_ct<$2u, $3u, $4u>($1);");

    const std::regex read_plain(
        R"(ctx\.read_vfpu_vector\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = std::regex_replace(text, read_plain,
        "ctx.read_vfpu_vector_ct<$2u, $3u>($1);");

    const std::regex write_prefix(
        R"(ctx\.write_vfpu_vector_with_destination_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = std::regex_replace(text, write_prefix,
        "ctx.write_vfpu_vector_with_destination_prefix_ct<$2u, $3u>($1);");

    const std::regex write_plain(
        R"(ctx\.write_vfpu_vector\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = std::regex_replace(text, write_plain,
        "ctx.write_vfpu_vector_ct<$2u, $3u>($1);");

    const std::regex source_prefix_plain(
        R"(ctx\.apply_vfpu_source_prefix\(([A-Za-z0-9_]+), ([1-4])u, ([01])u\);)" );
    text = std::regex_replace(text, source_prefix_plain,
        "ctx.apply_vfpu_source_prefix_ct<$2u, $3u>($1);");

    const std::regex fpu_to_word(
        R"(ctx\.fpu_float_to_word\(([^,\n]+), ([0-3])u\))" );
    text = std::regex_replace(text, fpu_to_word,
        "ctx.fpu_float_to_word_ct<$2u>($1)");

    const std::regex vcmp(
        R"(ctx\.execute_vfpu_vcmp\(([0-9]+)u, ([0-9]+)u, ([1-4])u, ([0-9]+)u\);)" );
    text = std::regex_replace(text, vcmp,
        "ctx.execute_vfpu_vcmp_ct<$1u, $2u, $3u, $4u>();");

    const std::regex vcmov(
        R"(ctx\.execute_vfpu_vcmov\(([0-9]+)u, ([0-9]+)u, ([1-4])u, ([0-7])u, (true|false)\);)" );
    text = std::regex_replace(text, vcmov,
        "ctx.execute_vfpu_vcmov_ct<$1u, $2u, $3u, $4u, $5>();");

    const std::regex vdot(
        R"(ctx\.execute_vfpu_vdot\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = std::regex_replace(text, vdot,
        "ctx.execute_vfpu_vdot_ct<$1u, $2u, $3u, $4u>();");

    const std::regex vscl(
        R"(ctx\.execute_vfpu_vscl\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = std::regex_replace(text, vscl,
        "ctx.execute_vfpu_vscl_ct<$1u, $2u, $3u, $4u>();");

    const std::regex scalar_read(R"(ctx\.vfpu_scalar_bits\(([0-9]+)u\))");
    text = std::regex_replace(text, scalar_read,
        "ctx.vfpu_scalar_bits_ct<$1u>()");

    // set_vfpu_scalar_bits second arguments in generated code stay on one line.
    const std::regex scalar_write(
        R"(ctx\.set_vfpu_scalar_bits\(([0-9]+)u, ([^;\n]+)\);)" );
    text = std::regex_replace(text, scalar_write,
        "ctx.set_vfpu_scalar_bits_ct<$1u>($2);");
    return text;
}

std::string lower_unit_text(std::string text) {
    text = lower_constant_gpr_writes(std::move(text));
    text = lower_constant_fpr_accesses(std::move(text));
    text = lower_aot_memory_accesses(std::move(text));
    return lower_constant_vfpu_accesses(std::move(text));
}

std::string lower_fast_vfpu_writes(std::string text) {
    static const std::regex vtfm_write(
        R"(ctx\.write_vfpu_vector_with_destination_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, vfpu_side\);)");
    return std::regex_replace(text, vtfm_write, "ctx.write_vfpu_vector_with_destination_prefix_ct<$2u, vfpu_side>($1);");
}

}  // namespace vcsnx::codegen
