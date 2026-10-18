#pragma once
// VCSNX (2026-10-17): native WorldStream_RenderMesh (0x0895A760), plan
// docs/superpowers/plans/2026-10-17-native-world-mesh.md. Writes at the game's display-list cursor the words
// platform/switch/world_mesh.cpp computes; strips the game software-clipped are drawn whole (the GPU clips).
// On by default; VCSNX_NATIVE_WORLD=0 runs the generated body, as a pending VFPU prefix does.

#include "vcs_collision_vertical_line.hpp"
#include "world_mesh.hpp"

#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace psprecomp::world_native {

constexpr std::uint32_t kRenderMesh = 0x0895A760u;
constexpr std::uint32_t kCursor = 0x08BC7370u, kBaseCache = 0x08BC7384u, kViewportZ = 0x08BC7380u;
constexpr std::uint32_t kDefaultAmbient = 0x08BB408Cu, kTslope = 0x08BB3E3Cu, kClipThreshold = 0x08BB3E38u;
constexpr std::uint32_t kTimecycle = 0x08BAC1D0u, kListHeap = 0x08BC7230u, kAllocate = 0x08ABE57Cu;
constexpr std::uint32_t kMemcpy = 0x089645DCu;

template <typename View>
struct ViewReader final : vcsnx::world::GuestReader {
    const View &memory;
    explicit ViewReader(const View &m) : memory(m) {}
    std::uint8_t u8(std::uint32_t a) const override { return memory.aot_load8(a); }
    std::uint16_t u16(std::uint32_t a) const override { return memory.aot_load16(a); }
    std::uint32_t u32(std::uint32_t a) const override { return memory.aot_load32(a); }
};

template <typename View>
struct CursorEmitter final : vcsnx::world::Emitter {
    Runtime &rt;
    AllegrexContext &ctx;
    const View &memory;
    std::uint32_t cursor;
    CursorEmitter(Runtime &r, AllegrexContext &c, const View &m, std::uint32_t at)
        : rt(r), ctx(c), memory(m), cursor(at) {}
    void word(std::uint32_t value) override {
        memory.aot_store32(cursor, value);
        cursor += 4u;
    }
    // The original builds the list at the cursor, without advancing it, takes a block from the game's allocator, keeps
    // it at entry+4 and copies the list there with the game's memcpy, which goes through VFPU registers. The same calls
    // run here, so RAM and the VFPU state end the same; only ra is put back.
    std::uint32_t texture_list(std::uint32_t entry, std::uint32_t raster) override {
        const auto words = vcsnx::world::texture_list_words(memory.aot_load8(raster), memory.aot_load8(raster + 1u),
                                                            memory.aot_load32(raster + 4u));
        const auto bytes = static_cast<std::uint32_t>(words.size() * 4u);
        for (std::uint32_t i = 0; i < bytes; i += 4u) memory.aot_store32(cursor + i, words[i / 4u]);
        const std::uint32_t ra = ctx.gpr[31];
        ctx.gpr[4] = kListHeap;
        ctx.gpr[5] = bytes;
        collision_native::call_generated(rt, ctx, kAllocate);
        const std::uint32_t list = ctx.gpr[2];
        memory.aot_store32(entry + 4u, list);
        ctx.gpr[4] = list;
        ctx.gpr[5] = cursor;
        ctx.gpr[6] = bytes;
        collision_native::call_generated(rt, ctx, kMemcpy);
        ctx.gpr[31] = ra;
        return list;
    }
};

// The last native call, for the compare mode: strips the original would have software-clipped (those meshes are
// skipped), strips in the block and strips whose box was tested.
inline std::uint32_t g_last_crossing = 0u;
inline std::uint32_t g_last_strips = 0u;
inline std::uint32_t g_last_tested = 0u;

[[nodiscard]] inline float f32(std::uint32_t bits) noexcept { return std::bit_cast<float>(bits); }

[[nodiscard]] inline bool native_world_enabled() {
    static const bool enabled = [] {
        const char *v = std::getenv("VCSNX_NATIVE_WORLD");
        const bool on = v == nullptr || std::strcmp(v, "0") != 0;
        std::cerr << "[native-world] WorldStream_RenderMesh runs " << (on ? "native" : "generated")
                  << " (VCSNX_NATIVE_WORLD)\n";
        return on;
    }();
    return enabled;
}

