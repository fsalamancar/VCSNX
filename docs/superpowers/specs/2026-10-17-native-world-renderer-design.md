# Native renderer, parts 0 and 1: native draw channel and the world map

Date: 2026-10-17. Status: design approved in conversation; this document awaits the user's review.
Related: `docs/superpowers/specs/2026-10-15-native-present-design.md`, `local/notes/perf/task_plan_native.md`.

## 1. Goal

The user wants the game's rendering to run natively on the Switch instead of being emulated: "no quiero que se emule,
quiero que se corra", and "entre más nativo y aprovechando al máximo el hardware de la Switch, mejor".

Today the game's own render functions, which are translated MIPS code, write PSP GE display lists into memory. A CPU
core then reads every command of those lists each frame, decodes the vertices and hands them to Vulkan. The work is
paid twice: once to build the lists and once to take them apart.

This design replaces the game's render functions with native C++ that draws straight into Vulkan, in the style of
re3/reVC, but reading the PSP data formats. This spec covers the first two parts:

- **Part 0:** a native draw channel into the Vulkan backend, plus a tool that compares the image of both paths.
- **Part 1:** the world map, `WorldStream_RenderPass` and everything it calls.

**Image fidelity (user, 2026-10-17): "igual que ahora".** Each stage is validated by comparing frames against the GE
path. The tolerance is the one in §6.

### Non-goals

- Models (part 2), effects and 2D (part 3), bloom and post-processing (part 4). Each gets its own spec.
- Changing how the world looks.
- Changing the effects the user chose (SMAA, Sharpen, 4x AF, bloom, color grading).

## 2. Context and measurements

Measurements are from the Switch in handheld mode on 2026-10-17, build v3 (10 native collision functions), using the
scripted route `tools/bench/route_newgame.pad`.

- **Frame:** 35.35 ms per game frame (26–28 fps).
- **Game code:** 16.09 ms per frame (`tools/timeline_gaps.py`).
- **GPU (handheld, Oct 14–15 measurements):** 27–35 ms for the scene in heavy frames; about 13 ms of post-processing
  (bloom 7.4, SMAA 3.2, grading 2.6).

Share of game-code time spent by the world path (Mac per-function profile, 2026-10-17; names from VCSNX-RE):

| Function | Guest address | Game-code time |
|---|---|---|
| `GeClip_ClipTriangle` (software triangle clipping) | 0x08A08F00 | 3.40% |
| `GeClip_ProcessTriStrip` (splits strips for clipping) | 0x08A09B2C | 1.50% |
| `WorldStream_RenderMesh` (emits one map mesh) | 0x0895A760 | 1.38% |
| `WorldStream_RenderPass` (one layer pass of the map) | 0x08958D28 | 0.95% |

These rows add up to about 7.2% of game-code time, before counting the core that interprets the GE lists. Between
28% and 58% of the PRIMs in a frame repeat the previous frame's command PC, vertex address and vertex bytes (Spike B,
2026-10-15), which shows the map geometry is static and can live in GPU memory.

## 3. Decomposition

| Part | Scope | Order |
|---|---|---|
| 0 | Native draw channel and the image comparison tool | Needed first; nothing can be validated without it. |
| 1 | World map: `WorldStream_RenderPass`, `WorldStream_RenderMesh`, `GeClip_*` | The most expensive and most regular part. |
| 2 | Models: `AtomicDefaultRenderCallBack` (cars, objects, peds with bones) | Next by cost. |
| 3 | Effects and 2D: coronas, shadows, particles, water, HUD, text | Many small functions. |
| 4 | Bloom and post-processing at a lower cost, with the same look | Independent of the native renderer. |

Anything that is not native yet keeps its current GE path. Both paths draw into the same frame, in the order the game
issues them.

## 4. Design

### 4.1 Interception

`WorldStream_RenderPass` (0x08958D28) joins the generator's native table (`tools/vcsnx_codegen/auto_generate.cpp`),
the same mechanism the collision natives use: a jal to it calls `Runtime::invoke_native_fast_path`. Its native body
lives in `vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.{hpp,cpp}`.

The native body does what the original does, except for the GE commands:

