#pragma once
// VCSNX (2026-10-17): CCollision::ProcessLineOfSight, native and bit-exact like vcs_collision_natives.hpp. Its box loop
// reached TestLineBox's generated body (same unit, a goto); here it takes the native core. ProcessLineBox and
// ProcessLineSphere keep their own code.

#include "vcs_collision_vertical_line.hpp"

namespace psprecomp::collision_native {

// CCollision::ProcessLineOfSight (0x088B3CEC): a0 CColLine* (model space), a1 CColModel*, a2 CColPoint*, a3 float*
// mindist, t0 ignoreSeeThrough (skips surfaces 7, 8, 12, 16, 31), t1 ignoreShootThrough (8, 12, 16, 31). Tests the
// model's spheres (a NaN centre coordinate is first set to +0, in the model), boxes and triangles (through its triangle
// boxes when it has two or more); stores the nearest distance in *mindist and returns v0 = 1 when it beats it.
inline void process_line_of_sight_088B3CEC(Runtime &rt, AllegrexContext &ctx) {
    if (!vfpu_prefixes_clear(ctx)) return run_generated(rt, ctx, 0x088B3CECu);
    const auto memory = rt.memory().aot_fast_view();
    const std::uint32_t line = ctx.gpr[4], model = ctx.gpr[5], point = ctx.gpr[6], mindist = ctx.gpr[7];
    const bool see_through = (ctx.gpr[8] & 0xFFu) != 0u, shoot_through = (ctx.gpr[9] & 0xFFu) != 0u;
    const std::uint32_t return_address = ctx.gpr[31], caller_sp = ctx.gpr[29];
    // Its 112-byte frame: the local mindist at +0; callees build below it.
    const std::uint32_t frame = caller_sp - 112u, local_mindist = frame;
    ctx.gpr[29] = frame;
    memory.aot_store32(local_mindist, memory.aot_load32(mindist));
    const auto skipped = [&](std::uint32_t surface_address) {
        const std::uint32_t s = memory.aot_load8(surface_address);
        const bool soft = s == 8u || s == 16u || s == 31u || s == 12u;
        return (see_through && (s == 7u || soft)) || (shoot_through && soft);
    };

    for (std::uint32_t i = 0; static_cast<std::int32_t>(i) < static_cast<std::int32_t>(memory.aot_load8(model + 52u));
         ++i) {
        const std::uint32_t sphere = memory.aot_load32(model + 56u) + (i << 5u);
        for (std::uint32_t k = 0; k < 3u; ++k) {  // c.eq.s c, c: a NaN coordinate becomes +0
            const float c = std::bit_cast<float>(memory.aot_load32(sphere + k * 4u));
            if (!(c == c)) memory.aot_store32(sphere + k * 4u, 0u);
        }
        if (skipped(sphere + 16u)) continue;
        ctx.gpr[4] = line;
        ctx.gpr[5] = sphere;
        ctx.gpr[6] = point;
        ctx.gpr[7] = local_mindist;
        ctx.gpr[31] = 0x088B3E98u;
        ctx.pc = 0x088B1554u;
        rt.invoke_native_fast_path(0x088B1554u, ctx);  // CCollision::ProcessLineSphere
    }
    for (std::uint32_t i = 0; static_cast<std::int32_t>(i) < static_cast<std::int32_t>(memory.aot_load16(model + 48u));
         ++i) {
        const std::uint32_t box = memory.aot_load32(model + 64u) + i * 48u;
        if (skipped(box + 32u)) continue;
        ctx.gpr[4] = line;
        ctx.gpr[5] = box;
        ctx.gpr[6] = point;
        ctx.gpr[7] = local_mindist;
        call_generated(rt, ctx, 0x088B3060u);  // CCollision::ProcessLineBox
    }

    const auto triangle = [&](std::uint32_t index) {
        const std::uint32_t entry = memory.aot_load32(model + 76u) + (index << 3u);
        if (skipped(entry + 6u)) return;
        process_line_triangle(memory, ctx, line, memory.aot_load32(model + 72u), entry, point, local_mindist);
    };
    if (memory.aot_load16(model + 50u) != 0u) {
        const std::uint32_t boxes = memory.aot_load8(model + 54u);
        if (static_cast<std::int32_t>(boxes) < 2) {
            for (std::uint32_t k = 0;
                 static_cast<std::int32_t>(k) < static_cast<std::int32_t>(memory.aot_load16(model + 50u)); ++k)
                triangle(k);
        } else {
            for (std::uint32_t j = 0; static_cast<std::int32_t>(j) < static_cast<std::int32_t>(boxes); ++j) {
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
    const bool nearer = std::bit_cast<float>(memory.aot_load32(local_mindist)) <
                        std::bit_cast<float>(memory.aot_load32(mindist));  // c.lt.s
    ctx.set_fpu_condition(nearer);
    if (nearer) memory.aot_store32(mindist, memory.aot_load32(local_mindist));
    ctx.gpr[2] = nearer ? 1u : 0u;
}

}  // namespace psprecomp::collision_native