// The original loads each strip's four halves into the VFPU (scalars 12 and 44, then vh2f into 13); replaying the
// loads leaves the same VFPU state.
inline void replay_strip_loads(const vcsnx::world::Strip &s, void *context) {
    auto &ctx = *static_cast<AllegrexContext *>(context);
    ctx.set_vfpu_scalar_bits_ct<12u>(s.scale_u_half | (static_cast<std::uint32_t>(s.scale_v_half) << 16u));
    ctx.set_vfpu_scalar_bits_ct<44u>(s.lod_half | (static_cast<std::uint32_t>(s.distance_half) << 16u));
    ctx.execute_vfpu_vh2f(13u, 12u, 2u);
}

// The strip box test, with the generated code's own VFPU operations (0x0895AFEC..0x0895B164), so the decision and
// the VFPU state it leaves are the original's. The box (s16 at header +0xC..+0x16, /32768) is tested against the rows
// of M500 (52-55), where a far corner above any plane culls the strip, then of M400 (48-51), where the strip is
// inside only if the near corner is below all four. Register 31 holds the planes' comparison values.
template <typename View>
struct ClassifyContext {
    AllegrexContext &ctx;
    const View &memory;
};

// vi2f with scale 2^-31, as the generator lowers it.
template <std::uint32_t Register, std::uint32_t Lanes>
inline void vi2f_31(AllegrexContext &ctx) {
    float source[4]{}, result[4]{};
    ctx.read_vfpu_vector_ct<Register, Lanes>(source);
    ctx.apply_vfpu_source_prefix_ct<Lanes, 0u>(source);
    const float scale = std::ldexp(1.0f, -31);
    for (std::uint32_t i = 0; i < Lanes; ++i)
        result[i] = static_cast<float>(static_cast<std::int32_t>(std::bit_cast<std::uint32_t>(source[i]))) * scale;
    ctx.write_vfpu_vector_with_destination_prefix_ct<Register, Lanes>(result);
}

template <std::uint32_t Plane>
[[nodiscard]] inline bool far_corner_above(AllegrexContext &ctx) {
    ctx.execute_vfpu_vcmp_ct<Plane, 31u, 3u, 6u>();
    ctx.execute_vfpu_vcmov_ct<1u, 108u, 1u, 0u, true>();
    ctx.execute_vfpu_vcmov_ct<1u, 12u, 1u, 0u, false>();
    ctx.execute_vfpu_vcmov_ct<33u, 13u, 1u, 1u, true>();
    ctx.execute_vfpu_vcmov_ct<33u, 44u, 1u, 1u, false>();
    ctx.execute_vfpu_vcmov_ct<65u, 45u, 1u, 2u, true>();
    ctx.execute_vfpu_vcmov_ct<65u, 76u, 1u, 2u, false>();
    ctx.execute_vfpu_vhdp(34u, 1u, Plane, 4u);
    ctx.execute_vfpu_vcmp_ct<34u, 31u, 1u, 7u>();
    return (ctx.vfpu_ctrl[3] & 1u) != 0u;
}

template <std::uint32_t Plane>
[[nodiscard]] inline bool near_corner_below(AllegrexContext &ctx) {
    ctx.execute_vfpu_vcmp_ct<Plane, 31u, 3u, 6u>();
    ctx.execute_vfpu_vcmov_ct<0u, 12u, 1u, 0u, true>();
    ctx.execute_vfpu_vcmov_ct<0u, 108u, 1u, 0u, false>();
    ctx.execute_vfpu_vcmov_ct<32u, 44u, 1u, 1u, true>();
    ctx.execute_vfpu_vcmov_ct<32u, 13u, 1u, 1u, false>();
    ctx.execute_vfpu_vcmov_ct<64u, 76u, 1u, 2u, true>();
    ctx.execute_vfpu_vcmov_ct<64u, 45u, 1u, 2u, false>();
    ctx.execute_vfpu_vhdp(2u, 0u, Plane, 4u);
    ctx.execute_vfpu_vcmp_ct<2u, 31u, 1u, 2u>();
    return (ctx.vfpu_ctrl[3] & 1u) != 0u;
}

