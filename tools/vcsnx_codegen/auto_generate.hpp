#pragma once
// The automatic corpus from the player's EBOOT (2026-10-15, fps stage 3): units, generated_units.hpp, the registry
// and the report, as PSPRecomp's generate_auto() writes them (f6e7d41, MIT: LICENSE.upstream).

#include <cstdint>
#include <filesystem>
#include <string>

namespace vcsnx::codegen {

inline constexpr std::uint32_t kLoadBase = 0x08804000u;
inline constexpr std::uint32_t kUnitSpanBytes = 16384u;

// Classic: the published corpus. Fast: the same code shape without mul.s's infinity test and with vtfm's write
// inlined. Locals: the PSP registers in locals (render_fast.hpp); measured slower on the Mac bench (2026-10-15),
// kept for per-function experiments.
enum class Mode { Classic, Fast, Locals };

struct Options {
    Mode mode{Mode::Classic};
    bool patches{true};     // upstream's hand edits (patches.hpp); --no-patches only to extract them again
    bool line_map{false};   // --line-map: generated_unit_XXXX.lines for tools/extract_codegen_patches.py
    std::string inner_namespace;  // --namespace <ns>: psprecomp::<ns> and generated_unit_table.cpp (vcsnx_compare)
};

// Writes the corpus into `output_dir`; returns the process exit status. Throws psprecomp::Error on a bad EBOOT.
int generate_auto(const std::filesystem::path &elf_path, const std::filesystem::path &output_dir, const Options &options);

}  // namespace vcsnx::codegen
