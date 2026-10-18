#pragma once
// VCSNX (2026-10-17): CCollision::ProcessVerticalLine and the two helpers it calls, native and bit-exact like the
// functions in vcs_collision_natives.hpp (same float operations in the same order, same VFPU registers, condition
// bits, memory and v0). Its other callees (CCollision::ProcessLineBox, ProcessLineSphere) keep their own code.

#include "vcs_collision_natives.hpp"

namespace psprecomp::collision_native {

// Runs a generated guest function from native code: it returns here through a sentinel ra.
inline void call_generated(Runtime &rt, AllegrexContext &ctx, std::uint32_t address) {
    constexpr std::uint32_t kNativeReturn = 0xFFFFFFFFu;
    ctx.gpr[31] = kNativeReturn;
    run_generated_until(rt, ctx, address, kNativeReturn);
}

// vtfm3.t over the matrix whose rows r4, r5, r6 are a CMatrix's right, forward and up (E100): the runtime sums rows 0
// and 1 from +0 over three products and row 2 over four, the last 0*0.
[[nodiscard]] inline V3 transform3(const float (&rows)[3][4], V3 v) noexcept {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    x += rows[0][0] * v.x;
    x += rows[1][0] * v.y;
    x += rows[2][0] * v.z;
    y += rows[0][1] * v.x;
    y += rows[1][1] * v.y;
    y += rows[2][1] * v.z;
    z += rows[0][2] * v.x;
    z += rows[1][2] * v.y;
    z += rows[2][2] * v.z;
    z += 0.0f * 0.0f;
    return {x, y, z};
}

// CMatrix * CVector (0x088B086C): out = rotation * in + position; out.w is whatever VFPU lane 3 holds (S003).
template <typename View>
void matrix_times_vector(const View &memory, AllegrexContext &ctx, std::uint32_t out, std::uint32_t matrix,
                         std::uint32_t in) noexcept {
    float v[4], rows[3][4], position[4];
    load4(memory, in, v);
    load4(memory, matrix + 0u, rows[0]);
    load4(memory, matrix + 16u, rows[1]);
    load4(memory, matrix + 32u, rows[2]);
    load4(memory, matrix + 48u, position);
    put4(ctx, 4u, v);
    put4(ctx, 16u, rows[0]);
    put4(ctx, 20u, rows[1]);
    put4(ctx, 24u, rows[2]);
    put4(ctx, 28u, position);
    const V3 result = add(transform3(rows, xyz(v)), xyz(position));
    put3(ctx, 0u, result);
    store4(memory, out, result.x, result.y, result.z, ctx.vfpu[3]);
}

// The game has two byte-identical copies of it: 0x088B086C (collision) and 0x08A3CA6C (operator*_CMatrix_CVector).
template <std::uint32_t Address>
void matrix_times_vector_at(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, Address);
    matrix_times_vector(rt.memory().aot_fast_view(), ctx, ctx.gpr[4], ctx.gpr[5], ctx.gpr[6]);
    ctx.pc = ctx.gpr[31];
}

// CCollision::ProcessVerticalLineTriangle (0x088B1A34): ProcessLineTriangle with the same a0-t0, and on a hit with a
// CStoredCollPoly* in t1 it also stores the triangle's three vertices there (+0, +0x10, +0x20) and valid = 1 (+0x30).
template <typename View>
bool process_vertical_line_triangle(const View &memory, AllegrexContext &ctx, std::uint32_t line,
                                    std::uint32_t vertices, std::uint32_t triangle, std::uint32_t point,
                                    std::uint32_t mindist, std::uint32_t poly) noexcept {
    if (!process_line_triangle(memory, ctx, line, vertices, triangle, point, mindist)) return false;
    if (poly == 0u) return true;
    float a[4], b[4], c[4];
    triangle_vertices(memory, ctx, triangle, vertices, a, b, c);
    store4(memory, poly + 0u, a[0], a[1], a[2], a[3]);
    store4(memory, poly + 16u, b[0], b[1], b[2], b[3]);
    store4(memory, poly + 32u, c[0], c[1], c[2], c[3]);
    memory.aot_store8(poly + 48u, 1u);
    return true;
}

inline void process_vertical_line_triangle_088B1A34(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x088B1A34u);
    const bool hit = process_vertical_line_triangle(rt.memory().aot_fast_view(), ctx, ctx.gpr[4], ctx.gpr[5],
                                                    ctx.gpr[6], ctx.gpr[7], ctx.gpr[8], ctx.gpr[9]);
    ctx.gpr[2] = hit ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

