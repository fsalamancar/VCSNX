// Upstream's hand edits to its published generated corpus (PSPRecomp f6e7d41, MIT: LICENSE.upstream),
// written by tools/extract_codegen_patches.py. vcsnx_codegen applies them in both modes. Do not edit by hand.
#include "patches.hpp"

namespace vcsnx::codegen {

const std::vector<Patch> &upstream_patches() {
    static const std::vector<Patch> patches = {
        {76u, PatchOp::Include, 0x00000000u, 0u, 0x00000000u, R"VCSNX(#include "vcs_config.hpp"
)VCSNX"},
        {76u, PatchOp::Prelude, 0x00000000u, 0u, 0x00000000u, R"VCSNX(static float get_effective_aspect_ratio(float default_aspect) noexcept {
    const vcs::VcsConfiguration &config = vcs::vcs_configuration();
    if (!config.initialized) return default_aspect;
    const vcs::DisplaySurfaceDimensions output =
        vcs::resolve_display_surface_dimensions(config.display);
    const float aspect = vcs::resolve_widescreen_aspect_ratio(config, output.width, output.height);
    return (aspect > 0.0f) ? aspect : default_aspect;
}
static float widen_horizontal_extent(float native_extent) noexcept {
    const vcs::VcsConfiguration &config = vcs::vcs_configuration();
    if (!config.initialized) return native_extent;
    const vcs::DisplaySurfaceDimensions output =
        vcs::resolve_display_surface_dimensions(config.display);
    return native_extent * vcs::widescreen_stretch_factor(config, output.width, output.height);
}
)VCSNX"},
        {76u, PatchOp::Replace, 0x08934A78u, 24u, 0x08934AD8u, R"VCSNX(    ctx.fpr[13] = get_effective_aspect_ratio(std::bit_cast<float>(ctx.gpr[5]));
    ctx.fpr[12] = widen_horizontal_extent(ctx.fpr[12]);
)VCSNX"},
        {76u, PatchOp::Replace, 0x08934C44u, 3u, 0x08934C50u, R"VCSNX(    ctx.fpr[13] = get_effective_aspect_ratio(std::bit_cast<float>(ctx.gpr[5]));
)VCSNX"},
        {76u, PatchOp::Before, 0x08934C44u, 7u, 0x08934C58u, R"VCSNX(    ctx.fpr[12] = widen_horizontal_extent(ctx.fpr[12]);
)VCSNX"},
        {76u, PatchOp::Replace, 0x08936770u, 17u, 0x089367B4u, R"VCSNX(    ctx.fpr[13] = get_effective_aspect_ratio(std::bit_cast<float>(ctx.gpr[6]));
    ctx.fpr[12] = widen_horizontal_extent(ctx.fpr[12]);
)VCSNX"},
        {76u, PatchOp::Replace, 0x08937E6Cu, 16u, 0x08937EACu, R"VCSNX(    ctx.fpr[13] = get_effective_aspect_ratio(std::bit_cast<float>(ctx.gpr[5]));
    ctx.fpr[12] = widen_horizontal_extent(ctx.fpr[12]);
)VCSNX"},
        {92u, PatchOp::Include, 0x00000000u, 0u, 0x00000000u, R"VCSNX(#include "vcs_config.hpp"
)VCSNX"},
        {92u, PatchOp::Prelude, 0x00000000u, 0u, 0x00000000u, R"VCSNX(static float get_effective_aspect_ratio(float default_aspect) noexcept {
    const vcs::VcsConfiguration &config = vcs::vcs_configuration();
    if (!config.initialized) return default_aspect;
    const vcs::DisplaySurfaceDimensions output =
        vcs::resolve_display_surface_dimensions(config.display);
    const float aspect = vcs::resolve_widescreen_aspect_ratio(config, output.width, output.height);
    return (aspect > 0.0f) ? aspect : default_aspect;
}
)VCSNX"},
        {92u, PatchOp::Replace, 0x08975DA4u, 2u, 0x08975DACu, R"VCSNX(    ctx.fpr[0] = get_effective_aspect_ratio(std::bit_cast<float>(ctx.gpr[4]));
)VCSNX"},
        {98u, PatchOp::Include, 0x00000000u, 0u, 0x00000000u, R"VCSNX(// Camera axes for the mouse and the pad's right stick; see the hook around
// L_0898E098 below.
#include "vcs_camera_input.hpp"
#include "vcs_vehicle_input.hpp"
)VCSNX"},
        {98u, PatchOp::Replace, 0x0898D15Cu, 0u, 0x0898D15Cu, R"VCSNX(    // Vehicle brake / reverse. Stock loads 38 (CPad NewState.SQUARE); same
    // arrangement as the accelerator above, so S brakes in a car and stays
    // plain analog movement on foot.
    {
        vcs::vcs_note_vehicle_control_read();
        std::int16_t brake = static_cast<std::int16_t>(
            aot_mem.aot_load16(ctx.gpr[4] + vcs::vcs_brake_pad_offset()));
        if (brake == 0 && vcs::vcs_host_brake()) brake = 127;
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(brake)));
    }
)VCSNX"},
        {98u, PatchOp::Replace, 0x0898D2F4u, 0u, 0x0898D2F4u, R"VCSNX(    // Vehicle accelerator. Stock loads 42 (CPad NewState.CROSS); the offset is
    // a call so ModernControlScheme can move it to R, and the host key is ORed
    // in so W drives without also sprinting on foot. See vcs_vehicle_input.hpp.
    {
        vcs::vcs_note_vehicle_control_read();
        std::int16_t accelerate = static_cast<std::int16_t>(
            aot_mem.aot_load16(ctx.gpr[4] + vcs::vcs_accelerate_pad_offset()));
        if (accelerate == 0 && vcs::vcs_host_accelerate()) accelerate = 127;
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(accelerate)));
    }
)VCSNX"},
        {98u, PatchOp::Before, 0x0898DE98u, 0u, 0x0898DE98u, R"VCSNX(    // Gun aim X: ThirteenAG's aimX, which prefers the stick the player is
    // already holding and falls back to the second one. The call above is that
    // first stick; when it comes back centred, the mouse takes over.
    if (vcs::vcs_camera_hook_enabled() && ctx.gpr[2] == 0u)
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_x())));
)VCSNX"},
        {98u, PatchOp::Before, 0x0898DEC4u, 0u, 0x0898DEC4u, R"VCSNX(    // Gun aim X: ThirteenAG's aimX, which prefers the stick the player is
    // already holding and falls back to the second one. The call above is that
    // first stick; when it comes back centred, the mouse takes over.
    if (vcs::vcs_camera_hook_enabled() && ctx.gpr[2] == 0u)
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_x())));
)VCSNX"},
        {98u, PatchOp::Before, 0x0898DED4u, 0u, 0x0898DED4u, R"VCSNX(    // Gun aim X: ThirteenAG's aimX, which prefers the stick the player is
    // already holding and falls back to the second one. The call above is that
    // first stick; when it comes back centred, the mouse takes over.
    if (vcs::vcs_camera_hook_enabled() && ctx.gpr[2] == 0u)
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_x())));
)VCSNX"},
        {98u, PatchOp::Before, 0x0898DFA0u, 0u, 0x0898DFA0u, R"VCSNX(    // Gun aim Y; the mirror of the X sites above.
    if (vcs::vcs_camera_hook_enabled() && ctx.gpr[2] == 0u)
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_y())));
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E004u, 0u, 0x0898E004u, R"VCSNX(    // Gun aim Y; the mirror of the X sites above.
    if (vcs::vcs_camera_hook_enabled() && ctx.gpr[2] == 0u)
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_y())));
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E080u, 0u, 0x0898E080u, R"VCSNX(    vcs::vcs_camera_note_site(0u);
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E080u, 4u, 0x0898E090u, R"VCSNX(    // The camera only runs once this counter reaches 7 -- the ramp that makes a
    // held D-pad start panning. A mouse has no ramp, so the hook satisfies the
    // condition by overriding the *loaded value*, not by forcing the branch.
    //
    // The difference matters. Forcing the branch also skips the store on the
    // far side of the next test, and that store is what resets this same
    // counter; without it the camera kept being driven past the point the game
    // stops it, and the overshoot had to be unwound before it answered again --
    // seizing at full pitch. Overriding the register leaves the counter, the
    // reset and every other condition exactly as the game wrote them.
    if (vcs::vcs_camera_hook_enabled()) ctx.gpr[5] = (7u);
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E0A8u, 0u, 0x0898E0A8u, R"VCSNX(    // Taken unconditionally with the hook on: ThirteenAG's beqz -> b at
    // ptr + 0x10, the part of DualAnalogPatch this port had left out.
    //
    // The fall-through calls FindPlayerPed and tests the ped's field at 0x8C4,
    // and one value of it diverts past the stick read entirely. That is a
    // camera that stops answering in particular *player states* rather than at
    // particular angles, which is why the seizing wandered between looking up
    // and looking down, happened on the pad as well as the mouse, and cleared
    // itself after a while. An earlier note here argued the opposite and left
    // the branch alone; the pad reproducing the stall is what ruled that out.
    if (vcs::vcs_camera_hook_enabled()) goto L_0898E104;
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E124u, 0u, 0x0898E124u, R"VCSNX(    vcs::vcs_camera_note_site(1u);
    // Camera X from the host's mouse or right stick, replacing the pad read the
    // game does here. See vcs_camera_axis_x().
    if (vcs::vcs_camera_hook_enabled()) {
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_x())));
        goto L_0898E12C;
    }
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E188u, 0u, 0x0898E188u, R"VCSNX(    vcs::vcs_camera_note_site(2u);
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E188u, 4u, 0x0898E198u, R"VCSNX(    // The Y half of the same ramp; see the X half above.
    if (vcs::vcs_camera_hook_enabled()) ctx.gpr[5] = (7u);
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E1B0u, 0u, 0x0898E1B0u, R"VCSNX(    // The Y counterpart: ThirteenAG's beqz -> b at ptr + 0x118.
    if (vcs::vcs_camera_hook_enabled()) goto L_0898E1BC;
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E1BCu, 1u, 0x0898E1C0u, R"VCSNX(    // Pad Mode. The two branches below skip the camera read unless it is in
    // [0,4); reported so the stall at full upward pitch can be attributed
    // rather than guessed. See vcs_camera_note_mode().
    vcs::vcs_camera_note_mode(static_cast<std::int16_t>(ctx.gpr[16]));
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E1DCu, 0u, 0x0898E1DCu, R"VCSNX(    vcs::vcs_camera_note_site(3u);
    // Camera Y; the mirror of the X read above.
    if (vcs::vcs_camera_hook_enabled()) {
        ctx.gpr[2] = (static_cast<std::uint32_t>(static_cast<std::int32_t>(vcs::vcs_camera_axis_y())));
        goto L_0898E1E4;
    }
)VCSNX"},
        {98u, PatchOp::Before, 0x0898E240u, 0u, 0x0898E240u, R"VCSNX(    vcs::vcs_camera_note_return(static_cast<std::int16_t>(ctx.gpr[2]));
)VCSNX"},
        {102u, PatchOp::Include, 0x00000000u, 0u, 0x00000000u, R"VCSNX(#include "vcs_camera_input.hpp"
)VCSNX"},
        {102u, PatchOp::Before, 0x0899EF6Cu, 0u, 0x0899EF6Cu, R"VCSNX(    // Do not move the game's own +45-degree clamp. Stop only upward input
    // before it, leaving X/yaw and downward recovery untouched. Clearing the
    // accumulated pitch speed prevents one last frame of momentum from carrying
    // the camera into the stock endpoint.
    if (std::bit_cast<float>(aot_mem.aot_load32(ctx.gpr[29] + 1104u)) > 1.0f &&
        ctx.fpr[20] > 0.0f &&
        std::bit_cast<float>(aot_mem.aot_load32(ctx.gpr[20] + 120u)) >=
            vcs::vcs_ped_camera_up_limit_radians()) {
        ctx.fpr[20] = 0.0f;
        aot_mem.aot_store32(ctx.gpr[20] + 292u, 0u);
    }
)VCSNX"},
        {102u, PatchOp::Before, 0x0899F19Cu, 0u, 0x0899F19Cu, R"VCSNX(    // Keep both the persistent pitch and the history target on the safe side
    // without executing the game's stock upper-clamp branch. This is the
    // distinction between moving the freeze to 40 degrees and never entering
    // the problematic 45-degree endpoint at all.
    if (std::bit_cast<float>(aot_mem.aot_load32(ctx.gpr[29] + 1104u)) > 1.0f) {
        const float safe_limit = vcs::vcs_ped_camera_up_limit_radians();
        if (ctx.fpr[24] > safe_limit) ctx.fpr[24] = safe_limit;
        const float pitch =
            std::bit_cast<float>(aot_mem.aot_load32(ctx.gpr[20] + 120u));
        if (pitch > safe_limit) {
            aot_mem.aot_store32(ctx.gpr[20] + 120u,
                                    std::bit_cast<std::uint32_t>(safe_limit));
            aot_mem.aot_store32(ctx.gpr[20] + 292u, 0u);
        }
    }
)VCSNX"},
    };
    return patches;
}

}  // namespace vcsnx::codegen