- **One marker instead of the GE commands.** It writes one marker into the display list at the game's cursor
  (0x08BC7370), where the original wrote its commands, and advances the cursor past it.
- **A packet instead of the draws.** It records the draws of that pass into a native packet.

`RenderMesh` and the `GeClip_*` functions are no longer reached from this path.

### 4.2 Marker

The marker is a GE `NOP` (command 0x00) carrying a payload: `data = 0x4E0000 | packet_index`, where `packet_index` is
16 bits wide.

- **On the GE side.** `execute_ge_list` already ignores `NOP`. It gains one branch: on a `NOP` with the 0x4E tag, it
  hands the packet to the backend at that position. The packet uses the GE state current at the marker: render target,
  viewport, scissor, fog colour and depth state.
- **Collision check.** The executor counts tagged NOPs that have no packet and logs them, in case the game itself ever
  writes a `NOP` with that payload.

### 4.3 Packet lifetime

The game thread builds the frame and the GE worker reads it later, on another core.

- **Where packets live.** In a ring keyed by GE list id, owned by `vcs_world_renderer`.
- **When they are freed.** When the GE reports that list complete, through the same completion path that releases
  callbacks today. Never earlier.

### 4.4 Geometry in GPU memory

- **Key.** A mesh block (a header plus tri-strips of 10-byte vertices, vertex type 0x115: u8 UV, u16 5551 colour, s16
  XYZ) is keyed by its guest address and a content signature: a hash of its header and vertex bytes.
- **When the signature is computed.** On first sight, and again when the current sector or the fading-in sector
  changes (WorldStream object +0x244 / +0x24C).
- **Upload.** Vertices and indices go once into device-local buffers. The vertex shader decodes the packed format, as
  `psp_ge_hw_packed0115.vert` already does.
- **Eviction.** Blocks are evicted least-recently-used under a fixed budget of 64 MB. The budget is configurable.
- **Fallback.** A block whose header does not parse as expected is drawn through the GE path, for that block only, and
  logged once.

### 4.5 State the native pass computes

These are the values the original computes before emitting its commands:

- **Matrices.** The view matrix relative to the sector origin, and the WORLD matrix of each dynamic mesh (id < 0x20,
  from the instance data).