// One CColBox of a model's triangle boxes (s16 min, first triangle, s16 max, last triangle) as ProcessVerticalLine
// decodes it for TestLineBox: lv.q into r2, vs2i.p into r0/r1, vi2f.t; lane 3 keeps the triangle index word.
inline void decode_triangle_box(AllegrexContext &ctx, const std::uint32_t (&words)[4], float (&box_min)[4],
                                float (&box_max)[4]) noexcept {
    for (std::size_t i = 0; i < 4u; ++i) ctx.vfpu[8u + i] = std::bit_cast<float>(words[i]);
    const std::uint32_t lanes[8]{(words[0] & 0xFFFFu) << 16u, words[0] & 0xFFFF0000u,
                                 (words[1] & 0xFFFFu) << 16u, words[1] & 0xFFFF0000u,
                                 (words[2] & 0xFFFFu) << 16u, words[2] & 0xFFFF0000u,
                                 (words[3] & 0xFFFFu) << 16u, words[3] & 0xFFFF0000u};
    for (std::size_t i = 0; i < 3u; ++i) {
        box_min[i] = static_cast<float>(static_cast<std::int32_t>(lanes[i])) * 0x1p-23f;
        box_max[i] = static_cast<float>(static_cast<std::int32_t>(lanes[4u + i])) * 0x1p-23f;
    }
    box_min[3] = std::bit_cast<float>(lanes[3]);
    box_max[3] = std::bit_cast<float>(lanes[7]);
    put4(ctx, 0u, box_min);
    put4(ctx, 4u, box_max);
}

