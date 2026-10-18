#include "world_mesh.hpp"

#include <bit>
#include <cmath>
#include <limits>

namespace vcsnx::world {
namespace {

// AllegrexContext::vfpu_expand_half_bits (vh2f), copied: RenderMesh reads the strip's halves through vh2f, which
// keeps a half NaN's payload in the low mantissa bits.
float half_to_float(std::uint16_t half) {
    const std::uint32_t sign = static_cast<std::uint32_t>(half & 0x8000u) << 16u;
    const std::uint32_t exponent = (half >> 10u) & 0x1Fu;
    std::uint32_t mantissa = half & 0x03FFu;
    if (exponent == 0u) {
        if (mantissa == 0u) return std::bit_cast<float>(sign);
        std::uint32_t float_exponent = 113u;
        while ((mantissa & 0x0400u) == 0u) {
            mantissa <<= 1u;
            --float_exponent;
        }
        mantissa &= 0x03FFu;
        return std::bit_cast<float>(sign | (float_exponent << 23u) | (mantissa << 13u));
    }
    if (exponent == 31u) return std::bit_cast<float>(sign | 0x7F800000u | mantissa);
    return std::bit_cast<float>(sign | ((exponent + 112u) << 23u) | (mantissa << 13u));
}

// AllegrexContext::fpu_float_to_word_ct<1> (trunc.w.s), copied: truncates and saturates; NaN gives INT32_MAX.
std::int32_t truncate_word(float value) {
    constexpr std::int32_t kMin = std::numeric_limits<std::int32_t>::min();
    constexpr std::int32_t kMax = std::numeric_limits<std::int32_t>::max();
    if (!std::isfinite(value)) return std::isinf(value) && std::signbit(value) ? kMin : kMax;
    const double input = static_cast<double>(value);
    if (input <= static_cast<double>(kMin)) return kMin;
    if (input >= static_cast<double>(kMax)) return kMax;
    return static_cast<std::int32_t>(input);
}

std::uint32_t ge_float(float value) { return std::bit_cast<std::uint32_t>(value) >> 8u; }

// What RenderMesh keeps across strips (its stack frame in the original).
struct MeshState {
    std::uint32_t base_bits{};  // high address bits of the last BASE written for a texture list (mode 0)
    std::uint32_t last_texture{0xFFFFFFFFu};
    std::uint32_t last_anim{0xFFFFFFFFu};
    float scale_u{};
    float scale_v{};
    bool uv_changed{};
    bool ambient_changed{};
};

// The UV offsets of a texture's animation modes (U in bits 2-3, V in 0-1: 1 = offset, 2 = offset in quarter steps,
// 3 = none) and, with them, the timecycle ambient.
void emit_uv_animation(const MeshParams &p, std::uint32_t anim, MeshState &state, Emitter &out) {
    if (anim == 0u) {
        out.word(0x4A000000u);
        out.word(0x4B000000u);
        return;
    }
    const std::uint32_t mode_u = (anim >> 2u) & 3u, mode_v = anim & 3u;
    float off_u = 0.0f, off_v = 0.0f;
    if (mode_u == 1u) off_u = p.uv_anim_u;
    if (mode_v == 1u) off_v = p.uv_anim_v;
    if (mode_u == 2u) off_u = static_cast<float>(truncate_word(p.uv_anim_u * 2.0f)) * 0.25f;
    if (mode_v == 2u) off_v = static_cast<float>(truncate_word(p.uv_anim_v * 2.0f)) * 0.25f;
    if (mode_u == 3u || mode_v == 3u) {
        out.word(0x4A000000u);
        out.word(0x4B000000u);
    } else {
        out.word(ge_float(off_u) | 0x4A000000u);
        out.word(ge_float(off_v) | 0x4B000000u);
        state.uv_changed = true;
    }
    const std::int32_t level = truncate_word(p.timecycle_ambient * 255.0f);
    const std::int32_t clamped = level < 0 ? 0 : (level > 0xFF ? 0xFF : level);
    out.word((static_cast<std::uint32_t>(clamped) * 0x10101u) | 0x5C000000u);
    state.ambient_changed = true;
}

// A textured strip's texture change: TSLOPE, the UV animation, then BASE and CALL of the texture's GE list.
void emit_texture(const GuestReader &memory, const MeshParams &p, const Strip &s, std::uint32_t entry,
                  std::uint32_t raster, MeshState &state, MeshResult &r, Emitter &out) {
    out.word(ge_float(p.tslope_factor * half_to_float(s.lod_half)) | 0xD0000000u);
    const std::uint32_t anim = memory.u32(raster + 4u) & 0xFu;
    if (anim != state.last_anim) {
        emit_uv_animation(p, anim, state, out);
        state.last_anim = anim;
    }
    std::uint32_t list = memory.u32(entry + 4u);
    if (list == 0u) list = out.texture_list(entry, raster);
    const std::uint32_t high = list & 0x0F000000u;
    if (p.mode != 0u || high != state.base_bits) {
        state.base_bits = high;
        r.base_cache = high >> 8u;
        out.word(r.base_cache | 0x10000000u);
    }
    out.word((list & 0x00FFFFFFu) | 0x0A000000u);
}

// Mode 0 continues one vertex stream; the other modes test the strip's box and point VADDR at its own vertices.
void emit_draw(const MeshParams &p, const Strip &s, MeshResult &r, Emitter &out) {
    if (p.mode == 0u) {
        out.word(s.count | 0x04040000u);
        return;
    }
    BoxClass c = BoxClass::Inside;
    if (p.classify != nullptr && p.clip_threshold < half_to_float(s.distance_half)) c = p.classify(s, p.classify_context);
    if (c == BoxClass::Culled) return;
    out.word(0x12000115u);
    if (s.vertices != 0u) {
        r.base_cache = (s.vertices >> 8u) & 0xF0000u;
        out.word(r.base_cache | 0x10000000u);
        out.word((s.vertices & 0x00FFFFFFu) | 0x01000000u);
    }
    out.word(s.count | 0x04040000u);
    if (c != BoxClass::Crossing) return;
    ++r.crossing;
    out.word(0x9B000000u);  // the original resets the cull direction after GeClip_ProcessTriStrip
}

}  // namespace

std::optional<std::vector<Strip>> parse_block(const GuestReader &memory, std::uint32_t block,
                                              std::uint32_t max_strips) {
    const auto n = static_cast<std::int32_t>(memory.u32(block));
    if (n <= 0 || static_cast<std::uint32_t>(n) > max_strips) return std::nullopt;
    std::vector<Strip> strips;
    strips.reserve(static_cast<std::size_t>(n));
    std::uint32_t vertices = block + 8u + static_cast<std::uint32_t>(n) * 24u;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(n); ++i) {
        const std::uint32_t header = block + 8u + i * 24u;
        const std::uint16_t raw_count = memory.u16(header + 2u);
        Strip s{header, memory.u16(header), static_cast<std::uint16_t>(raw_count & 0x7FFFu),
                (raw_count & 0x8000u) != 0u, memory.u16(header + 4u), memory.u16(header + 6u),
                memory.u16(header + 8u), memory.u16(header + 10u), vertices};
        vertices += static_cast<std::uint32_t>(s.count) * 10u;
        strips.push_back(s);
    }
    return strips;
}