template <typename View>
inline vcsnx::world::BoxClass classify_box(const vcsnx::world::Strip &s, void *context) {
    auto &c = *static_cast<ClassifyContext<View> *>(context);
    AllegrexContext &ctx = c.ctx;
    ++g_last_tested;
    ctx.set_vfpu_scalar_bits_ct<13u>(c.memory.aot_load32(s.header + 12u));
    ctx.set_vfpu_scalar_bits_ct<45u>(c.memory.aot_load32(s.header + 16u));
    ctx.set_vfpu_scalar_bits_ct<14u>(c.memory.aot_load32(s.header + 20u));
    ctx.execute_vfpu_vx2i(12u, 13u, 2u, 3u);
    ctx.execute_vfpu_vx2i(13u, 14u, 1u, 3u);
    vi2f_31<12u, 4u>(ctx);
    vi2f_31<13u, 2u>(ctx);
    if (far_corner_above<52u>(ctx) || far_corner_above<53u>(ctx) || far_corner_above<54u>(ctx) ||
        far_corner_above<55u>(ctx))
        return vcsnx::world::BoxClass::Culled;
    if (near_corner_below<48u>(ctx) && near_corner_below<49u>(ctx) && near_corner_below<50u>(ctx) &&
        near_corner_below<51u>(ctx))
        return vcsnx::world::BoxClass::Inside;
    return vcsnx::world::BoxClass::Crossing;
}

inline void render_mesh_0895A760(Runtime &rt, AllegrexContext &ctx) {
    g_last_crossing = g_last_strips = g_last_tested = 0u;
    if (!native_world_enabled() || !collision_native::vfpu_prefixes_clear(ctx))
        return collision_native::run_generated(rt, ctx, kRenderMesh);
    const auto memory = rt.memory().aot_fast_view();
    const ViewReader reader(memory);
    const std::uint32_t ws = ctx.gpr[4], block = ctx.gpr[5];
    const auto strips = vcsnx::world::parse_block(reader, block);
    if (!strips) return collision_native::run_generated(rt, ctx, kRenderMesh);
    vcsnx::world::MeshParams p{};
    p.world_stream = ws;
    p.mode = ctx.gpr[6] & 0xFFu;
    p.tslope_factor = f32(memory.aot_load32(kTslope));
    p.clip_threshold = f32(memory.aot_load32(kClipThreshold));
    p.default_ambient = memory.aot_load32(kDefaultAmbient);
    p.timecycle_ambient = f32(memory.aot_load32(memory.aot_load32(kTimecycle) + 0x2B80u));
    p.viewport_z = f32(memory.aot_load32(kViewportZ));
    p.z_bias = f32(memory.aot_load32(ws + 0x5BCu));
    p.uv_anim_u = f32(memory.aot_load32(ws + 0x5C4u));
    p.uv_anim_v = f32(memory.aot_load32(ws + 0x5C8u));
    p.base_cache = memory.aot_load32(kBaseCache);
    ClassifyContext<decltype(memory)> classify_context{ctx, memory};
    p.classify = &classify_box<decltype(memory)>;
    p.classify_context = &classify_context;
    p.begin_strip = &replay_strip_loads;
    p.begin_strip_context = &ctx;
    const std::uint32_t vertex_base = block + 8u + static_cast<std::uint32_t>(strips->size()) * 24u;
    CursorEmitter emitter(rt, ctx, memory, memory.aot_load32(kCursor));
    const auto r = vcsnx::world::emit_mesh(reader, p, *strips, vertex_base, emitter);
    memory.aot_store32(kCursor, emitter.cursor);
    memory.aot_store32(kBaseCache, r.base_cache);
    if (r.bias_flag_written) memory.aot_store8(ws + 0x5C0u, r.bias_flag);
    g_last_crossing = r.crossing;
    g_last_strips = static_cast<std::uint32_t>(strips->size());
    ctx.gpr[2] = r.v0 ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

}  // namespace psprecomp::world_native