// CCollision::ProcessVerticalLine (0x088B426C): a0 CColLine* (model space), a1 CMatrix* of the entity, a2 CColModel*,
// a3 CColPoint*, t0 float* mindist, t1 ignoreSeeThrough (skips surfaces 7 and 8), t3 CStoredCollPoly* or 0. Tests the
// model's spheres, boxes and triangles (through its triangle boxes when it has two or more) against the line; when the
// nearest hit beats *mindist it moves the point and normal to world space, copies the hit triangle (transformed) to t3
// if valid, stores *mindist and returns v0 = 1; else v0 = 0.
inline void process_vertical_line_088B426C(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x088B426Cu);
    const auto memory = rt.memory().aot_fast_view();
    const std::uint32_t line = ctx.gpr[4], matrix = ctx.gpr[5], model = ctx.gpr[6], point = ctx.gpr[7];
    const std::uint32_t mindist = ctx.gpr[8], stored_poly = ctx.gpr[11];
    const bool ignore_see_through = (ctx.gpr[9] & 0xFFu) != 0u;
    const std::uint32_t return_address = ctx.gpr[31], caller_sp = ctx.gpr[29];
    constexpr std::uint32_t kTempStoredPoly = 0x08BB93C0u;
    // Its 160-byte frame: the local mindist at +0 and the temporaries its callees read; callees build below it.
    const std::uint32_t frame = caller_sp - 160u, local_mindist = frame;
    ctx.gpr[29] = frame;
    memory.aot_store32(local_mindist, memory.aot_load32(mindist));
    const auto see_through = [&memory](std::uint32_t surface_address) {
        const std::uint32_t surface = memory.aot_load8(surface_address);
        return surface == 7u || surface == 8u;
    };

    for (std::uint32_t i = 0; static_cast<std::int32_t>(i) < static_cast<std::int32_t>(memory.aot_load8(model + 52u));
         ++i) {
        const std::uint32_t sphere = memory.aot_load32(model + 56u) + (i << 5u);
        if (ignore_see_through && see_through(sphere + 16u)) continue;
        ctx.gpr[4] = line;
        ctx.gpr[5] = sphere;
        ctx.gpr[6] = point;
        ctx.gpr[7] = local_mindist;
        ctx.gpr[31] = 0x088B4328u;
        ctx.pc = 0x088B1554u;
        rt.invoke_native_fast_path(0x088B1554u, ctx);  // CCollision::ProcessLineSphere
    }
    for (std::uint32_t i = 0; static_cast<std::int32_t>(i) < static_cast<std::int32_t>(memory.aot_load16(model + 48u));
         ++i) {
        const std::uint32_t box = memory.aot_load32(model + 64u) + i * 48u;
        if (ignore_see_through && see_through(box + 32u)) continue;
        ctx.gpr[4] = line;
        ctx.gpr[5] = box;
        ctx.gpr[6] = point;
        ctx.gpr[7] = local_mindist;
        call_generated(rt, ctx, 0x088B3060u);  // CCollision::ProcessLineBox
    }

    memory.aot_store8(kTempStoredPoly + 48u, 0u);
    const auto triangle = [&](std::uint32_t index) {
        const std::uint32_t entry = memory.aot_load32(model + 76u) + (index << 3u);
        if (ignore_see_through && see_through(entry + 6u)) return;
        process_vertical_line_triangle(memory, ctx, line, memory.aot_load32(model + 72u), entry, point,
                                       local_mindist, kTempStoredPoly);
    };
    if (memory.aot_load16(model + 50u) != 0u) {
        const std::uint32_t boxes = memory.aot_load8(model + 54u);
        if (static_cast<std::int32_t>(boxes) < 2) {
            for (std::uint32_t k = 0;
                 static_cast<std::int32_t>(k) < static_cast<std::int32_t>(memory.aot_load16(model + 50u)); ++k)
                triangle(k);
        } else {
            memory.aot_store8(frame + 112u, static_cast<std::uint8_t>(ctx.gpr[9]));  // the flag, kept across calls
            for (std::uint32_t j = 0; j < boxes; ++j) {
                const std::uint32_t box = memory.aot_load32(model + 68u) + (j << 4u);
                std::uint32_t words[4];
                for (std::uint32_t w = 0; w < 4u; ++w) words[w] = memory.aot_load32(box + w * 4u);
                float box_min[4], box_max[4], p0[4], p1[4];
                decode_triangle_box(ctx, words, box_min, box_max);
                load4(memory, line, p0);
                load4(memory, line + 16u, p1);
                if (!test_line_box(ctx, p0, p1, box_min, box_max)) continue;
                const auto first = static_cast<std::int32_t>(static_cast<std::int16_t>(memory.aot_load16(box + 6u)));
                for (std::int32_t k = first;
                     static_cast<std::int32_t>(static_cast<std::int16_t>(memory.aot_load16(box + 14u))) >= k; ++k)
                    triangle(static_cast<std::uint32_t>(k));
            }
        }
    }

    ctx.gpr[29] = caller_sp;
    ctx.gpr[31] = return_address;
    ctx.pc = return_address;
    const float nearest = std::bit_cast<float>(memory.aot_load32(local_mindist));
    const bool nearer = nearest < std::bit_cast<float>(memory.aot_load32(mindist));  // c.lt.s
    ctx.set_fpu_condition(nearer);
    if (!nearer) {
        ctx.gpr[2] = 0u;
        return;
    }
    // The point to world space through the entity matrix, then the normal through its rotation.
    for (std::uint32_t i = 0; i < 3u; ++i) memory.aot_store32(frame + 64u + i * 4u, memory.aot_load32(point + i * 4u));
    matrix_times_vector(memory, ctx, frame + 48u, matrix, frame + 64u);
    for (std::uint32_t i = 0; i < 3u; ++i) memory.aot_store32(point + i * 4u, memory.aot_load32(frame + 48u + i * 4u));
    for (std::uint32_t i = 0; i < 3u; ++i)
        memory.aot_store32(frame + 64u + i * 4u, memory.aot_load32(point + 16u + i * 4u));
    float rows[3][4], normal[4];
    load4(memory, matrix + 0u, rows[0]);
    load4(memory, matrix + 16u, rows[1]);
    load4(memory, matrix + 32u, rows[2]);
    load4(memory, frame + 64u, normal);
    put4(ctx, 16u, rows[0]);
    put4(ctx, 20u, rows[1]);
    put4(ctx, 24u, rows[2]);
    put4(ctx, 28u, normal);
    const V3 world_normal = transform3(rows, xyz(normal));
    put3(ctx, 0u, world_normal);
    store4(memory, frame + 48u, world_normal.x, world_normal.y, world_normal.z, ctx.vfpu[3]);
    for (std::uint32_t i = 0; i < 3u; ++i)
        memory.aot_store32(point + 16u + i * 4u, memory.aot_load32(frame + 48u + i * 4u));
    if (memory.aot_load8(kTempStoredPoly + 48u) != 0u && stored_poly != 0u) {
        float vertex[4];
        for (std::uint32_t k = 0; k < 3u; ++k) {
            load4(memory, kTempStoredPoly + k * 16u, vertex);
            put4(ctx, 0u, vertex);
            store4(memory, stored_poly + k * 16u, vertex[0], vertex[1], vertex[2], vertex[3]);
        }
        memory.aot_store8(stored_poly + 48u, memory.aot_load8(kTempStoredPoly + 48u));
        for (std::uint32_t k = 0; k < 3u; ++k) {
            matrix_times_vector(memory, ctx, frame + 80u, matrix, stored_poly + k * 16u);
            load4(memory, frame + 80u, vertex);
            put4(ctx, 0u, vertex);
            store4(memory, stored_poly + k * 16u, vertex[0], vertex[1], vertex[2], vertex[3]);
        }
    }
    memory.aot_store32(mindist, memory.aot_load32(local_mindist));
    ctx.gpr[2] = 1u;
}

}  // namespace psprecomp::collision_native