std::vector<std::uint32_t> texture_list_words(std::uint8_t format_byte, std::uint8_t size_byte,
                                              std::uint32_t address_word) {
    const std::uint32_t levels = (format_byte & 0x70u) >> 4u;  // mip levels - 1
    const bool clut4 = (format_byte & 7u) == 4u;
    std::vector<std::uint32_t> w{0x1E000001u, (levels << 16u) | 0xC2000001u, (format_byte & 7u) | 0xC3000000u,
                                 ((format_byte & 8u) >> 3u) | 0xC7000000u | (((format_byte & 0x80u) >> 7u) << 8u),
                                 0xC500FF03u};
    std::uint32_t address = address_word & 0xFFFFFFF0u;
    std::uint32_t low = address_word & 0xFFFFF0u;
    std::uint32_t high = (address_word >> 8u) & 0xFF0000u;
    std::uint32_t width_log2 = size_byte & 0xFu;
    std::uint32_t height_log2 = (size_byte & 0xF0u) >> 4u;
    auto row = static_cast<std::int32_t>(1u << width_log2);
    if (clut4) row /= 2;
    if (row < 16) row = 16;
    for (std::uint32_t level = 0; level <= levels; ++level) {
        const auto buffer_width = static_cast<std::uint32_t>(clut4 ? row * 2 : row);
        w.push_back(((level + 0xA0u) << 24u) | low);
        w.push_back(((level + 0xA8u) << 24u) | buffer_width | high);
        w.push_back(((level + 0xB8u) << 24u) | width_log2 | (height_log2 << 8u));
        address += static_cast<std::uint32_t>(row) * (1u << (height_log2 & 31u));
        width_log2 -= 1u;
        height_log2 -= 1u;
        low = address & 0xFFFFFFu;
        high = (address >> 8u) & 0xFF0000u;
        if (row > 16) row /= 2;
    }
    w.push_back(low | 0xB0000000u);
    w.push_back(high | 0xB1000000u);
    w.push_back((clut4 ? 2u : 0x20u) | 0xC4000000u);
    w.push_back(0xCB000000u);
    w.push_back(0x0B000000u);
    return w;
}