- **Lighting.** The timecycle ambient colour.
- **Per-strip values.** Texture scale and UV offsets, the animated UV offset, and the Z bias and culling bit (bit 15 of
  the strip's vertex count).
- **Passes and layers.** The layer pass: 0 for layers 0–3, 1 for 4–5, 2 for 6–7 plus the deferred list.
- **Fading.** The fade alpha of the sector fading in.

Textures go through the backend's existing texture cache. The key comes from the raster in the WorldStream texture
table, entries of 12 bytes. Cache identity is unchanged, so HD replacement textures keep working.

### 4.6 Memory side effects kept

The original writes game memory that other code reads. The native pass writes the same values, in the same places:

- the animated UV advance (+0x5C4 / +0x5C8, +0.05 cyclic);
- the WORLD matrix commands of each dynamic mesh (12 × 0x3B at mesh +0x10);
- the half-float centres (+4..+8);
- the display-list cursor.

The vertex pool cursor (0x08BC737C), which `GeClip` lowers, is the one open question; see §9.

### 4.7 Using the GPU well

- **Specialised pipelines.** Pipelines are specialised per material state instead of using the generic
  `psp_ge.frag`. The state is texture function, use-alpha, double colour, alpha-test function, fog and framebuffer
  format. Vulkan specialization constants carry it, and the shader is the same source with branches folded.
- **Early-Z.** It is enabled for draws whose alpha test cannot discard: alpha test off or function "always".
- **Batching.** Consecutive strips with the same texture and state become one draw. They are joined as triangle lists
  with indices, in their original order, so blending is unchanged.
- **Clipping.** The GPU clips; `GeClip_*` no longer runs on the CPU.

### 4.8 Switches

- `VCSNX_NATIVE_WORLD=1|0` selects the native pass or the current path, with no rebuild. The default is 1 once part 1
  passes its validation.
- `VCSNX_NATIVE_WORLD_COMPARE=N` turns on the comparison mode of §6 for N frames.

## 5. Data flow

1. The game calls `WorldStream_RenderPass` for each pass. The native body updates the side effects (§4.6), collects
   the pass's draws (mesh block, strips, state) into a packet and writes the marker into the display list.
2. The game queues the list as usual.
3. On its own core, the GE worker executes the list. On the marker it calls `ge_gpu_backend_submit_native_packet` (new)
   with the packet and the current GE state.
4. The backend records the packet's draws into the frame at that point, reading geometry from resident buffers and
   choosing specialised pipelines.

## 6. Validation

### Image comparison (part 0's tool)

- **What runs.** With `VCSNX_NATIVE_WORLD_COMPARE=N`, on N sampled frames the original generated `WorldStream_RenderPass`
  runs and emits its GE commands, and the native pass records its packet.
- **Where it draws.** Markers bracket both, and the backend draws each one into its own offscreen image. Both images
  start from the same cleared colour and depth.
- **What it logs.** It compares the two images pixel by pixel and logs `[native-compare]` with the worst difference and
  where it is: mesh block and pixel.
- **What shows on screen.** The image on screen is the GE path's.

### Pass criterion

- **Anywhere in the image:** at most 1/255 difference per channel.
- **Within 1 pixel of a clipping edge (the near plane and the screen borders):** at most 2/255.
- **Anything larger fails.**

The margin exists because GPU clipping and the GPU shader compiler can round differently from the current path.
Bit-identical output is not a realistic target here.

### Tests without the game

These go in `tests/platform/` or the vendor tests, in the style of the existing ones:

- the mesh block parser (strips, texture ids, flags, boxes);
- the 0x115 vertex decode;
- the derivation of pipeline state from GE state words;
- the marker encode and decode;
- packet lifetime.

### Measurements

Always A/B on the same day and with the same build. On 2026-10-17 the console ran ~3 ms per frame slower than on
2026-10-15 for the same build.

- **How.** Run the scripted route with `VCSNX_NATIVE_WORLD=0`, then with `=1`.
- **What to compare:**
  - game code per frame (`timeline_gaps.py`);
  - GE worker time (`ge_ms` and the GE phases);
  - GPU scene time (GPU phases);
  - fps.

## 7. Expected results

Handheld estimates from this week's measurements, to be confirmed stage by stage:

| Stage | What drops | Frame time (handheld) |
|---|---|---|
| Today (v3) | — | 35–38 ms → 26–28 fps |
| Parts 0+1 | game code −1 to −1.5 ms; GE worker −30 to −50%; GPU −2 to −4 ms | 31–35 ms → 28–32 fps |
| + part 4 | GPU −8 to −10 ms | 26–30 ms → 33–38 fps |
| + parts 2 and 3 | GE worker nearly gone; GPU lower through specialised pipelines and batching | 20–25 ms → 40–50 fps |
| 60 fps (16.7 ms) | GPU and CPU each under 16.7 ms | likely docked; handheld may need dynamic resolution |

## 8. Risks and failure handling

- **Streaming.** The signature (§4.4) catches reloaded blocks. Eviction works under a budget, so memory stays bounded.
- **Odd meshes.** They fall back to the GE path per block (§4.4).
- **Offscreen passes.** When the world is drawn to another target (reflections or prepasses), the marker uses the GE
  render target current at that point, as the GE path does.
- **Threads.** Packets live until their list completes (§4.3).
- **On the console:**
  - `VCSNX_NATIVE_WORLD=0` turns the native pass off;
  - the crash log keeps working;
  - each build is validated on the Mac first (comparison mode plus the route) and then A/B on the Switch.

## 9. Open questions

1. **Vertex pool cursor.** `GeClip` lowers the vertex pool top (0x08BC737C). Does any later code in the frame depend on
   where that cursor ends? Check by running the comparison mode with a watch on that word.
2. **Callers of `RenderPass`.** Which callers draw the world to targets other than the main framebuffer, and with
   which layers? Check by logging the GE render target at each marker during the route.
3. **The deferred list.** Where does pass 2 draw its deferred list (layers 6–7 plus deferred) in the frame order?
   Check from the marker positions.
