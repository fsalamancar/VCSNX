# The scene without discard where it can never fire (native renderer, piece 2, first step)

Date: 2026-10-17. Status: design approved in conversation ("dale, apruebo"); this document awaits the user's review.
Related: `docs/superpowers/specs/2026-10-17-cheaper-post-design.md` (piece 1), `local/notes/perf/task_plan_native.md`
(measurements, "Scene probe 2026-10-17").

## 1. Goal

Take the cost of the alpha test's `discard` off the scene on the Switch GPU without changing a single pixel. The probe
showed that this `discard` costs about 14.6 ms of the 25.4 ms scene: there is one GE fragment shader, it contains the
`discard`, and so every draw loses early depth rejection on NVK, whether its alpha test is on or not.

### User decisions

- **Order (2026-10-17):** piece 1 (post-processing, closed), then piece 2 (the scene).
- **Approach (2026-10-17, "ok"):** first the shader without `discard` where it can never fire; shader specialization
  by draw state (the remaining ~5 ms of probe variant 3) is a later, separate step.
- **Design (2026-10-17, "dale, apruebo"):** the five parts below (variants, the rule, verification, measurement, risks).
- **Standing (2026-10-14):** only invisible GPU changes; no lower resolution. Bloom, antialiasing, sharpen, 4x AF and
  color grading stay.

## 2. Measurements

Scene probe, Switch handheld, 2026-10-17. Build spike/scene-probe 76ca42f (nro 60329bc4), logs in
`local/console-logs/2026-10-17-probe`. Each `[gpu-phases]` window drew the scene with the next of five variants of
`psp_ge.frag`; steady windows of cycles 2-4, GPU ms per frame:

| Variant | Scene | Frame | Frames / 10 s |
|---|---|---|---|
| 0 today | 25.14-25.81 | 33.7-34.5 | 284-289 |
| 1 no `discard` | 10.53-10.87 | 19.4-19.8 | 301 (the game's 30 fps cap; GPU busy 58%) |
| 2 no `discard`, no alpha blending | 10.81-11.03 | 19.3-19.5 | 299-300 |
| 3 minimal shader (texture x colour) | 5.13-5.30 | 13.3-13.6 | 300-301 |
| 4 isotropic sampling (`discard` kept) | 26.39-27.02 | 34.8-35.5 | 274-280 |

Variant 1 is not shippable: real cut-outs (foliage, fences) need their `discard`. Earlier, `[gpu-draws]` (session
gpu-measure, 2026-10-17) showed that every world strip (`0x0115`, 60% of the scene) is alpha-tested.

## 3. Design

### 3.1 Two fragment shaders

`psp_ge.frag` is compiled a second time with `-DVCS_NO_DISCARD`, which removes only the `discard` statement (the rest
of the alpha test becomes dead code and the compiler drops it). Like today's shader, it is built for both
push-constant layouts: `kPspGeNoDiscardFragSpv` (screen-space path) and `kPspGeHwNoDiscardFragSpv`
(`-DVCS_HW_PUSH_LAYOUT`, hardware-transform path). Rules in `cmake/vcsnx_vulkan.cmake`, beside the existing
`kPspGeHwFragSpv` rule. Today's SPIR-V does not change.

`pipeline_key()` gains bit 16, "no discard", so both builders (`get_pipeline`, `get_hw_pipeline`) create and cache a
pipeline per variant; the bit picks the fragment module. Nothing else in the pipeline differs.

### 3.2 The rule: when a draw takes the shader without `discard`

A pure function in `platform/switch/alpha_bound.{hpp,cpp}` (tests in `tests/platform/test_alpha_bound.cpp`):

```
bool alpha_test_never_fails(const AlphaTestInputs &in) noexcept;
```

with the draw's alpha test (enabled, function, reference, mask), its texture function and use-alpha bit, whether it
is textured, a lower bound on its texture alpha and a lower bound on its vertex alpha (both 0-255).

- **Alpha test off:** never fails. These draws (sky, HUD, effects, many props) were only paying for a `discard` they
  could not reach; the result is identical by construction.
- **Alpha test on:** the rule computes a lower bound on the alpha that the shader compares, the same way the shader
  computes it (`apply_texture_function` in `psp_ge.frag`):
  - MODULATE (0), BLEND (2), ADD (4): `use_alpha ? vertex * texture : vertex`;
  - DECAL (1): `vertex`;
  - REPLACE (3): `use_alpha ? texture : vertex`;
  - any other function: `vertex` (the shader leaves the vertex colour);
  - untextured draw: `vertex`.

  Fog, the double-colour bit and the detail texture touch only RGB. The bound is in floating point, lowered by a
  margin of 1/1024 for interpolation and filtering rounding (less than half a step, so the rounding below still lands
  on the right integer), then quantized as the shader does: `floor(clamp(a, 0, 1) * 255 + 0.5)`.
- **The test:** only function GREATER (6) and GEQUAL (7) with mask `0xFF` are proven (`bound > ref`, `bound >= ref`),
  and ALWAYS (1) never fails. NEVER, EQUAL, NOTEQUAL, LESS, LEQUAL and any mask other than `0xFF` keep the `discard`.
- **Anything unknown keeps the `discard`.** The bounds default to 0, which proves nothing for GREATER.

**Why the bounds hold.** Every value the GPU samples is a weighted average of texels with weights that sum to one:
bilinear, trilinear and anisotropic filtering, and the mip levels (built by linear blits of the level above). An
average is never below the smallest value averaged. Address modes are REPEAT or CLAMP_TO_EDGE, never a border colour.
Vertex colours are interpolated with weights that sum to one too. So the texture's minimum texel alpha and the draw's
minimum vertex alpha bound everything the shader can see, give or take rounding, which the margin covers.

### 3.3 The inputs

**Texture minimum alpha.** `TextureEntry` gains `min_alpha` (0-255; default 0, "unknown"). It is computed from the
exact pixels uploaded, in every place an entry gets pixels:

- `ge_gpu_backend_upload_decoded_texture` (the game's decoded texture, and the HD copy taken at upload through
  `texture_replacement_now`);
- the frame-boundary swap-in of the background pipeline (replacements and upscales), from `r.texture.rgba`.

Entries that share pixels through `texture_content` / `texture_alias` share the entry, so they share its value. Any
other source (render targets sampled as textures, the dummy texture) keeps 0. `vcsnx::texture_min_alpha(rgba8)` scans
the alpha bytes once, when the texture is uploaded, not per draw.

**Vertex minimum alpha.** Per draw, from the vertices the backend already has:

- packed `0x0115` (the world strips): the alpha bit (bit 15 of the 5551 colour, byte offset 2 of each 10-byte
  vertex) gives 0 or 255; with affine lighting (`transform_control.z`), each present bit is mapped through the
  shader's `floor(clamp(a * mul.a + add.a, 0, 1) * 255) / 255`;
- generic hardware-transform and screen-space paths: the alpha byte of each `GeGpuVertex::rgba`, with the same
  lighting mapping on the hardware path when it applies.

The scan stops early: once the bound can no longer prove the test (it reached the value that fails), the rest of the
vertices do not matter. Draws whose alpha test is off do not scan at all.

**Where it is decided.** Where the pipeline is chosen today: when each draw is accumulated (`get_pipeline` in
`ge_gpu_backend_accumulate_color_triangles`, `get_hw_pipeline` in the two hardware-transform accumulators). The
texture entry is the one whose descriptor the batch records, so the bound and the image drawn are the same one.

### 3.4 Switches and counters

- `VCSNX_NO_DISCARD=0` turns it off: every draw takes today's shader. Default on. The log says once which path runs
  (`[no-discard] on` / `off`).
- With `VCSNX_PRESENT_PHASES=1`, `[no-discard]` every 10 s: draws without `discard` and with it, split into alpha test
  off, alpha test proven and alpha test kept, plus the CPU time spent on the vertex scans.

## 4. Verification

1. **The rule, against a model of the shader.** `test_alpha_bound` holds a CPU copy of the shader's alpha path
   (texture function, quantization, test with mask). For random states, texel alphas and vertex alphas (and their
   weighted averages, the way the GPU interpolates and filters), whenever `alpha_test_never_fails` says yes, no
   combination may fail the model's test. Named cases: the function and mask table above, reference 0 and 254 and
   255, use-alpha on and off, untextured draws, vertex alpha 0, affine lighting that lowers the alpha.
2. **On real content: `VCSNX_DISCARD_CHECK=1`.** A third shader variant (`-DVCS_DISCARD_CHECK`) replaces the
   `discard` with an atomic increment of a counter in a storage buffer (set 1 of both pipeline layouts, only in this
   mode; needs `fragmentStoresAndAtomics`). Draws classified "without discard" use it; draws that keep the `discard`
   stay as today. Every frame, the counter is read once the frame's fence has signalled; `[discard-check]` reports
   the total every 10 s and names the first frame with a failure. The route must end at 0, on the Mac and on the
   Switch.
3. **The Mac route** with effects (`VCSNX_MAC_INI`), hardware transform on: it completes, `[no-discard] on`, the
   check at 0, and the post compare (`VCSNX_POST_COMPARE=40`) still 40/40.
4. **The Switch:** the usual same-day A/B with one build, A as built and B with `VCSNX_NO_DISCARD=0`: scene and frame
   from `[gpu-phases]`, frames per 10 s, the `[no-discard]` split and the CPU cost of the scans.

## 5. Expected results

Between part and nearly all of variant 1's 14.6 ms, depending on how much of the scene is drawn by draws whose test
is off or proven: the world's opaque textures (buildings, roads) should prove; foliage and fences should not. If most
of the world proves, the GPU frame goes from about 34 to 20-24 ms and the game sits at its 30 fps cap with GPU to
spare. The `[no-discard]` split says how much of the scene it reached.

## 6. Risks

- **More pipelines:** up to twice as many keys, each compiled once (about 20 ms on NVK), so a few more first-time
  hitches when a scene appears. Counted by the existing `[vulkan] ... pipeline N compiled` lines.
- **CPU cost:** the vertex scans run on the GE worker; the counter reports their time. If they cost more than the
  GPU saves at 30 fps, a later step caches the bound per vertex buffer.
- **Batches split:** draws with and without `discard` cannot share a pipeline; the existing batch merging already
  splits on the pipeline.
- **A wrong rule would change the image** (pixels the game meant to cut out would be drawn and would write depth).
  The model test and the check mode exist for that; the rule only ever answers yes when it can prove it.

## 7. Not in this step

- Shader specialization by draw state (texture function, fog, framebuffer format): probe variant 3, ~5 ms, later.
- Proving LESS / LEQUAL tests (they would need an upper bound) and masks other than `0xFF`: only if the counters
  show those draws matter.
- Caching vertex bounds across frames.
