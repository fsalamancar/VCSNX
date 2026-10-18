# Cheaper post-processing, same image (native renderer, part 4, first step)

Date: 2026-10-17. Status: design approved in conversation ("ok", A + B); this document awaits the user's review.
Related: `docs/superpowers/specs/2026-10-17-native-world-renderer-design.md` (part 4 of that decomposition),
`local/notes/perf/task_plan_native.md` (measurements).

## 1. Goal

Make the bloom and the antialiasing pass cheaper on the Switch GPU without changing the image. Today the frame is
bound by the GPU: it is busy 97% of the time and its frame (37.3 ms) is the game's frame. Every millisecond taken off a
post pass comes off the frame.

### User decisions

- **Order (2026-10-17):** "pieza 1" (post-processing), then "pieza 2" (the scene).
- **Fidelity (2026-10-17):** the image may differ from today's by at most 1/255 per channel.
- **Scope (2026-10-17, "ok"):** change A (the glow in three passes) and change B (FXAA's diagonal taps after its early
  exit). Grading fused into the present pass is left for later, because the car reflections read the graded image.
- **Standing (2026-10-14):** only invisible GPU changes; no lower resolution. Bloom, antialiasing, sharpen, 4x AF and
  color grading stay.

## 2. Measurements

Switch handheld, 2026-10-17. Build gpu-measure-1 (commit 3919c45), logs in `local/console-logs/2026-10-17-gpu-measure`.
Console settings: internal 1280x720, SMAA=true (the backend runs its FXAA pass), Sharpen=0.4, AF 4,
SimulateHDR on (threshold 0.80, intensity 0.60), ColorGrading on.

Per frame, steady scene, `[gpu-post]`:

| Pass | ms |
|---|---|
| Glow (quarter resolution) | 5.07-5.12 |
| Glow add (full resolution) | 0.55 |
| FXAA | 3.07-3.16 |
| Grading + sharpen | 2.12-2.15 |
| Barriers and layout transitions between the passes | 0.01 |

Post total: 11.6 ms of a 37.3 ms GPU frame. The scene is 25.7 ms.

## 3. Design

### 3.1 Change A: the glow in three passes

**Today** (`shaders/bloom.frag`), for each glow pixel (i, j) of the quarter-resolution image:

- 25 bilinear taps of the full-resolution frame, at full-resolution coordinates (4i + 2 + 3k, 4j + 2 + 3l), with k and l
  from -2 to 2;
- each tap goes through the bright pass;
- the taps are summed with weights w[k]·w[l] (w = 0.06136, 0.24477, 0.38774, 0.24477, 0.06136);
- the sum is multiplied by the intensity and a tint.

Each tap position lies halfway between two texels on both axes. So a tap is the average of a 2x2 block of texels
starting at texel (4i + 1 + 3k, 4j + 1 + 3l). Call that average, after the bright pass, B(m, n) for the block starting
at (m, n). The glow is then

    glow(i, j) = intensity · tint · Σ_l w[l] · Σ_k w[k] · B(4i + 1 + 3k, 4j + 1 + 3l)

The same sum can be computed in three passes, each with contiguous reads:

1. **Bright pass, full resolution:** B for every block. One bilinear tap per texel, at the same position as today, then
   the bright pass.
2. **Horizontal pass, quarter width × full height:** H(i, n) = Σ_k w[k] · B(4i + 1 + 3k, n). Five exact texel reads
   per output.
3. **Vertical pass, quarter resolution:** glow(i, j) = intensity · tint · Σ_l w[l] · H(i, 4j + 1 + 3l). Five exact
   texel reads per output. This writes the existing glow image, which the add pass reads as today.

The number of reads does not drop. Today there are 25 bilinear taps per glow pixel, about 1.6 per full-resolution
texel, each tap 3 texels from the next. The three passes make about 2.6 reads per full-resolution texel, but the
reads are contiguous, and only one per texel is bilinear. The bet is that the measured 5.1 ms comes from
texture-cache misses, not from the number of reads. Today's 5.76 M bilinear taps would take about 1.2 ms at the
GPU's peak rate, so the measured time is about 4x that. The Switch A/B (§4) settles the bet.

