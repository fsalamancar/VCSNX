#pragma once
// VCSNX (2026-10-17): native versions of hot CCollision functions, found with the per-function profile
// (local/notes/perf/task_plan_native.md; names from VCSNX-RE). Each one is bit-exact with the generated code it
// replaces: the same float operations in the same order (host code builds with -ffp-contract=off), and the same VFPU
// registers, VFPU condition bits, memory and v0 on every exit, because callers may read VFPU registers a callee
// leaves behind. They assume no pending VFPU prefix; with one, the generated body runs instead.

#include "vcs_fast_paths.hpp"
#include "psprecomp/common.hpp"
#include "psprecomp/runtime.hpp"

#include <bit>
#include <cmath>
#include <cstdint>

namespace psprecomp::collision_native {

struct V3 {
    float x, y, z;
};

[[nodiscard]] inline V3 sub(V3 a, V3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] inline V3 add(V3 a, V3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] inline V3 scale(V3 a, float k) noexcept { return {a.x * k, a.y * k, a.z * k}; }
[[nodiscard]] inline V3 xyz(const float (&v)[4]) noexcept { return {v[0], v[1], v[2]}; }

// vdot.t: the runtime reads four lanes with the fourth at zero, so +0*0 comes last (it turns -0 into +0).
[[nodiscard]] inline float dot(V3 s, V3 t) noexcept { return s.x * t.x + s.y * t.y + s.z * t.z + 0.0f * 0.0f; }

// vcrsp.t: x and y straight; z through the forced T view [t.y, -t.x, 0, t.z] over [s.x, s.y, s.z, 0].
[[nodiscard]] inline V3 cross(V3 s, V3 t) noexcept {
    return {s.y * t.z - s.z * t.y, s.z * t.x - s.x * t.z, s.x * t.y + s.y * -t.x + s.z * 0.0f + 0.0f * t.z};
}

[[nodiscard]] inline bool vfpu_prefixes_clear(const AllegrexContext &ctx) noexcept {
    return ctx.vfpu_ctrl[0] == 0xE4u && ctx.vfpu_ctrl[1] == 0xE4u && ctx.vfpu_ctrl[2] == 0u;
}

// The generated body, for a call with a pending VFPU prefix: the caller's dispatch goes on from ctx.pc.
inline void run_generated(Runtime &rt, AllegrexContext &ctx, std::uint32_t address) {
    if (!rt.invoke_isolated_aot(address, ctx)) throw Error("Missing AOT function " + hex32(address));
}

// The generated code from `address` until it jumps to `stop` (a sentinel ra), dispatching on ctx.pc as the outer
// runtime loop does whenever a unit hands control back (a cross-unit jump the chain declined, e.g. in
// ProcessLineOfSight, which spans two units).
inline void run_generated_until(Runtime &rt, AllegrexContext &ctx, std::uint32_t address, std::uint32_t stop) {
    constexpr int kMaxDispatches = 1 << 16;
    std::uint32_t pc = address;
    for (int i = 0; i < kMaxDispatches; ++i) {
        if (!rt.invoke_isolated_aot(pc, ctx)) throw Error("Missing AOT function " + hex32(pc));
        if (ctx.pc == stop) return;
        pc = ctx.pc;
    }
    throw Error("Generated " + hex32(address) + " did not reach " + hex32(stop));
}

inline void put3(AllegrexContext &ctx, std::size_t index, V3 v) noexcept {
    ctx.vfpu[index] = v.x;
    ctx.vfpu[index + 1u] = v.y;
    ctx.vfpu[index + 2u] = v.z;
}

inline void put4(AllegrexContext &ctx, std::size_t index, const float (&v)[4]) noexcept {
    for (std::size_t i = 0; i < 4u; ++i) ctx.vfpu[index + i] = v[i];
}

// VFPU condition bits after vcmp: the compared lanes, any (bit 4) and all (bit 5).
inline void set_condition(AllegrexContext &ctx, std::uint32_t affected, std::uint32_t lanes, bool any, bool all) noexcept {
    const std::uint32_t update = lanes | (static_cast<std::uint32_t>(any) << 4u) | (static_cast<std::uint32_t>(all) << 5u);
    ctx.vfpu_ctrl[3] = (ctx.vfpu_ctrl[3] & ~affected) | (update & affected);
}

template <typename View>
void load4(const View &memory, std::uint32_t address, float (&out)[4]) noexcept {
    for (std::uint32_t i = 0; i < 4u; ++i) out[i] = std::bit_cast<float>(memory.aot_load32(address + i * 4u));
}

template <typename View>
void store4(const View &memory, std::uint32_t address, float x, float y, float z, float w) noexcept {
    memory.aot_store32(address + 0u, std::bit_cast<std::uint32_t>(x));
    memory.aot_store32(address + 4u, std::bit_cast<std::uint32_t>(y));
    memory.aot_store32(address + 8u, std::bit_cast<std::uint32_t>(z));
    memory.aot_store32(address + 12u, std::bit_cast<std::uint32_t>(w));
}

// One CompressedVector (s16 x, y, z) as Collision_GetTriangleVertices reads it: an unaligned word (x, y) and a
// halfword z into two VFPU scalars, then vs2i.p and vi2f.q (scale 2^-23) give (x, y, z, 0) / 128 in a vector.
template <typename View>
void decompress_vertex(const View &memory, AllegrexContext &ctx, std::uint32_t address, std::size_t raw_index,
                       std::size_t vector_index, float (&out)[4]) noexcept {
    std::uint32_t xy = 0u;
    for (std::uint32_t i = 0; i < 4u; ++i) xy |= static_cast<std::uint32_t>(memory.aot_load8(address + i)) << (8u * i);
    const std::uint32_t z = memory.aot_load16(address + 4u);
    ctx.vfpu[raw_index] = std::bit_cast<float>(xy);
    ctx.vfpu[raw_index + 1u] = std::bit_cast<float>(z);
    const std::uint32_t lanes[4]{(xy & 0xFFFFu) << 16u, xy & 0xFFFF0000u, (z & 0xFFFFu) << 16u, z & 0xFFFF0000u};
    for (std::size_t i = 0; i < 4u; ++i) {
        out[i] = static_cast<float>(static_cast<std::int32_t>(lanes[i])) * 0x1p-23f;
        ctx.vfpu[vector_index + i] = out[i];
    }
}

// The three vertices of a CColTriangle (byte offsets a, b, c at +0, +2, +4 into the vertex array), as
// Collision_GetTriangleVertices leaves them in the VFPU: raw words at 32/36/40, vectors at 16/20/24.
template <typename View>
void triangle_vertices(const View &memory, AllegrexContext &ctx, std::uint32_t triangle, std::uint32_t vertices,
                       float (&a)[4], float (&b)[4], float (&c)[4]) noexcept {
    const std::uint32_t va = memory.aot_load16(triangle + 0u) + vertices;
    const std::uint32_t vb = memory.aot_load16(triangle + 2u) + vertices;
    const std::uint32_t vc = memory.aot_load16(triangle + 4u) + vertices;
    decompress_vertex(memory, ctx, va, 32u, 16u, a);
    decompress_vertex(memory, ctx, vb, 36u, 20u, b);
    decompress_vertex(memory, ctx, vc, 40u, 24u, c);
}

struct LineTriangleHit {
    V3 point;
    V3 normal;
    float plane_distance;
    float t;
};

// The body of Collision_IntersectLineTriangle on loaded values (p0, p1 and A, B, C with their w lanes, as its lv.q
// loads them), leaving the VFPU registers and condition bits as it does. True on a hit, with `hit` filled.
inline bool intersect_line_triangle(AllegrexContext &ctx, const float (&p0)[4], const float (&p1)[4],
                                    const float (&a)[4], const float (&b)[4], const float (&c)[4],
                                    LineTriangleHit &hit) noexcept {
    const V3 P0 = xyz(p0), P1 = xyz(p1), A = xyz(a), B = xyz(b), C = xyz(c);
    const V3 ab = sub(B, A);                 // r9
    const V3 ac = sub(C, A);                 // r10
    const V3 normal_raw = cross(ac, ab);     // r17
    const float inverse_length = 1.0f / std::sqrt(dot(normal_raw, normal_raw));  // s110
    const V3 n = scale(normal_raw, inverse_length);                              // r7
    const float d = dot(n, A);               // s103
    const float p0n = dot(P0, n);            // s24
    const float p1n = dot(P1, n);            // s56
    const bool p0_above = p0n > d;
    const bool p1_above = p1n > d;

    put4(ctx, 4u, p0);
    put4(ctx, 8u, p1);
    put4(ctx, 16u, a);
    put4(ctx, 20u, b);
    put4(ctx, 24u, c);
    put3(ctx, 36u, ab);
    put3(ctx, 40u, ac);
    put3(ctx, 68u, normal_raw);
    ctx.vfpu[59] = inverse_length;
    put3(ctx, 28u, n);
    ctx.vfpu[31] = d;
    if (p0_above == p1_above) {
        ctx.vfpu[96] = p0n;
        ctx.vfpu[97] = p1n;
        set_condition(ctx, 0x31u, p1_above ? 1u : 0u, p1_above, p1_above);
        return false;
    }

    const V3 direction = sub(P1, P0);                            // r3
    const float inverse_denominator = 1.0f / dot(direction, n);  // s56
    const float t = (d - p0n) * inverse_denominator;             // s24
    const V3 P = add(scale(direction, t), P0);                   // r1 (w keeps p0.w)
    const V3 ba = sub(A, B);                                     // r8
    const V3 bc = sub(C, B);                                     // r11
    const V3 ap = sub(P, A);                                     // r12
    const V3 bp = sub(P, B);                                     // r13
    const V3 r19 = cross(ab, ac);
    const V3 r15 = cross(bc, ba);
    const V3 r18 = cross(ab, ap);
    const V3 r16 = cross(ac, ap);
    const V3 r14 = cross(bc, bp);
    const float s102 = dot(r18, r19);
    const float s101 = dot(r16, normal_raw);
    const float s100 = dot(r14, r15);

    put3(ctx, 12u, direction);
    ctx.vfpu[96] = t;
    ctx.vfpu[97] = inverse_denominator;
    put3(ctx, 4u, P);
    put3(ctx, 0u, V3{0.0f, 0.0f, 0.0f});
    put3(ctx, 32u, ba);
    put3(ctx, 44u, bc);
    put3(ctx, 48u, ap);
    put3(ctx, 52u, bp);
    put3(ctx, 76u, r19);
    put3(ctx, 60u, r15);
    put3(ctx, 72u, r18);
    put3(ctx, 64u, r16);
    put3(ctx, 56u, r14);
    ctx.vfpu[27] = s102;   // these three overwrite the w lanes of C, B and A
    ctx.vfpu[23] = s101;
    ctx.vfpu[19] = s100;
    const bool l0 = s100 >= 0.0f, l1 = s101 >= 0.0f, l2 = s102 >= 0.0f;
    const bool inside = l0 && l1 && l2;
    set_condition(ctx, 0x37u, (l0 ? 1u : 0u) | (l1 ? 2u : 0u) | (l2 ? 4u : 0u), l0 || l1 || l2, inside);
    if (!inside) return false;
    hit = LineTriangleHit{P, n, d, t};
    return true;
}

// CCollision::TestLineBox (0x088B1780): a0 CColLine* (p0 +0, p1 +0x10), a1 CColBox* (min +0, max +0x10). v0 = 1 when
// they may overlap: the segment's bounds overlap the box and no cross-product axis separates them (|c x d| > e.|d|,
// d = p1-p0, c = (max+min)-(p0+p1), e = max-min). a0 ends holding the VFPU condition bits, as its mfvc leaves it. The
// original generator's hand lowering (vcs_fast_088B1780) runs when a VFPU prefix is pending.
// The body on loaded values (as its lv.q loads them, w lanes included): VFPU, condition bits and a0 as it leaves them.
// TestLineBox (the defaults) and the copy of the test inside TransformLineAndTestBox differ in two ways: its vdot goes
// through the runtime's generic helper (sum from +0) where the copy's uses the compile-time one (no leading +0), and its
// r15 = max + min sits in the early exit's delay slot where the copy computes it only past the exit.
template <bool GenericDot = true, bool BoxSumInDelaySlot = true>
bool test_line_box(AllegrexContext &ctx, const float (&p0)[4], const float (&p1)[4], const float (&box_min)[4],
                   const float (&box_max)[4]) noexcept {
    put4(ctx, 0u, p0);
    put4(ctx, 4u, p1);
    put4(ctx, 16u, box_min);
    put4(ctx, 20u, box_max);
    const auto pick = [](float s, float t, bool maximum) {
        return std::bit_cast<float>(AllegrexContext::vfpu_minmax_bits(std::bit_cast<std::uint32_t>(s),
                                                                     std::bit_cast<std::uint32_t>(t), maximum));
    };
    const auto less = [](float s, float t) {  // vslt
        return (!std::isnan(s) && !std::isnan(t) && s < t) ? 1.0f : 0.0f;
    };
    const V3 P0 = xyz(p0), P1 = xyz(p1), MIN = xyz(box_min), MAX = xyz(box_max);
    const V3 lo{pick(P0.x, P1.x, false), pick(P0.y, P1.y, false), pick(P0.z, P1.z, false)};  // r2
    const V3 hi{pick(P0.x, P1.x, true), pick(P0.y, P1.y, true), pick(P0.z, P1.z, true)};     // r3
    const V3 below{less(MAX.x, lo.x), less(MAX.y, lo.y), less(MAX.z, lo.z)};                // r12
    const V3 above{less(hi.x, MIN.x), less(hi.y, MIN.y), less(hi.z, MIN.z)};                // r13
    const V3 outside = add(below, above);                                                   // r12
    const V3 box_sum = add(MAX, MIN);                                                       // r15
    put3(ctx, 8u, lo);
    put3(ctx, 12u, hi);
    put3(ctx, 52u, above);
    put3(ctx, 112u, V3{0.0f, 0.0f, 0.0f});
    if constexpr (BoxSumInDelaySlot) put3(ctx, 60u, box_sum);
    const bool o0 = outside.x > 0.0f, o1 = outside.y > 0.0f, o2 = outside.z > 0.0f;
    set_condition(ctx, 0x37u, (o0 ? 1u : 0u) | (o1 ? 2u : 0u) | (o2 ? 4u : 0u), o0 || o1 || o2, o0 && o1 && o2);
    const auto finish = [&ctx] {
        ctx.gpr[4] = ctx.vfpu_ctrl[3];  // mfvc; v0 = !(any)
        return (ctx.gpr[4] & 16u) < 1u;
    };
    if (o0 || o1 || o2) {
        put3(ctx, 48u, outside);
        return finish();
    }
    if constexpr (!BoxSumInDelaySlot) put3(ctx, 60u, box_sum);

    const V3 point_sum = add(P0, P1);       // r14
    const V3 e = sub(MAX, MIN);             // r8
    const V3 d = sub(P1, P0);               // r12
    const V3 c = sub(box_sum, point_sum);   // r9
    // The four prefixed products of vdot, two of them 0*0; the generic helper starts the sum at +0.
    const auto dot2 = [](float a0, float b0, float a1, float b1) {
        if constexpr (GenericDot) {
            float r = 0.0f;
            r += a0 * b0;
            r += a1 * b1;
            r += 0.0f * 0.0f;
            r += 0.0f * 0.0f;
            return r;
        } else {
            return a0 * b0 + a1 * b1 + 0.0f * 0.0f + 0.0f * 0.0f;
        }
    };
    const float r16 = dot2(e.y, std::fabs(d.z), e.z, std::fabs(d.y));
    const float r48 = dot2(e.z, std::fabs(d.x), e.x, std::fabs(d.z));
    const float r80 = dot2(e.x, std::fabs(d.y), e.y, std::fabs(d.x));
    const float r17 = dot2(c.y, d.z, c.z, -d.y);
    const float r49 = dot2(c.z, d.x, c.x, -d.z);
    const float r81 = dot2(c.x, d.y, c.y, -d.x);
    put3(ctx, 56u, point_sum);
    put3(ctx, 32u, e);
    put3(ctx, 48u, d);
    put3(ctx, 36u, c);
    put3(ctx, 64u, V3{r16, r48, r80});
    put3(ctx, 68u, V3{r17, r49, r81});
    const bool s0 = std::fabs(r17) > r16, s1 = std::fabs(r49) > r48, s2 = std::fabs(r81) > r80;
    set_condition(ctx, 0x37u, (s0 ? 1u : 0u) | (s1 ? 2u : 0u) | (s2 ? 4u : 0u), s0 || s1 || s2, s0 && s1 && s2);
    return finish();
}

inline void test_line_box_088B1780(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return vcs_fast_088B1780(rt, ctx);
    const auto memory = rt.memory().aot_fast_view();
    float p0[4], p1[4], box_min[4], box_max[4];
    load4(memory, ctx.gpr[4], p0);
    load4(memory, ctx.gpr[4] + 16u, p1);
    load4(memory, ctx.gpr[5], box_min);
    load4(memory, ctx.gpr[5] + 16u, box_max);
    ctx.gpr[2] = test_line_box(ctx, p0, p1, box_min, box_max) ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

// R^T (v): the rows of a CMatrix (right, forward, up) dotted with v, as vtfm3.t over M400 sums them (rows 0 and 1
// from +0 over three products, row 2 over four, the last 0*0).
[[nodiscard]] inline V3 inverse_rotate(const float (&rows)[3][4], V3 v) noexcept {
    const auto row = [&v](const float (&r)[4]) {
        float sum = 0.0f;
        sum += r[0] * v.x;
        sum += r[1] * v.y;
        sum += r[2] * v.z;
        return sum;
    };
    float z = row(rows[2]);
    z += 0.0f * 0.0f;
    return {row(rows[0]), row(rows[1]), z};
}

// CCollision::TransformLineAndTestBox (0x088B1820): a0 CColLine* (world), a1 CMatrix*, a2 CColBox*, a3 CColLine* that
// receives the line in the matrix's space (R^T (p - pos), w lanes kept); then the TestLineBox test on it, v0 = 1 when
// the local segment may cut the box.
inline void transform_line_and_test_box_088B1820(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x088B1820u);
    const auto memory = rt.memory().aot_fast_view();
    float p0[4], p1[4], rows[3][4], position[4], box_min[4], box_max[4];
    load4(memory, ctx.gpr[4], p0);
    load4(memory, ctx.gpr[4] + 16u, p1);
    load4(memory, ctx.gpr[5] + 48u, position);
    load4(memory, ctx.gpr[5] + 0u, rows[0]);
    load4(memory, ctx.gpr[5] + 16u, rows[1]);
    load4(memory, ctx.gpr[5] + 32u, rows[2]);
    load4(memory, ctx.gpr[6], box_min);
    load4(memory, ctx.gpr[6] + 16u, box_max);
    put4(ctx, 76u, position);
    put4(ctx, 64u, rows[0]);
    put4(ctx, 68u, rows[1]);
    put4(ctx, 72u, rows[2]);
    const V3 r2 = sub(xyz(p0), xyz(position));
    const V3 r3 = sub(xyz(p1), xyz(position));
    put3(ctx, 8u, r2);
    put3(ctx, 12u, r3);
    const V3 l0 = inverse_rotate(rows, r2), l1 = inverse_rotate(rows, r3);
    const float local0[4]{l0.x, l0.y, l0.z, p0[3]}, local1[4]{l1.x, l1.y, l1.z, p1[3]};
    store4(memory, ctx.gpr[7], local0[0], local0[1], local0[2], local0[3]);
    store4(memory, ctx.gpr[7] + 16u, local1[0], local1[1], local1[2], local1[3]);
    ctx.gpr[2] = test_line_box<false, false>(ctx, local0, local1, box_min, box_max) ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

// Collision_GetTriangleVertices (0x08A9061C): a0 CColTriangle*, a1 CompressedVector array; stores (x, y, z, 0) / 128
// of its vertices at a2, a3 and t0.
inline void get_triangle_vertices_08A9061C(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x08A9061Cu);
    const auto memory = rt.memory().aot_fast_view();
    float a[4], b[4], c[4];
    triangle_vertices(memory, ctx, ctx.gpr[4], ctx.gpr[5], a, b, c);
    store4(memory, ctx.gpr[6], a[0], a[1], a[2], a[3]);
    store4(memory, ctx.gpr[7], b[0], b[1], b[2], b[3]);
    store4(memory, ctx.gpr[8], c[0], c[1], c[2], c[3]);
    ctx.pc = ctx.gpr[31];
}

// Collision_IntersectLineTriangle (0x088B1B74): a0 CColLine* (p0 +0, p1 +0x10), a1/a2/a3 the triangle's vertices
// A, B, C. Plane n = normalize((C-A) x (B-A)), d = n.A; the segment must cross it (exactly one end with n.p > d), and
// the crossing P must be inside the three edges. On a hit it stores (P, p0.w) at t0, (n, d) at t1 and t at t2 and
// returns v0 = 1; otherwise v0 = 0 and no memory is written.
inline void intersect_line_triangle_088B1B74(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x088B1B74u);
    const auto memory = rt.memory().aot_fast_view();
    float p0[4], p1[4], a[4], b[4], c[4];
    load4(memory, ctx.gpr[4], p0);
    load4(memory, ctx.gpr[4] + 16u, p1);
    load4(memory, ctx.gpr[5], a);
    load4(memory, ctx.gpr[6], b);
    load4(memory, ctx.gpr[7], c);
    LineTriangleHit hit{};
    ctx.pc = ctx.gpr[31];
    ctx.gpr[2] = 0u;
    if (!intersect_line_triangle(ctx, p0, p1, a, b, c, hit)) return;
    store4(memory, ctx.gpr[8], hit.point.x, hit.point.y, hit.point.z, p0[3]);
    store4(memory, ctx.gpr[9], hit.normal.x, hit.normal.y, hit.normal.z, hit.plane_distance);
    memory.aot_store32(ctx.gpr[10], std::bit_cast<std::uint32_t>(hit.t));
    ctx.gpr[2] = 1u;
}

