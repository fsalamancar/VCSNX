// PSPRecomp's generate_auto() (profiles/vcs/tools/vcs_codegen_main.cpp lines 1508-1710, f6e7d41, MIT:
// LICENSE.upstream). Changes are marked VCSNX.
#include "auto_generate.hpp"

#include "instruction_text.hpp"
#include "lowering.hpp"
#include "patches.hpp"
#include "register_flow.hpp"
#include "render_classic.hpp"
#include "render_fast.hpp"
#include "unit_ir.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/program_analysis.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace vcsnx::codegen {
namespace {

bool write_text_if_changed(const std::filesystem::path &path, const std::string &text) {
    if (std::ifstream existing(path, std::ios::binary); existing) {
        const std::string old((std::istreambuf_iterator<char>(existing)), std::istreambuf_iterator<char>());
        if (old == text) return false;
    }
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) throw psprecomp::Error("Cannot create generated file: " + path.string());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    std::filesystem::rename(temporary, path);
    return true;
}

struct Unit {
    std::uint32_t bucket{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entries;
};

std::string unit_suffix(std::uint32_t bucket) {
    std::ostringstream suffix;
    suffix << std::setfill('0') << std::setw(4) << bucket;
    return suffix.str();
}

void write_import_wrappers(std::ostream &out, const std::vector<psprecomp::PspImport> &imports) {
    for (std::size_t i = 0; i < imports.size(); ++i) {
        out << "static void import_" << i << "(Runtime &rt, AllegrexContext &ctx) {\n"
            << "    const RuntimeExecutionContextToken caller_context = capture_runtime_execution_context();\n"
            << "    const std::uint32_t import_pc = ctx.pc;\n"
            << "    const std::uint32_t return_address = ctx.gpr[31];\n"
            << "    rt.invoke_import_cached(" << i << "u, \"" << cpp_escape(imports[i].library) << "\", "
            << psprecomp::hex32(imports[i].nid) << "u, ctx);\n"
            << "    if (!rt.stopped() && runtime_execution_context_matches(caller_context) &&\n"
            << "        ctx.pc == import_pc) ctx.pc = return_address;\n"
            << "}\n\n";
    }
}

// psprecomp, or psprecomp::<inner_namespace> for the Mac comparison build's second corpus.
std::string namespace_open(const Options &options) {
    return options.inner_namespace.empty() ? "namespace psprecomp {\n"
                                           : "namespace psprecomp {\nnamespace " + options.inner_namespace + " {\n";
}

std::string namespace_close(const Options &options) {
    return options.inner_namespace.empty()
               ? "} // namespace psprecomp\n"
               : "} // namespace " + options.inner_namespace + "\n} // namespace psprecomp\n";
}

// One generated_unit_XXXX.cpp: includes, the unit's function after the text passes, its registration. With
// options.line_map, `owners` gets the owner of every line of the file.
std::string unit_file(const UnitInput &input, const psprecomp::GuestMemory &memory, std::uint32_t bucket,
                      const Options &options, std::size_t &registered_entries, std::vector<LineOwner> &owners) {
    const std::vector<Patch> none;
    const std::vector<Patch> &patches = options.patches ? upstream_patches() : none;
    UnitIr ir = build_unit_ir(input, memory);
    apply_patches(ir, bucket, patches);

    std::ostringstream head;
    head << "#include \"psprecomp/runtime.hpp\"\n#include \"generated_units.hpp\"\n"
         << patch_lines(bucket, PatchOp::Include, patches)
         << "#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <limits>\n\n" << namespace_open(options)
         << patch_lines(bucket, PatchOp::Prelude, patches);
    std::vector<LineOwner> unit_owners;
    const std::string classic =
        render_classic(ir, options.line_map ? &unit_owners : nullptr, options.mode == Mode::Fast);
    std::string lowered;
    if (options.mode == Mode::Classic) {
        lowered = lower_unit_text(classic);
    } else if (options.mode == Mode::Fast) {
        lowered = lower_fast_vfpu_writes(lower_unit_text(classic));
    } else {
        const UnitFlow flow = analyze_unit(ir);
        const FastText fast = render_fast(ir, flow);
        lowered = finish_fast_text(lower_unit_text(fast.text), fast);
    }
    std::ostringstream tail;
    tail << "void register_generated_unit_" << bucket << "(Runtime &runtime) {\n";
    tail << "    runtime.register_generated_unit(" << bucket << "u, " << psprecomp::hex32(input.address) << "u, "
         << input.unit_span_bytes << "u, &" << input.name << ", &" << generated_unit_cpp_entry_name(bucket) << ");\n";
    for (const auto label : input.entry_labels) {
        tail << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &" << input.name << ", \""
             << input.name << "\");\n";
        ++registered_entries;
    }
    tail << "}\n" << namespace_close(options);

    if (options.line_map && options.mode != Mode::Locals) {
        const auto lines = [](const std::string &text) {
            return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
        };
        if (lines(classic) != lines(lowered)) throw psprecomp::Error(input.name + ": the text passes changed the line count");
        owners.assign(lines(head.str()), LineOwner{});
        owners.insert(owners.end(), unit_owners.begin(), unit_owners.end());
        owners.insert(owners.end(), lines(tail.str()), LineOwner{});
    }
    return head.str() + lowered + tail.str();
}

void write_line_map(const std::filesystem::path &path, const std::vector<LineOwner> &owners) {
    std::string text;
    char line[48];
    for (const LineOwner &owner : owners) {
        if (owner.piece < 0) {
            text += "-\n";
            continue;
        }
        std::snprintf(line, sizeof(line), "%08X %d %08X\n", owner.block, owner.piece, owner.pc);
        text += line;
    }
    (void)write_text_if_changed(path, text);
}

}  // namespace