MeshResult emit_mesh(const GuestReader &memory, const MeshParams &p, const std::vector<Strip> &strips,
                     std::uint32_t vertex_base, Emitter &out) {
    MeshResult r{};
    r.base_cache = p.base_cache;
    MeshState state;
    if (p.mode == 0u) {
        out.word(0x12000115u);
        state.base_bits = vertex_base & 0x0F000000u;
        r.base_cache = state.base_bits >> 8u;
        out.word(r.base_cache | 0x10000000u);
        out.word((vertex_base & 0x00FFFFFFu) | 0x01000000u);
    }
    for (const Strip &s : strips) {
        if (p.begin_strip != nullptr) p.begin_strip(s, p.begin_strip_context);
        const float su = half_to_float(s.scale_u_half), sv = half_to_float(s.scale_v_half);
        if (!(state.scale_u == su)) {
            out.word(ge_float(su) | 0x48000000u);
            state.scale_u = su;
        }
        if (!(state.scale_v == sv)) {
            out.word(ge_float(sv) | 0x49000000u);
            state.scale_v = sv;
        }
        if (s.texture != state.last_texture) {
            if (state.ambient_changed) out.word(p.default_ambient | 0x5C000000u);
            state.last_texture = s.texture;
            const std::uint32_t entry =
                s.texture == 0xFFFFu ? 0u : memory.u32(memory.u32(p.world_stream + 0x18u)) + s.texture * 12u;
            const std::uint32_t raster = s.texture == 0xFFFFu ? 0u : memory.u32(entry);
            if (raster == 0u) out.word(0x1E000000u);
            else emit_texture(memory, p, s, entry, raster, state, r, out);
        }
        if (s.depth_bias) {
            out.word(ge_float(p.viewport_z + (p.z_bias + 2.0f)) | 0x47000000u);
            out.word(0x1D000001u);
        }
        emit_draw(p, s, r, out);
        if (s.depth_bias) {
            out.word(ge_float(p.viewport_z + p.z_bias) | 0x47000000u);
            r.bias_flag_written = true;
            r.bias_flag = 0u;
            out.word(0x1D000000u);
        }
    }
    if (state.ambient_changed) out.word(p.default_ambient | 0x5C000000u);
    if (state.uv_changed) {
        out.word(0x4A000000u);
        out.word(0x4B000000u);
    }
    r.v0 = state.uv_changed || state.ambient_changed;
    return r;
}

}  // namespace vcsnx::world