// CCollision::ProcessLineTriangle (0x088B18EC): a0 CColLine*, a1 CompressedVector array, a2 CColTriangle*, a3
// CColPoint*, t0 float* mindist. On a hit nearer than *mindist it writes the point (+0), the plane normal (+0x10),
// surfaces/pieces (+0x1c..+0x1f: 0, 0, the triangle's surface, 0) and *mindist = t, and returns v0 = 1; else v0 = 0.
// Its two callees run inline; their temporaries on its stack frame are dead after the return.
template <typename View>
bool process_line_triangle(const View &memory, AllegrexContext &ctx, std::uint32_t line, std::uint32_t vertices,
                           std::uint32_t triangle, std::uint32_t point, std::uint32_t mindist) noexcept {
    float a[4], b[4], c[4], p0[4], p1[4];
    triangle_vertices(memory, ctx, triangle, vertices, a, b, c);
    load4(memory, line, p0);
    load4(memory, line + 16u, p1);
    LineTriangleHit hit{};
    if (!intersect_line_triangle(ctx, p0, p1, a, b, c, hit)) return false;
    const bool nearer = hit.t < std::bit_cast<float>(memory.aot_load32(mindist));  // c.lt.s
    ctx.set_fpu_condition(nearer);
    if (!nearer) return false;
    memory.aot_store32(point + 0u, std::bit_cast<std::uint32_t>(hit.point.x));
    memory.aot_store32(point + 4u, std::bit_cast<std::uint32_t>(hit.point.y));
    memory.aot_store32(point + 8u, std::bit_cast<std::uint32_t>(hit.point.z));
    memory.aot_store32(point + 16u, std::bit_cast<std::uint32_t>(hit.normal.x));
    memory.aot_store32(point + 20u, std::bit_cast<std::uint32_t>(hit.normal.y));
    memory.aot_store32(point + 24u, std::bit_cast<std::uint32_t>(hit.normal.z));
    memory.aot_store8(point + 30u, memory.aot_load8(triangle + 6u));
    memory.aot_store8(point + 31u, 0u);
    memory.aot_store8(point + 28u, 0u);
    memory.aot_store8(point + 29u, 0u);
    memory.aot_store32(mindist, std::bit_cast<std::uint32_t>(hit.t));
    return true;
}

inline void process_line_triangle_088B18EC(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x088B18ECu);
    const auto memory = rt.memory().aot_fast_view();
    const bool hit = process_line_triangle(memory, ctx, ctx.gpr[4], ctx.gpr[5], ctx.gpr[6], ctx.gpr[7], ctx.gpr[8]);
    ctx.gpr[2] = hit ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

}  // namespace psprecomp::collision_native