int generate_auto(const std::filesystem::path &elf_path, const std::filesystem::path &output_dir, const Options &options) {
    const std::uint32_t load_base = kLoadBase;
    const std::uint32_t unit_span_bytes = kUnitSpanBytes;
    const auto elf = psprecomp::Elf32Image::from_file(elf_path);
    psprecomp::GuestMemory memory;
    (void)elf.load_and_relocate(memory, load_base);
    std::vector<psprecomp::PspImport> imports;
    if (const auto module = elf.find_module_info(memory, load_base)) imports = elf.scan_imports(memory, *module);
    std::set<std::uint32_t> import_stubs;
    for (const auto &import : imports) import_stubs.insert(import.stub_address);
    const auto program = psprecomp::analyze_program(elf, memory, load_base);
    if (program.executable_ranges.empty()) throw psprecomp::Error("ELF has no executable ranges");

    std::filesystem::create_directories(output_dir);
    const std::uint32_t executable_base = program.executable_ranges.front().start;

    std::set<std::uint32_t> global_entries = program.covered_entry_labels;
    for (const auto &[seed, source] : program.seeds) {
        (void)source;
        if (program.covered_labels.contains(seed)) global_entries.insert(seed);
    }
    for (const auto pc : program.covered_labels) {
        const std::uint32_t bucket_start = executable_base + ((pc - executable_base) / unit_span_bytes) * unit_span_bytes;
        if (pc == bucket_start || !program.covered_labels.contains(pc - 4u)) global_entries.insert(pc);
    }

    std::map<std::uint32_t, Unit> units_by_bucket;
    for (const auto pc : program.covered_labels) {
        const std::uint32_t bucket = (pc - executable_base) / unit_span_bytes;
        auto &unit = units_by_bucket[bucket];
        unit.bucket = bucket;
        unit.instructions.insert(pc);
    }
    for (const auto entry : global_entries) {
        const std::uint32_t bucket = (entry - executable_base) / unit_span_bytes;
        auto it = units_by_bucket.find(bucket);
        if (it != units_by_bucket.end() && it->second.instructions.contains(entry)) it->second.entries.insert(entry);
    }

    std::vector<Unit> units;
    units.reserve(units_by_bucket.size());
    for (auto &[bucket, unit] : units_by_bucket) {
        (void)bucket;
        if (!unit.entries.empty()) units.push_back(std::move(unit));
    }

    std::map<std::uint32_t, std::uint16_t> direct_entry_ids;
    for (const auto &unit : units) {
        std::uint16_t id = 1u;
        for (const auto label : unit.entries) direct_entry_ids[label] = id++;
    }

    const auto units_header_path = output_dir / "generated_units.hpp";
    std::ostringstream units_header;
    units_header << "#pragma once\n\n#include <cstdint>\n#include \"psprecomp/guest_memory.hpp\"\n\nnamespace psprecomp {\n"
                    "class Runtime;\nstruct AllegrexContext;\n";
    if (!options.inner_namespace.empty()) units_header << "namespace " << options.inner_namespace << " {\n";
    for (const auto &unit : units) {
        units_header << "void " << generated_unit_cpp_name(unit.bucket) << "(Runtime &, AllegrexContext &);\n";
        units_header << "void " << generated_unit_cpp_entry_name(unit.bucket)
                     << "(Runtime &, AllegrexContext &, std::uint16_t, GuestMemory::AotFastView &);\n";
    }
    units_header << namespace_close(options);
    (void)write_text_if_changed(units_header_path, units_header.str());

    // VCSNX: a fixed call into a unit that was not generated takes the generic chain (spec §2.2).
    std::set<std::uint32_t> generated_units;
    for (const auto &unit : units) generated_units.insert(unit.bucket);
    // VCSNX: guest functions with native code in vendor/vcs-recomp/profiles/vcs/host/vcs_native_fast_paths.cpp.
    // 0x088B1554 CCollision::ProcessLineSphere is the original generator's; the rest are VCSNX's (2026-10-17).
    const std::set<std::uint32_t> native_targets{
        0x088B1554u,
        0x088B1B74u,  // Collision_IntersectLineTriangle
        0x088B18ECu,  // CCollision::ProcessLineTriangle
        0x08A9061Cu,  // Collision_GetTriangleVertices
        0x088B086Cu,  // CMatrix * CVector
        0x08A3CA6Cu,  // operator*_CMatrix_CVector, a byte-identical copy
        0x088B1A34u,  // CCollision::ProcessVerticalLineTriangle
        0x088B426Cu,  // CCollision::ProcessVerticalLine
        0x088B1820u,  // CCollision::TransformLineAndTestBox
        0x088B3CECu,  // CCollision::ProcessLineOfSight
        0x0895A760u,  // WorldStream_RenderMesh
    };

    std::set<std::filesystem::path> expected_cpp;
    std::size_t rewritten_units = 0u;
    std::size_t registered_entries = 0u;
    for (const auto &unit : units) {
        const std::string suffix_text = unit_suffix(unit.bucket);
        const auto path = output_dir / ("generated_unit_" + suffix_text + ".cpp");
        expected_cpp.insert(path.filename());
        const UnitInput input{
            "recomp_unit_" + suffix_text, executable_base + unit.bucket * unit_span_bytes, unit.instructions,
            unit.entries, executable_base, unit_span_bytes, &direct_entry_ids, &import_stubs, &generated_units,
            &native_targets};
        // VCSNX: one progress line per unit instead of the original's per-pass timing.
        const auto start = std::chrono::steady_clock::now();
        std::vector<LineOwner> owners;
        rewritten_units +=
            write_text_if_changed(path, unit_file(input, memory, unit.bucket, options, registered_entries, owners)) ? 1u : 0u;
        if (options.line_map) write_line_map(output_dir / ("generated_unit_" + suffix_text + ".lines"), owners);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        std::cerr << "[vcsnx_codegen] unit " << suffix_text << " " << ms << " ms\n" << std::flush;
    }

    const auto registry_path = output_dir / "generated_registry.cpp";
    expected_cpp.insert(registry_path.filename());
    std::ostringstream registry;
    registry << "#include \"psprecomp/runtime.hpp\"\n#include <cstdint>\n\n" << namespace_open(options);
    for (const auto &unit : units) registry << "void register_generated_unit_" << unit.bucket << "(Runtime &runtime);\n";
    registry << "\n";
    write_import_wrappers(registry, imports);
    registry << "void register_generated_functions(Runtime &runtime) {\n";
    for (const auto &unit : units) registry << "    register_generated_unit_" << unit.bucket << "(runtime);\n";
    for (std::size_t i = 0; i < imports.size(); ++i) {
        registry << "    runtime.register_function(" << psprecomp::hex32(imports[i].stub_address)
                 << "u, &import_" << i << ", \"" << cpp_escape(imports[i].library)
                 << "::" << psprecomp::hex32(imports[i].nid) << "\");\n";
    }
    registry << "}\n" << namespace_close(options);
    const bool registry_rewritten = write_text_if_changed(registry_path, registry.str());

    if (!options.inner_namespace.empty()) {
        const auto table_path = output_dir / "generated_unit_table.cpp";
        expected_cpp.insert(table_path.filename());
        std::ostringstream table;
        table << "#include \"psprecomp/runtime.hpp\"\n#include \"generated_units.hpp\"\n#include <cstdint>\n\n"
              << namespace_open(options)
              << "// The unit the dispatcher would run for `pc`, or null (platform/switch/codegen_compare_hook.cpp).\n"
              << "Runtime::RecompiledFunction unit_function_for_pc(std::uint32_t pc) noexcept {\n"
              << "    const std::uint32_t address = pc & 0x1FFFFFFFu;\n"
              << "    if (address < " << psprecomp::hex32(executable_base) << "u) return nullptr;\n"
              << "    switch ((address - " << psprecomp::hex32(executable_base) << "u) / " << unit_span_bytes << "u) {\n";
        for (const auto &unit : units)
            table << "    case " << unit.bucket << "u: return &" << generated_unit_cpp_name(unit.bucket) << ";\n";
        table << "    default: return nullptr;\n    }\n}\n" << namespace_close(options);
        (void)write_text_if_changed(table_path, table.str());
    }

    for (const auto &entry : std::filesystem::directory_iterator(output_dir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp" ||
            !entry.path().filename().string().starts_with("generated_")) continue;
        if (!expected_cpp.contains(entry.path().filename())) std::filesystem::remove(entry.path());
    }

    std::ostringstream report;
    report << "{\n"
           << "  \"mode\": \"automatic_global_cfg\",\n"
           << "  \"emission\": \"single_copy_basic_blocks\",\n"
           << "  \"partitioning\": \"fixed_executable_address_span\",\n"
           << "  \"discovered_function_seeds\": " << program.seeds.size() << ",\n"
           << "  \"unique_emitted_instructions\": " << program.covered_labels.size() << ",\n"
           << "  \"unique_registered_block_entries\": " << registered_entries << ",\n"
           << "  \"translation_units\": " << units.size() << ",\n"
           << "  \"rewritten_translation_units\": " << rewritten_units << ",\n"
           << "  \"registry_rewritten\": " << (registry_rewritten ? "true" : "false") << ",\n"
           << "  \"import_wrappers\": " << imports.size() << ",\n"
           << "  \"unit_span_bytes\": " << unit_span_bytes << "\n"
           << "}\n";
    write_text_if_changed(output_dir / "auto_codegen_report.json", report.str());

    std::cout << "Automatic global codegen completed\n"
              << "  function seeds:    " << program.seeds.size() << "\n"
              << "  emitted code PCs:  " << program.covered_labels.size() << "\n"
              << "  registered blocks: " << registered_entries << "\n"
              << "  source units:      " << units.size() << "\n"
              << "  rewritten units:   " << rewritten_units << "\n"
              << "  import wrappers:   " << imports.size() << "\n"
              << "  output:            " << output_dir.string() << "\n";
    return 0;
}

}  // namespace vcsnx::codegen