**Edges.** Today's taps can fall outside the frame, and the sampler clamps them to the edge.

- **Left and top:** a tap starting at m < 0 does not equal B(0, ·). B therefore gets a margin of 5 blocks on the left
  and the top: image texel p holds block m = p − 5. It is sampled at full-resolution coordinate p − 4, and the sampler
  clamps exactly as today.
- **Right and bottom:** every block starting at or past the last texel reads the last texel. Clamping the read index to
  the last column or row of B gives the same value.

B is (W + 5) × (H + 5). H is W/4 × (H + 5). The CPU model in §4 checks the edges.

**Formats.** B and H are RGBA16F, so the intermediate sums keep about 11 bits. The glow image keeps today's format.

**Numerics.** The only difference from today is the order of the additions: a separable sum against a 2D loop. After
the glow's 8-bit storage, a pixel can differ by one step where a sum falls on a rounding boundary. That is within the
1/255 bound.

### 3.2 Change B: FXAA reads its diagonal taps after the early exit

`shaders/fxaa.frag` reads 9 taps, then leaves a pixel untouched when the contrast of the center and its four direct
neighbors is low. That early-exit test does not use the four diagonal taps. The change moves those taps after the test.

- **Non-edge pixels:** they read 5 taps instead of 9.
- **Edge pixels:** they read the same 9 taps.

The output is identical bit for bit.

### 3.3 Switches

- `VCSNX_BLOOM_SEPARABLE=0` restores today's glow pass. The new one is the default once verified.
- Change B needs no switch, because its output is identical. The old shader stays available in git history.

### 3.4 Not in this step

- **Grading fused into the present pass:** about −0.5 ms. The reflection source reads the graded image, so this needs
  its own design.
- **The real SMAA:** the console runs FXAA under the SMAA key, and that stays as it is.
- **Compute shaders:** the backend has none yet, and NVK compute on the Switch is untested.
- **The scene:** that is piece 2. The measured lead is world strips with alpha test and blending: 60% of the scene.

## 4. Verification

- **CPU model** (`platform/switch/bloom_model.{hpp,cpp}`, tests in `tests/platform/`). Today's glow and the three-pass
  glow are written in C++ over a float image, including the sampler's clamp-to-edge bilinear and the 8-bit and 16-bit
  storage. On random images, and on images with bright edges and corners, the two outputs differ by at most 1/255 per
  channel. The model fixes the index and margin arithmetic before any shader is written.
- **Mac compare mode** (`VCSNX_POST_COMPARE=N`). On N frames, both glow versions run on the same frame into separate
  images, and both FXAA versions do too. The images are read back and compared on the CPU. The log line
  `[post-compare] frames=N glow_max=.. fxaa_max=..` reports the largest difference per channel, in 1/255 steps. Pass
  criterion: glow_max ≤ 1 and fxaa_max = 0. A failure stops the game with the frame and the pixel.
- **Switch A/B, same day:** `[gpu-post]` from one session with `VCSNX_BLOOM_SEPARABLE=0`, then one with the default.
  The new glow time is the three passes together.

## 5. Expected results

| Pass | Today | Expected |
|---|---|---|
| Glow | 5.1 ms | 1.2-2.0 ms |
| FXAA | 3.1 ms | 1.7-2.1 ms |
| Frame (handheld) | 37.3 ms (~26.8 fps) | 32-33.5 ms (~30-31 fps) |

The glow figure is an estimate. It assumes the passes are limited by texture reads, as the measured rates suggest; the
A/B confirms it.

## 6. Risks

- **The three passes cost more than estimated** (extra writes of B and H, 9.3 MB per frame). `VCSNX_BLOOM_SEPARABLE=0`
  turns the change off, and the A/B decides.
- **RGBA16F attachments on NVK:** support for them is required by Vulkan. If creating them fails, the backend keeps
  today's glow, as it already does when bloom setup fails.
- **A rounding difference larger than one step:** the CPU model and the compare mode catch it before the console.
