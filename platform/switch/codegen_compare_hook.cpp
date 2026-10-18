// VCSNX_CODEGEN_COMPARE=1 in vcsnx_compare (cmake/vcsnx_compare.cmake): before some outer dispatches, run the classic
// unit and the fast one (psprecomp::fast, vcsnx_codegen --fast --namespace fast) from the same state and log the first
// difference (2026-10-15, fps stage 3). The game then goes on as if neither had run. Chained calls run inside each
// copy; the starvation boundary is off during the two runs, so no PSP thread switches inside them. VRAM is neither
// restored nor compared: the GE worker writes it at the same time.
#include "codegen_compare.hpp"

#include "trace_clock.hpp"

#include "psprecomp/runtime.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

namespace psprecomp::fast {
Runtime::RecompiledFunction unit_function_for_pc(std::uint32_t pc) noexcept;   // generated_unit_table.cpp
}

namespace vcsnx {
namespace {

struct CompareState {
    CompareSampler sampler{20u, 20u};
    std::uint64_t same{};
    std::uint64_t different{};
    std::uint64_t skipped{};
    long long last_report_ms{};
    std::vector<std::uint8_t> ram0, ram_classic;
};

CompareState &state() {
    static CompareState compare;
    return compare;
}

std::string run_unit(psprecomp::Runtime::RecompiledFunction unit, psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    try {
        unit(rt, ctx);
    } catch (const std::exception &error) {
        return error.what();
    }
    return {};
}

void compare_dispatch(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t pc, std::int32_t) {
    CompareState &s = state();
    const long long now = trace_ms();
    if (now - s.last_report_ms >= 5000) {
        s.last_report_ms = now;
        std::fprintf(stderr, "[codegen-compare] same=%llu different=%llu skipped=%llu distinct=%zu\n",
                     static_cast<unsigned long long>(s.same), static_cast<unsigned long long>(s.different),
                     static_cast<unsigned long long>(s.skipped), s.sampler.distinct_pcs());
    }
    if (!s.sampler.take(pc, now)) return;
    const auto classic = rt.generated_unit_for(pc);
    const auto fast = psprecomp::fast::unit_function_for_pc(pc);
    if (classic == nullptr || fast == nullptr) {
        ++s.skipped;
        return;
    }
    auto &memory = rt.memory();
    const psprecomp::AllegrexContext ctx0 = ctx;
    const psprecomp::Runtime::ChainState chain0 = rt.chain_state();
    memory.save_ram(s.ram0);
    const std::uint64_t starvation = psprecomp::g_runtime_starvation_interval_fast;
    psprecomp::g_runtime_starvation_interval_fast = 0u;

    const std::string classic_error = run_unit(classic, rt, ctx);
    const psprecomp::AllegrexContext ctx_classic = ctx;
    memory.save_ram(s.ram_classic);
    ctx = ctx0;
    rt.restore_chain_state(chain0);
    memory.restore_ram(s.ram0);

    const std::string fast_error = run_unit(fast, rt, ctx);
    const std::string difference =
        classic_error != fast_error
            ? "exception classic=\"" + classic_error + "\" fast=\"" + fast_error + "\""
            : first_difference(ctx_classic, ctx, s.ram_classic, memory.ram_contents(), {}, {});
    ctx = ctx0;
    rt.restore_chain_state(chain0);
    memory.restore_ram(s.ram0);
    psprecomp::g_runtime_starvation_interval_fast = starvation;

    if (difference.empty()) {
        ++s.same;
    } else if (++s.different <= 50u) {
        std::fprintf(stderr, "[codegen-compare] DIFF pc=0x%08X %s\n", pc, difference.c_str());
    }
}

}  // namespace

void install_codegen_compare() {
    const char *setting = std::getenv("VCSNX_CODEGEN_COMPARE");
    if (setting == nullptr || std::string_view(setting) != "1") return;
    psprecomp::set_runtime_pre_dispatch_hook(&compare_dispatch);
    std::fprintf(stderr, "[codegen-compare] on: 20 per pc, 20 a second\n");
}

}  // namespace vcsnx
