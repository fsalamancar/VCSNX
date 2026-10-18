#include "vcs_native_fast_paths.hpp"

#include "native_check.hpp"
#include "vcs_collision_fast_paths.hpp"
#include "vcs_collision_natives.hpp"
#include "vcs_collision_line_of_sight.hpp"
#include "vcs_collision_vertical_line.hpp"
#include "vcs_fast_paths.hpp"
#include "vcs_world_renderer.hpp"
#include "psprecomp/common.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace vcs {
namespace {
constexpr std::uint32_t kCollisionFastPath = 0x088B1554u;
constexpr std::uint32_t kVfpuFastPath = 0x088B1780u;

bool truthy(const char *text) {
    return text != nullptr && *text != '\0' && std::strcmp(text, "0") != 0;
}

std::uint64_t validation_limit(const char *name) {
    const char *text = std::getenv(name);
    if (text == nullptr || *text == '\0') return 0u;
    char *end = nullptr;
    const unsigned long long value = std::strtoull(text, &end, 0);
    return end != text && *end == '\0' ? static_cast<std::uint64_t>(value) : 0u;
}

void collision_fast_path(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    static const bool enabled = [] {
        if (truthy(std::getenv("PSPRECOMP_NO_FAST_088B1554"))) return false;
        if (truthy(std::getenv("PSPRECOMP_VALIDATE_FAST_088B1554"))) return true;
        // This leaf has already matched the generated AOT reference across
        // real gameplay validation runs. Keep it on in production; the NO_
        // switch remains available for an immediate A/B or compatibility bisect.
        return true;
    }();

    if (!enabled) {
        if (!runtime.invoke_isolated_aot(kCollisionFastPath, ctx))
            throw psprecomp::Error("Missing AOT reference for VCS native fast path 0x088B1554");
        return;
    }

    static const std::uint64_t limit = validation_limit("PSPRECOMP_VALIDATE_FAST_088B1554");
    static std::uint64_t count = 0u;
    if (count < limit) {
        const psprecomp::AllegrexContext input = ctx;
        const std::uint32_t point = input.gpr[6];
        const std::uint32_t mindist = input.gpr[7];
        std::uint8_t point_before[32]{};
        for (std::uint32_t i = 0; i < 32u; ++i)
            point_before[i] = runtime.memory().aot_load8(point + i);
        const std::uint32_t mindist_before = runtime.memory().aot_load32(mindist);

        constexpr std::uint32_t validation_return = 0xFFFFFFFFu;
        psprecomp::AllegrexContext reference = input;
        reference.gpr[31] = validation_return;
        if (!runtime.invoke_isolated_aot(kCollisionFastPath, reference))
            throw psprecomp::Error("Missing AOT reference for VCS native fast path 0x088B1554");
        if (reference.pc != validation_return)
            throw psprecomp::Error("VCS native reference 0x088B1554 escaped validation return sentinel");
        reference.gpr[31] = input.gpr[31];
        reference.pc = input.gpr[31];

        std::uint8_t point_expected[32]{};
        for (std::uint32_t i = 0; i < 32u; ++i)
            point_expected[i] = runtime.memory().aot_load8(point + i);
        const std::uint32_t mindist_expected = runtime.memory().aot_load32(mindist);

        for (std::uint32_t i = 0; i < 32u; ++i)
            runtime.memory().aot_store8(point + i, point_before[i]);
        runtime.memory().aot_store32(mindist, mindist_before);
        ctx = input;
        psprecomp::vcs_fast_088B1554(runtime, ctx);
        ctx.gpr[0] = 0u;

        bool memory_matches = runtime.memory().aot_load32(mindist) == mindist_expected;
        for (std::uint32_t i = 0; i < 32u && memory_matches; ++i)
            memory_matches = runtime.memory().aot_load8(point + i) == point_expected[i];
        const bool abi_matches = ctx.pc == reference.pc && ctx.gpr[2] == reference.gpr[2] &&
            ctx.gpr[29] == reference.gpr[29] && ctx.gpr[31] == reference.gpr[31];
        if (!memory_matches || !abi_matches) {
            std::ostringstream message;
            message << "VCS native fast path 0x088B1554 diverged at validation call " << count
                    << " reference_v0=" << psprecomp::hex32(reference.gpr[2])
                    << " fast_v0=" << psprecomp::hex32(ctx.gpr[2])
                    << " reference_dist=" << psprecomp::hex32(mindist_expected)
                    << " fast_dist=" << psprecomp::hex32(runtime.memory().aot_load32(mindist));
            throw psprecomp::Error(message.str());
        }
        ++count;
        if (count == limit)
            std::cerr << "[fast-validate] 0x088B1554 matched " << count << " consecutive real calls\n";
        return;
    }

    psprecomp::vcs_fast_088B1554(runtime, ctx);
}

void vfpu_fast_path(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    static const std::uint64_t limit = validation_limit("PSPRECOMP_VALIDATE_FAST_088B1780");
    static std::uint64_t count = 0u;
    if (count < limit) {
        psprecomp::AllegrexContext reference = ctx;
        if (!runtime.invoke_isolated_aot(kVfpuFastPath, reference))
            throw psprecomp::Error("Missing AOT reference for VCS native fast path 0x088B1780");
        psprecomp::collision_native::test_line_box_088B1780(runtime, ctx);
        ctx.gpr[0] = 0u;
        if (std::memcmp(&reference, &ctx, sizeof(psprecomp::AllegrexContext)) != 0) {
            std::ostringstream message;
            message << "VCS native fast path 0x088B1780 diverged at validation call " << count
                    << " reference_pc=" << psprecomp::hex32(reference.pc)
                    << " fast_pc=" << psprecomp::hex32(ctx.pc)
                    << " reference_v0=" << psprecomp::hex32(reference.gpr[2])
                    << " fast_v0=" << psprecomp::hex32(ctx.gpr[2]);
            throw psprecomp::Error(message.str());
        }
        ++count;
        if (count == limit)
            std::cerr << "[fast-validate] 0x088B1780 matched " << count << " consecutive real calls\n";
        return;
    }
    // VCSNX (2026-10-17): the native lowering; the original generator's copy remains its fallback.
    psprecomp::collision_native::test_line_box_088B1780(runtime, ctx);
}

// VCSNX (2026-10-17): native game functions from the per-function profile (local/notes/perf/task_plan_native.md).
// The generator sends a jal to each of them here (tools/vcsnx_codegen/auto_generate.cpp native_targets).
// PSPRECOMP_VALIDATE_NATIVE=N runs the first N calls of each one through the generated original too, from the same
// state, and stops the game on any difference (platform/switch/native_check.hpp, VFPU included);
// PSPRECOMP_NO_NATIVE=1 leaves them out, so the generated code runs.
struct NativeFunction {
    std::uint32_t address;
    const char *name;
    psprecomp::Runtime::NativeFastPath native;
};

constexpr std::array kNativeFunctions{
    NativeFunction{0x088B1B74u, "Collision_IntersectLineTriangle",
                   &psprecomp::collision_native::intersect_line_triangle_088B1B74},
    NativeFunction{0x08A9061Cu, "Collision_GetTriangleVertices",
                   &psprecomp::collision_native::get_triangle_vertices_08A9061C},
    NativeFunction{0x088B18ECu, "CCollision::ProcessLineTriangle",
                   &psprecomp::collision_native::process_line_triangle_088B18EC},
    NativeFunction{0x088B086Cu, "CMatrix*CVector", &psprecomp::collision_native::matrix_times_vector_at<0x088B086Cu>},
    NativeFunction{0x08A3CA6Cu, "operator*_CMatrix_CVector",
                   &psprecomp::collision_native::matrix_times_vector_at<0x08A3CA6Cu>},
    NativeFunction{0x088B1A34u, "CCollision::ProcessVerticalLineTriangle",
                   &psprecomp::collision_native::process_vertical_line_triangle_088B1A34},
    NativeFunction{0x088B426Cu, "CCollision::ProcessVerticalLine",
                   &psprecomp::collision_native::process_vertical_line_088B426C},
    NativeFunction{0x088B1820u, "CCollision::TransformLineAndTestBox",
                   &psprecomp::collision_native::transform_line_and_test_box_088B1820},
    NativeFunction{0x088B3CECu, "CCollision::ProcessLineOfSight",
                   &psprecomp::collision_native::process_line_of_sight_088B3CEC},
};

// A native reached while another one is being validated runs its generated code instead: the reference is then the
// generated code all the way down, and the RAM copies below belong to the outer check.
bool g_validating_native = false;

// Time in each version over the validated calls, which alternate which one runs first (warm caches).
struct NativeTiming {
    std::uint64_t generated_ns{};
    std::uint64_t native_ns{};
};
std::array<NativeTiming, kNativeFunctions.size()> g_native_timing{};

template <typename Body>
std::uint64_t elapsed_ns(Body &&body) {
    const auto start = std::chrono::steady_clock::now();
    body();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

void validate_native(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx, const NativeFunction &entry,
                     NativeTiming &timing, std::uint64_t call, std::uint64_t limit) {
    static std::vector<std::uint8_t> before, first_ram;
    auto &memory = runtime.memory();
    const psprecomp::AllegrexContext input = ctx;
    memory.save_ram(before);

    constexpr std::uint32_t validation_return = 0xFFFFFFFFu;
    psprecomp::AllegrexContext reference = input, native = input;
    reference.gpr[31] = validation_return;
    const auto run_reference = [&] {
        timing.generated_ns += elapsed_ns([&] {
            psprecomp::collision_native::run_generated_until(runtime, reference, entry.address, validation_return);
        });
        reference.gpr[31] = input.gpr[31];
        reference.pc = input.gpr[31];
    };
    const auto run_native = [&] {
        timing.native_ns += elapsed_ns([&] { entry.native(runtime, native); });
        native.gpr[0] = 0u;
    };
    const bool native_first = (call & 1u) != 0u;
    if (native_first) run_native(); else run_reference();
    memory.save_ram(first_ram);
    memory.restore_ram(before);
    if (native_first) run_reference(); else run_native();

    const auto second_ram = memory.ram_contents();
    const std::string difference =
        native_first ? vcsnx::native_difference(reference, native, second_ram, first_ram, input.gpr[29], true)
                     : vcsnx::native_difference(reference, native, first_ram, second_ram, input.gpr[29], true);
    if (!difference.empty()) {
        std::ostringstream message;
        message << "Native " << entry.name << " (" << psprecomp::hex32(entry.address)
                << ") differs from the generated code at validation call " << call << ": " << difference;
        throw psprecomp::Error(message.str());
    }
    ctx = native;  // the RAM holds the second run's result, the same as the first's
    if (call + 1u == limit) {
        std::cerr << "[native-validate] " << entry.name << " matched " << limit << " consecutive real calls; "
                  << timing.generated_ns / limit << " ns generated, " << timing.native_ns / limit
                  << " ns native per call\n";
    }
}

template <std::size_t Index>
void checked_native(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    static const std::uint64_t limit = validation_limit("PSPRECOMP_VALIDATE_NATIVE");
    static std::uint64_t count = 0u;
    if (g_validating_native) {
        psprecomp::collision_native::run_generated(runtime, ctx, kNativeFunctions[Index].address);
        return;
    }
    if (count < limit) {
        g_validating_native = true;
        validate_native(runtime, ctx, kNativeFunctions[Index], g_native_timing[Index], count, limit);
        g_validating_native = false;
        ++count;
        return;
    }
    kNativeFunctions[Index].native(runtime, ctx);
}

// VCSNX_NATIVE_WORLD_COMPARE=N checks N calls of the native WorldStream_RenderMesh, one in every
// VCSNX_NATIVE_WORLD_COMPARE_EVERY (default 16), against the generated original as validate_native does, and stops
// the game on the first difference. A mesh with a strip the original software-clips differs by design (the native
// draws it whole) and is only counted. v1 is left out: RenderMesh returns a bool in v0, and v1 is whatever its
// callees left there. Each compare restores all of RAM but no host-side state (kernel objects, other threads), so a
// long run can stall the game: on the bench route (2026-10-17) 1000 compares ran clean, then the game stalled.
struct WorldCompare {
    std::uint64_t calls{};
    std::uint64_t compared{};
    std::uint64_t skipped_crossing{};
    NativeTiming timing{};
};
WorldCompare g_world_compare;

void log_world_compare(const WorldCompare &w) {
    const std::uint64_t attempts = w.compared + w.skipped_crossing;
    std::cerr << "[native-world] compared=" << w.compared << " equal=" << w.compared
              << " skipped_crossing=" << w.skipped_crossing << "; " << w.timing.generated_ns / attempts
              << " ns generated, " << w.timing.native_ns / attempts << " ns native per call\n";
}

void compare_world_mesh(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx, std::uint64_t limit) {
    static std::vector<std::uint8_t> before, first_ram;
    auto &w = g_world_compare;
    auto &memory = runtime.memory();
    const psprecomp::AllegrexContext input = ctx;
    memory.save_ram(before);

    constexpr std::uint32_t validation_return = 0xFFFFFFFFu;
    psprecomp::AllegrexContext reference = input, native = input;
    reference.gpr[31] = validation_return;
    const auto run_reference = [&] {
        w.timing.generated_ns += elapsed_ns([&] {
            psprecomp::collision_native::run_generated_until(runtime, reference, psprecomp::world_native::kRenderMesh,
                                                             validation_return);
        });
        reference.gpr[31] = input.gpr[31];
        reference.pc = input.gpr[31];
    };
    const auto run_native = [&] {
        w.timing.native_ns += elapsed_ns([&] { psprecomp::world_native::render_mesh_0895A760(runtime, native); });
        native.gpr[0] = 0u;
    };
    const bool native_first = ((w.compared + w.skipped_crossing) & 1u) != 0u;
    if (native_first) run_native(); else run_reference();
    memory.save_ram(first_ram);
    memory.restore_ram(before);
    if (native_first) run_reference(); else run_native();

    if (psprecomp::world_native::g_last_crossing != 0u) {
        ++w.skipped_crossing;
        if (native_first) memory.restore_ram(first_ram);  // the native's list stays
    } else {
        native.gpr[3] = reference.gpr[3];
        const auto second_ram = memory.ram_contents();
        const std::string difference =
            native_first ? vcsnx::native_difference(reference, native, second_ram, first_ram, input.gpr[29], true)
                         : vcsnx::native_difference(reference, native, first_ram, second_ram, input.gpr[29], true);
        if (!difference.empty()) {
            std::ostringstream message;
            message << "Native WorldStream_RenderMesh differs from the generated code at compare " << w.compared
                    << " (mesh block " << psprecomp::hex32(input.gpr[5]) << ", mode " << (input.gpr[6] & 0xFFu)
                    << "; native: " << psprecomp::world_native::g_last_strips << " strips, "
                    << psprecomp::world_native::g_last_tested << " box-tested): " << difference;
            message << "; VFPU differences (index input reference native):";
            for (std::size_t i = 0; i < input.vfpu.size(); ++i) {
                const auto in = std::bit_cast<std::uint32_t>(input.vfpu[i]);
                const auto x = std::bit_cast<std::uint32_t>(reference.vfpu[i]);
                const auto y = std::bit_cast<std::uint32_t>(native.vfpu[i]);
                if (x != y) message << ' ' << i << ':' << psprecomp::hex32(in) << '/' << psprecomp::hex32(x) << '/' << psprecomp::hex32(y);
            }
            throw psprecomp::Error(message.str());
        }
        ++w.compared;
    }
    ctx = native;
    const std::uint64_t attempts = w.compared + w.skipped_crossing;
    if (attempts % 1000u == 0u || attempts == limit) log_world_compare(w);
}

void world_mesh_native(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    static const std::uint64_t limit = validation_limit("VCSNX_NATIVE_WORLD_COMPARE");
    static const std::uint64_t every = [] {
        const std::uint64_t value = validation_limit("VCSNX_NATIVE_WORLD_COMPARE_EVERY");
        return value == 0u ? 16u : value;
    }();
    auto &w = g_world_compare;
    if (w.compared + w.skipped_crossing < limit && w.calls++ % every == 0u) {
        compare_world_mesh(runtime, ctx, limit);
        return;
    }
    psprecomp::world_native::render_mesh_0895A760(runtime, ctx);
}

template <std::size_t... Index>
void install_natives(psprecomp::Runtime &runtime, std::index_sequence<Index...>) {
    (runtime.register_native_fast_path(kNativeFunctions[Index].address, &checked_native<Index>), ...);
}
} // namespace

void install_native_fast_paths(psprecomp::Runtime &runtime) {
    runtime.register_native_fast_path(kCollisionFastPath, &collision_fast_path);
    runtime.register_native_fast_path(kVfpuFastPath, &vfpu_fast_path);
    if (truthy(std::getenv("PSPRECOMP_NO_NATIVE"))) return;
    install_natives(runtime, std::make_index_sequence<kNativeFunctions.size()>{});
    runtime.register_native_fast_path(psprecomp::world_native::kRenderMesh, &world_mesh_native);
}

} // namespace vcs
