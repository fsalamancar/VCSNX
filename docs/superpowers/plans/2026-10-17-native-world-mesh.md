# Native world mesh emission (native renderer, plan 1) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make `WorldStream_RenderMesh` (0x0895A760) native and stop the CPU software clipping (`GeClip_*`). Together
they are about 6.3% of the game-code time, out of the 7.2% the world path costs.

**Architecture:** A pure module (`platform/switch/world_mesh.*`) reproduces, word for word, the GE commands
`RenderMesh` writes for each strip. A strip whose box crosses the view planes is drawn whole and the GPU clips it,
instead of calling `GeClip_ProcessTriStrip`. A host entry (`vcs_world_renderer.hpp`) joins the generator's native
table, reads guest memory and the VFPU registers that `RenderPass` set up, and writes at the game's display-list
cursor. A compare mode runs the generated original first and checks the native words against it.

**Tech Stack:** C++20, CMake/Ninja, VCSNX tests (`tests/platform`, `vcsnx_test::run`), Mac bench
(`tools/run_mac.sh`, `tools/bench/route_newgame.pad`), Switch devkitA64 (`DEVKITPRO=/opt/devkitpro`), DBI FTP.

**Spec:** `docs/superpowers/specs/2026-10-17-native-world-renderer-design.md` (bb2d484).

**Ruling (plan vs spec):** The spec's part 1 ends with a marker and resident GPU geometry. This plan delivers the
game-side half first, which is most of the CPU cost:

- `RenderMesh` becomes native.
- Software clipping is gone.
- The native emitter still writes GE state words for each strip.

Plan 2 replaces those words with the spec's marker and packets, adds resident geometry, specialised pipelines and
early-Z, and brings the image comparison tool. That order lets each build be measured on its own. The cost if wrong:
the GE worker gain waits until plan 2.

## Global Constraints

- **Image:** "igual que ahora" (user, 2026-10-17). The only allowed difference is where a strip used to be software
  clipped.
- **Bit-exactness:** float operations follow the generated code's order. Host code builds with `-ffp-contract=off`.
- **Switch:** `VCSNX_NATIVE_WORLD=1|0` selects the native path or the original, with no rebuild. The default stays 0
  until Task 5 passes.
- **Measurement:** A/B on the same day with the same build.
- **Commits:** Conventional Commits. Each message ends with:

  ```
  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
  Claude-Session: https://claude.ai/code/session_011rkqf9zKcPYjhcat8vGiG9
  ```
- **Builds:** collision work in progress lives uncommitted on this branch (`perf/native-collision`). Commit only the
  files a task names.

## Review Focus

1. **Bad strip counts.** A mesh block whose strip count is 0, negative or huge must make `parse_block` return
   `std::nullopt` and the host fall back to the generated code. It must never read past the block. Test: Task 1 step 1,
   case "rejects counts".
2. **Raster pointer is 0.** A texture entry with raster 0 must emit exactly one `0x1E000000` and no CALL. Test: Task 2,
   case "missing raster".
3. **Animated mode 3.** Mode 3 on either axis must emit zero UV offsets and still the ambient word, without marking
   the UV as changed. Test: Task 2, case "mode 3".
4. **Texture list not built yet.** Entry +4 is 0 the first time a texture is seen. The emitter must ask for the list
   once and CALL the address it gets back; the host allocates it through the game's allocator and stores it at
   entry+4. Test: Task 2, case "uncached list".
5. **Pending VFPU prefix at entry.** Run the generated body, as the other natives do. Test: Task 4 step 1, prefix
   case.

---

## File Structure

| File | Responsibility |
|---|---|
| `platform/switch/world_mesh.hpp/.cpp` (new) | Pure: parse a mesh block; build a texture's GE list words; emit a mesh's GE words. No runtime types. |
| `tests/platform/test_world_mesh.cpp` (new) | Unit tests over a fake guest memory. |
| `vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp` (new) | Host entry for 0x0895A760: guest reader, emitter over the cursor, texture-list allocation, box classifier from the VFPU, compare mode. |
| `vendor/vcs-recomp/profiles/vcs/host/vcs_native_fast_paths.cpp` | Register 0x0895A760 behind `VCSNX_NATIVE_WORLD`. |
| `tools/vcsnx_codegen/auto_generate.cpp` | Add 0x0895A760 to `native_targets`. |
| `cmake/vcsnx_game.cmake`, `cmake/vcsnx_tests.cmake` | Add the new sources and test. |

Guest facts used below, read from the game (VCSNX-RE; decompilation of 0x0895A760):

- **Display-list cursor:** global 0x08BC7370 (a pointer).
- **Cached BASE value:** 0x08BC7384.
- **Viewport Z base:** float at 0x08BC7380.
- **Default ambient:** 0x08BB408C.
- **TSLOPE factor:** float at 0x08BB3E3C.
- **Clip threshold:** float at 0x08BB3E38.
- **Timecycle ambient:** float at `*(u32*)0x08BAC1D0 + 0x2B80`.
- **Texture-list heap:** 0x08BC7230.
- **Allocator:** 0x08ABE57C (a0 = heap, a1 = bytes → v0 = address).

WorldStream object (a0):

- texture table at `**(ws+0x18)`, with entries of 12 B: raster at +0 and cached list at +4;
- Z bias float at +0x5BC;
- bias flag byte at +0x5C0;
- animated UV floats at +0x5C4 and +0x5C8.

Mesh block (a1):

- `int n` at +0;
- n strip headers of 24 B from +8:
  - u16 texture id at +0 (0xFFFF = none);
  - s16 count at +2 (bit 15 = depth bias and culling);
  - 2 × half UV scale at +4 and +6;
  - s16 box at +0xC..+0x16;
- vertices from +8 + 24·n, 10 B each (vtype 0x115).

---

### Task 1: Mesh block parser and texture list words

**Files:**
- Create: `platform/switch/world_mesh.hpp`, `platform/switch/world_mesh.cpp`
- Create: `tests/platform/test_world_mesh.cpp`
- Modify: `cmake/vcsnx_tests.cmake` (after the `test_native_check` line), `cmake/vcsnx_game.cmake` (sources list, after `native_check.cpp`)

**Interfaces:**
- Produces:
  - `struct vcsnx::world::GuestReader` (virtual `u8/u16/u32(address)`);
  - `struct Strip { std::uint32_t header; std::uint16_t texture; std::uint16_t count; bool depth_bias; std::uint16_t scale_u_half; std::uint16_t scale_v_half; std::uint32_t vertices; }`;
  - `std::optional<std::vector<Strip>> parse_block(const GuestReader&, std::uint32_t block, std::uint32_t max_strips = 4096)`;
  - `std::vector<std::uint32_t> texture_list_words(std::uint8_t format_byte, std::uint8_t size_byte, std::uint32_t address_word)`.

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/platform/test_world_mesh.cpp
// The world mesh emitter's pure parts (platform/switch/world_mesh.hpp), over a fake guest memory.
#include "world_mesh.hpp"
#include "test_support.hpp"

#include <map>

namespace {

struct FakeMemory final : vcsnx::world::GuestReader {
    std::map<std::uint32_t, std::uint8_t> bytes;
    void put8(std::uint32_t a, std::uint8_t v) { bytes[a] = v; }
    void put16(std::uint32_t a, std::uint16_t v) { put8(a, v & 0xFF); put8(a + 1, v >> 8); }
    void put32(std::uint32_t a, std::uint32_t v) { put16(a, v & 0xFFFF); put16(a + 2, v >> 16); }
    std::uint8_t u8(std::uint32_t a) const override { auto f = bytes.find(a); return f == bytes.end() ? 0 : f->second; }
    std::uint16_t u16(std::uint32_t a) const override { return u8(a) | (u8(a + 1) << 8); }
    std::uint32_t u32(std::uint32_t a) const override { return u16(a) | (static_cast<std::uint32_t>(u16(a + 2)) << 16); }
};

constexpr std::uint32_t kBlock = 0x09000000u;

void put_strip(FakeMemory &m, std::uint32_t index, std::uint16_t texture, std::uint16_t count, bool bias) {
    const std::uint32_t h = kBlock + 8u + index * 24u;
    m.put16(h, texture);
    m.put16(h + 2u, static_cast<std::uint16_t>(count | (bias ? 0x8000u : 0u)));
    m.put16(h + 4u, 0x3C00u);  // 1.0 half
    m.put16(h + 6u, 0x4000u);  // 2.0 half
}

}  // namespace

int main() {
    using vcsnx_test::require;
    using namespace vcsnx::world;
    return vcsnx_test::run({
        {"parses strips and their vertex ranges", [] {
             FakeMemory m;
             m.put32(kBlock, 2u);
             put_strip(m, 0, 7, 4, false);
             put_strip(m, 1, 0xFFFF, 3, true);
             const auto strips = parse_block(m, kBlock);
             require(strips && strips->size() == 2u, "two strips");
             require((*strips)[0].vertices == kBlock + 8u + 48u, "first vertices after the headers");
             require((*strips)[1].vertices == kBlock + 8u + 48u + 40u, "second after 4 x 10 B");
             require((*strips)[1].depth_bias && (*strips)[1].count == 3u && (*strips)[1].texture == 0xFFFFu, "flags");
             require((*strips)[0].scale_u_half == 0x3C00u && (*strips)[0].scale_v_half == 0x4000u, "uv scale");
         }},
        {"rejects counts", [] {
             FakeMemory m;
             m.put32(kBlock, 0u);
             require(!parse_block(m, kBlock), "zero strips");
             m.put32(kBlock, 0xFFFFFFFFu);
             require(!parse_block(m, kBlock), "negative");
             m.put32(kBlock, 5000u);
             require(!parse_block(m, kBlock), "more than the limit");
         }},
        {"texture list for an 8-bit 64x32 texture with one level", [] {
             // format byte: levels-1 = 0 (bits 4-6), format 5 (bits 0-2); size byte: w log2 6, h log2 5.
             const auto w = texture_list_words(0x05u, 0x56u, 0x04123450u);
             require(w.size() == 13u, "13 words");
             require(w[0] == 0x1E000001u && w[1] == 0xC2000001u && w[2] == 0xC3000005u, "TME, TMODE, TPSM");
             require(w[3] == 0xC7000000u && w[4] == 0xC500FF03u, "filter word, CLUT mode");
             require(w[5] == 0xA0123450u, "TBP0 low 24 bits");
             require(w[6] == 0xA8040040u, "TBW0 = 64 with the high address bits");
             require(w[7] == 0xB8000506u, "TSIZE0 = w 6, h 5");
             require(w[8] == (0xB0000000u | ((0x04123450u + 64u * 32u) & 0xFFFFFFu)), "CBP after the level");
             require(w[9] == 0xB1040000u && w[10] == 0xC4000020u, "CBW high bits, CLOAD 256 colours");
             require(w[11] == 0xCB000000u && w[12] == 0x0B000000u, "TFLUSH, RET");
         }},
        {"texture list for a 4-bit texture halves the row bytes", [] {
             const auto w = texture_list_words(0x04u, 0x55u, 0x04000000u);  // 32x32, 4-bit
             require(w[6] == 0xA8040020u, "TBW0 = 32 texels (16 bytes x 2)");
             require(w[8] == (0xB0000000u | (16u * 32u)), "CLUT after 16 B x 32 rows");
             require(w[10] == 0xC4000002u, "CLOAD 16 colours");
         }},
    });
}
```

- [ ] **Step 2: Register the test and run it to see it fail**

In `cmake/vcsnx_tests.cmake`, add after the `test_native_check` line:

```cmake
vcsnx_add_test(test_world_mesh tests/platform/test_world_mesh.cpp platform/switch/world_mesh.cpp)
```

Run: `cmake --build build/mac --target test_world_mesh 2>&1 | grep -E "error" | head -3`
Expected: FAIL, because `world_mesh.hpp` is not found.

- [ ] **Step 3: Write the header and the parser and list builder**

```cpp
// platform/switch/world_mesh.hpp
#pragma once
// Native WorldStream_RenderMesh (0x0895A760), the pure part: the GE words the game writes for one map mesh
// (docs/superpowers/specs/2026-10-17-native-world-renderer-design.md). No runtime types: guest memory comes in
// through GuestReader and the words go out through Emitter.

#include <cstdint>
#include <optional>
#include <vector>

namespace vcsnx::world {

struct GuestReader {
    virtual ~GuestReader() = default;
    [[nodiscard]] virtual std::uint8_t u8(std::uint32_t address) const = 0;
    [[nodiscard]] virtual std::uint16_t u16(std::uint32_t address) const = 0;
    [[nodiscard]] virtual std::uint32_t u32(std::uint32_t address) const = 0;
};

// One tri-strip of a mesh block: header (24 B) and where its 10-byte vertices start.
struct Strip {
    std::uint32_t header{};
    std::uint16_t texture{};      // 0xFFFF = untextured
    std::uint16_t count{};        // vertices
    bool depth_bias{};            // bit 15 of the count: viewport Z bias and back-face culling
    std::uint16_t scale_u_half{}; // UV scale, half floats
    std::uint16_t scale_v_half{};
    std::uint32_t vertices{};
};

// Strip headers start at +8 (int n at +0); vertices follow the n headers. nullopt for n <= 0 or n > max_strips.
[[nodiscard]] std::optional<std::vector<Strip>> parse_block(const GuestReader &memory, std::uint32_t block,
                                                            std::uint32_t max_strips = 4096u);

// The GE list RenderMesh builds once per texture and CALLs: TME on, TMODE, TPSM, filter, CLUT mode, one
// TBP/TBW/TSIZE triple per mip level, CLUT address right after the levels, CLOAD, TFLUSH, RET.
[[nodiscard]] std::vector<std::uint32_t> texture_list_words(std::uint8_t format_byte, std::uint8_t size_byte,
                                                            std::uint32_t address_word);

}  // namespace vcsnx::world
```

```cpp
// platform/switch/world_mesh.cpp
#include "world_mesh.hpp"

namespace vcsnx::world {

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
                (raw_count & 0x8000u) != 0u, memory.u16(header + 4u), memory.u16(header + 6u), vertices};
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

}  // namespace vcsnx::world
```

Add `"${VCSNX_PLATFORM_DIR}/world_mesh.cpp"` to `cmake/vcsnx_game.cmake`, after the `native_check.cpp` line.

- [ ] **Step 4: Run the tests to see them pass**

Run: `cmake --build build/mac --target test_world_mesh && build/mac/bin/test_world_mesh`
Expected: four `ok` lines.

- [ ] **Step 5: Commit**

```bash
git add platform/switch/world_mesh.hpp platform/switch/world_mesh.cpp tests/platform/test_world_mesh.cpp cmake/vcsnx_tests.cmake cmake/vcsnx_game.cmake
git commit -m "feat(world): parse map mesh blocks and build their texture GE lists

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_011rkqf9zKcPYjhcat8vGiG9"
```

Note: `cmake/vcsnx_game.cmake` also carries this branch's uncommitted `native_check.cpp` line. Stage that hunk too,
or commit Task 1 after the collision work is committed. Ask the user which.

---

### Task 2: The mesh emitter (GE words for one mesh)

**Files:**
- Modify: `platform/switch/world_mesh.hpp`, `platform/switch/world_mesh.cpp`
- Modify: `tests/platform/test_world_mesh.cpp`

**Interfaces:**
- Consumes: `Strip`, `parse_block`, `GuestReader` (Task 1).
- Produces:
  - `enum class BoxClass { Culled, Inside, Crossing }`;
  - `struct MeshParams` and `struct MeshResult`, as below;
  - `struct Emitter { virtual void word(std::uint32_t) = 0; virtual std::uint32_t texture_list(std::uint32_t entry, std::uint32_t raster) = 0; }`;
  - `MeshResult emit_mesh(const GuestReader&, const MeshParams&, const std::vector<Strip>&, std::uint32_t vertex_base, Emitter&)`.

- [ ] **Step 1: Write the failing tests**

Add to `tests/platform/test_world_mesh.cpp`:

- a `RecordingEmitter` whose `word()` appends to `std::vector<std::uint32_t>` and whose `texture_list()` returns
  `0x08C00000u + entry` and counts calls;
- a helper `MeshParams params()` with:
  - `mode = 0`, `tslope_factor = 1.0f`, `lod_scalar = 1.0f`;
  - `distance_scalar = 0.0f`, `clip_threshold = 1.0f`;
  - `default_ambient = 0x808080u`, `timecycle_ambient = 0.5f`;
  - `viewport_z = 100.0f`, `z_bias = 1.0f`;
  - `uv_anim_u = 0.25f`, `uv_anim_v = 0.75f`;
  - `base_cache = 0u`, `classify = nullptr`, `world_stream = 0x08D00000u`.

The texture table lives at `**(ws + 0x18)`. Put a pointer at `ws + 0x18` to `0x08D10000`, and at `0x08D10000` the
table base `0x08D20000`.

Cases:

- **untextured mode 0:** for one strip `{texture 0xFFFF, count 4}`, the words are, in order:
  1. `0x12000115`;
  2. BASE `0x10000000 | ((vb & 0x0F000000) >> 8)`;
  3. VADDR `0x01000000 | (vb & 0xFFFFFF)`;
  4. TEXSCALE U `0x48000000 | (bits(1.0f) >> 8)` and TEXSCALE V `0x49000000 | (bits(2.0f) >> 8)`;
  5. `0x1E000000`;
  6. PRIM `0x04040004`.

  The result has `v0 == false`.
- **missing raster:** the texture entry's raster is 0. One `0x1E000000`, and no CALL word (no word with top byte
  0x0A).
- **textured, cached list:** the raster at entry+0 has its +4 word with anim bits 0, and entry+4 holds the list
  `0x08C12340`. Expected after TEXSCALE:
  1. TSLOPE `0xD0000000 | (bits(1.0f * 1.0f) >> 8)`;
  2. `0x4A000000`, `0x4B000000`;
  3. BASE `0x10000000 | ((0x08C12340 & 0x0F000000) >> 8)`, only if it differs from the mode-0 BASE: here it does,
     since vb is 0x09…;
  4. CALL `0x0A000000 | (0x08C12340 & 0xFFFFFF)`;
  5. PRIM.

  `texture_list()` is not called.
- **uncached list:** like "textured, cached list", but entry+4 is 0:
  - `texture_list()` is called exactly once, for the first strip;
  - the CALL word is `0x0A000000 | ((0x08C00000 + entry) & 0xFFFFFF)`;
  - a second strip with the same texture id writes no second CALL.
- **mode 3:** anim bits `0b1100` (U mode 3):
  1. `0x4A000000`, `0x4B000000`;
  2. ambient `0x5C000000 | (127 * 0x10101)` (0.5 × 255 = 127.5 → 127);
  3. the restore at the end: `0x5C808080`.

  The result has `v0 == true` (ambient changed), and no trailing `0x4A`/`0x4B` pair.
- **depth bias:** one biased strip:
  - before PRIM: `0x47000000 | (bits(100.0f + 1.0f + 2.0f) >> 8)`, then `0x1D000001`;
  - after it: `0x47000000 | (bits(100.0f + 1.0f) >> 8)`, then `0x1D000000`;
  - `MeshResult::bias_flag` is `0`, and `bias_flag_written` is true.
- **clip mode:** `mode = 1`, `distance_scalar = 2.0f` (> threshold), and a classifier returning Culled, Inside and
  Crossing for 3 strips:
  - the culled strip writes no VTYPE/PRIM;
  - Inside and Crossing each write `0x12000115`, BASE, VADDR (that strip's vertices) and PRIM;
  - `crossing == 1`.

- [ ] **Step 2: Run them to see them fail**

Run: `cmake --build build/mac --target test_world_mesh 2>&1 | grep error | head -3`
Expected: FAIL, because `emit_mesh` is not declared.

- [ ] **Step 3: Add the emitter**

Header additions:

```cpp
enum class BoxClass { Culled, Inside, Crossing };

// What RenderMesh reads besides the block (guest globals, WorldStream fields and VFPU scalars at the call).
struct MeshParams {
    std::uint32_t world_stream{};    // a0
    std::uint32_t mode{};            // a2 & 0xFF: 0 = no per-strip test
    float tslope_factor{};           // 0x08BB3E3C
    float lod_scalar{};              // VFPU scalar the game calls V39
    float distance_scalar{};         // VFPU scalar V3D
    float clip_threshold{};          // 0x08BB3E38
    std::uint32_t default_ambient{}; // 0x08BB408C
    float timecycle_ambient{};       // *(*(u32*)0x08BAC1D0 + 0x2B80)
    float viewport_z{};              // 0x08BC7380
    float z_bias{};                  // ws+0x5BC
    float uv_anim_u{};               // ws+0x5C4
    float uv_anim_v{};               // ws+0x5C8
    std::uint32_t base_cache{};      // 0x08BC7384 at entry
    BoxClass (*classify)(const Strip &, void *){};  // used when mode != 0 and distance_scalar > clip_threshold
    void *classify_context{};
};

struct MeshResult {
    bool v0{};                  // the UV offset or the ambient changed (the output cannot be cached)
    std::uint32_t base_cache{}; // value to leave in 0x08BC7384
    bool bias_flag_written{};
    std::uint8_t bias_flag{};   // value to leave in ws+0x5C0 when written
    std::uint32_t crossing{};   // strips the original would have software-clipped
};

struct Emitter {
    virtual ~Emitter() = default;
    virtual void word(std::uint32_t value) = 0;
    // Builds and stores the texture's GE list (entry+4) and returns its address.
    virtual std::uint32_t texture_list(std::uint32_t entry, std::uint32_t raster) = 0;
};

// The words RenderMesh writes for `strips`, except that a strip whose box crosses the view planes is drawn whole
// (the GPU clips) where the original called GeClip_ProcessTriStrip.
MeshResult emit_mesh(const GuestReader &memory, const MeshParams &p, const std::vector<Strip> &strips,
                     std::uint32_t vertex_base, Emitter &out);
```

Implementation, added to `world_mesh.cpp`. It needs `#include <bit>`, plus a half-to-float helper. The helper must
match the runtime's vh2f: copy `AllegrexContext::vfpu_expand_half_bits` (in
`vendor/vcs-recomp/include/psprecomp/allegrex_context.hpp`) into an anonymous namespace as `half_to_float`.

```cpp
namespace {
std::uint32_t ge_float(float value) { return std::bit_cast<std::uint32_t>(value) >> 8u; }
}  // namespace

MeshResult emit_mesh(const GuestReader &memory, const MeshParams &p, const std::vector<Strip> &strips,
                     std::uint32_t vertex_base, Emitter &out) {
    MeshResult r{};
    std::uint32_t base_bits = 0u;
    r.base_cache = p.base_cache;
    if (p.mode == 0u) {
        out.word(0x12000115u);
        base_bits = vertex_base & 0x0F000000u;
        r.base_cache = base_bits >> 8u;
        out.word(r.base_cache | 0x10000000u);
        out.word((vertex_base & 0x00FFFFFFu) | 0x01000000u);
    }
    std::uint32_t last_texture = 0xFFFFFFFFu, last_anim = 0xFFFFFFFFu;
    float scale_u = 0.0f, scale_v = 0.0f;
    bool uv_changed = false, ambient_changed = false;
    for (const Strip &s : strips) {
        const float su = half_to_float(s.scale_u_half), sv = half_to_float(s.scale_v_half);
        if (scale_u != su) { out.word(ge_float(su) | 0x48000000u); scale_u = su; }
        if (scale_v != sv) { out.word(ge_float(sv) | 0x49000000u); scale_v = sv; }
        if (s.texture != last_texture) {
            if (ambient_changed) out.word(p.default_ambient | 0x5C000000u);
            last_texture = s.texture;
            const std::uint32_t entry = s.texture == 0xFFFFu
                ? 0u : memory.u32(memory.u32(p.world_stream + 0x18u)) + s.texture * 12u;
            const std::uint32_t raster = entry == 0u ? 0u : memory.u32(entry);
            if (raster == 0u) {
                out.word(0x1E000000u);
            } else {
                out.word(ge_float(p.tslope_factor * p.lod_scalar) | 0xD0000000u);
                const std::uint32_t anim = memory.u32(raster + 4u) & 0xFu;
                if (anim != last_anim) {
                    if (anim == 0u) {
                        out.word(0x4A000000u);
                        out.word(0x4B000000u);
                    } else {
                        const std::uint32_t mode_u = anim >> 2u, mode_v = anim & 3u;
                        float off_u = 0.0f, off_v = 0.0f;
                        if (mode_u == 1u) off_u = p.uv_anim_u;
                        if (mode_v == 1u) off_v = p.uv_anim_v;
                        if (mode_u == 2u) off_u = static_cast<float>(static_cast<std::int32_t>(p.uv_anim_u * 2.0f)) * 0.25f;
                        if (mode_v == 2u) off_v = static_cast<float>(static_cast<std::int32_t>(p.uv_anim_v * 2.0f)) * 0.25f;
                        if (mode_u == 3u || mode_v == 3u) {
                            out.word(0x4A000000u);
                            out.word(0x4B000000u);
                        } else {
                            out.word(ge_float(off_u) | 0x4A000000u);
                            out.word(ge_float(off_v) | 0x4B000000u);
                            uv_changed = true;
                        }
                        const auto level = static_cast<std::int32_t>(p.timecycle_ambient * 255.0f);
                        const std::int32_t clamped = level < 0 ? 0 : (level > 0xFF ? 0xFF : level);
                        out.word(static_cast<std::uint32_t>(clamped) * 0x10101u | 0x5C000000u);
                        ambient_changed = true;
                    }
                    last_anim = anim;
                }
                std::uint32_t list = memory.u32(entry + 4u);
                if (list == 0u) list = out.texture_list(entry, raster);
                const std::uint32_t high = list & 0x0F000000u;
                if (p.mode != 0u || high != base_bits) {
                    r.base_cache = high >> 8u;
                    out.word(r.base_cache | 0x10000000u);
                    base_bits = high;
                }
                out.word((list & 0x00FFFFFFu) | 0x0A000000u);
            }
        }
        if (s.depth_bias) {
            out.word(ge_float(p.viewport_z + p.z_bias + 2.0f) | 0x47000000u);
            out.word(0x1D000001u);
        }
        if (p.mode == 0u) {
            out.word(s.count | 0x04040000u);
        } else {
            BoxClass c = BoxClass::Inside;
            if (p.clip_threshold < p.distance_scalar && p.classify != nullptr) c = p.classify(s, p.classify_context);
            if (c == BoxClass::Crossing) ++r.crossing;
            if (c != BoxClass::Culled) {
                out.word(0x12000115u);
                if (s.vertices != 0u) {
                    r.base_cache = (s.vertices >> 8u) & 0xF0000u;
                    out.word(r.base_cache | 0x10000000u);
                    out.word((s.vertices & 0x00FFFFFFu) | 0x01000000u);
                }
                out.word(s.count | 0x04040000u);
            }
        }
        if (s.depth_bias) {
            out.word(ge_float(p.viewport_z + p.z_bias) | 0x47000000u);
            r.bias_flag_written = true;
            r.bias_flag = 0u;
            out.word(0x1D000000u);
        }
    }
    if (ambient_changed) out.word(p.default_ambient | 0x5C000000u);
    if (uv_changed) {
        out.word(0x4A000000u);
        out.word(0x4B000000u);
    }
    r.v0 = uv_changed || ambient_changed;
    return r;
}
```

Bit-exactness check before Step 4. Find the generated text of 0x0895A760 the way it was done for the collision
natives (`generated_unit_0085.cpp` with `--line-map`; unit = (0x0895A760 − 0x08804000) >> 14). Check:

1. **Float operations.** `tslope × lod`, `uv × 2`, `ambient × 255` and `viewport_z + z_bias + 2` must match the
   generated order and single precision.
2. **Float-to-int conversions.** They must match the generated code's lowering of `trunc.w.s` / `cvt.w.s`. If the
   generated code uses a runtime helper, replace the `static_cast<std::int32_t>` calls with that helper.
3. **VFPU register indices.** Note the exact indices of the scalars the decompiler names V39 and V3D, for Task 4.

- [ ] **Step 4: Run the tests to see them pass**

Run: `cmake --build build/mac --target test_world_mesh && build/mac/bin/test_world_mesh`
Expected: all `ok`.

- [ ] **Step 5: Commit**

```bash
git add platform/switch/world_mesh.hpp platform/switch/world_mesh.cpp tests/platform/test_world_mesh.cpp
git commit -m "feat(world): the GE words of one map mesh, drawn whole where the game clipped

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_011rkqf9zKcPYjhcat8vGiG9"
```

---

### Task 3: Host entry for 0x0895A760 (native RenderMesh)

**Files:**
- Create: `vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp`
- Modify: `vendor/vcs-recomp/profiles/vcs/host/vcs_native_fast_paths.cpp` (include; register in `install_native_fast_paths`)
- Modify: `tools/vcsnx_codegen/auto_generate.cpp` (`native_targets`: add `0x0895A760u, // WorldStream_RenderMesh`)

**Interfaces:**
- Consumes:
  - `vcsnx::world::{parse_block, emit_mesh, texture_list_words, MeshParams, Emitter, GuestReader}` (Tasks 1–2);
  - `psprecomp::collision_native::{vfpu_prefixes_clear, run_generated, call_generated}`
    (`vcs_collision_natives.hpp` and `vcs_collision_vertical_line.hpp`).
- Produces: `void psprecomp::world_native::render_mesh_0895A760(Runtime &, AllegrexContext &)`.

- [ ] **Step 1: Write the host entry**

```cpp
// vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp
#pragma once
// VCSNX (2026-10-17): native WorldStream_RenderMesh (0x0895A760), plan
// docs/superpowers/plans/2026-10-17-native-world-mesh.md. Writes at the game's display-list cursor the words
// platform/switch/world_mesh.cpp computes; strips the game software-clipped are drawn whole (the GPU clips).

#include "vcs_collision_vertical_line.hpp"
#include "world_mesh.hpp"

#include <bit>
#include <cstdlib>
#include <cstring>

namespace psprecomp::world_native {

constexpr std::uint32_t kCursor = 0x08BC7370u, kBaseCache = 0x08BC7384u, kViewportZ = 0x08BC7380u;
constexpr std::uint32_t kDefaultAmbient = 0x08BB408Cu, kTslope = 0x08BB3E3Cu, kClipThreshold = 0x08BB3E38u;
constexpr std::uint32_t kTimecycle = 0x08BAC1D0u, kListHeap = 0x08BC7230u, kAllocate = 0x08ABE57Cu;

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
    CursorEmitter(Runtime &r, AllegrexContext &c, const View &m, std::uint32_t at) : rt(r), ctx(c), memory(m), cursor(at) {}
    void word(std::uint32_t value) override {
        memory.aot_store32(cursor, value);
        cursor += 4u;
    }
    std::uint32_t texture_list(std::uint32_t entry, std::uint32_t raster) override {
        const auto words = vcsnx::world::texture_list_words(memory.aot_load8(raster), memory.aot_load8(raster + 1u),
                                                           memory.aot_load32(raster + 4u));
        const AllegrexContext saved = ctx;
        ctx.gpr[4] = kListHeap;
        ctx.gpr[5] = static_cast<std::uint32_t>(words.size() * 4u);
        collision_native::call_generated(rt, ctx, kAllocate);
        const std::uint32_t list = ctx.gpr[2];
        const std::uint32_t sp = saved.gpr[29];
        ctx = saved;
        ctx.gpr[29] = sp;
        for (std::size_t i = 0; i < words.size(); ++i) memory.aot_store32(list + static_cast<std::uint32_t>(i * 4u), words[i]);
        memory.aot_store32(entry + 4u, list);
        return list;
    }
};

inline float f32(std::uint32_t bits) { return std::bit_cast<float>(bits); }

inline bool native_world_enabled() {
    static const bool enabled = [] {
        const char *v = std::getenv("VCSNX_NATIVE_WORLD");
        return v != nullptr && *v != '\0' && std::strcmp(v, "0") != 0;
    }();
    return enabled;
}

inline void render_mesh_0895A760(Runtime &rt, AllegrexContext &ctx) {
    if (!native_world_enabled() || !collision_native::vfpu_prefixes_clear(ctx))
        return collision_native::run_generated(rt, ctx, 0x0895A760u);
    auto memory = rt.memory().aot_fast_view();
    const ViewReader reader(memory);
    const std::uint32_t ws = ctx.gpr[4], block = ctx.gpr[5];
    const auto strips = vcsnx::world::parse_block(reader, block);
    if (!strips) return collision_native::run_generated(rt, ctx, 0x0895A760u);
    vcsnx::world::MeshParams p{};
    p.world_stream = ws;
    p.mode = ctx.gpr[6] & 0xFFu;
    p.tslope_factor = f32(memory.aot_load32(kTslope));
    p.lod_scalar = ctx.vfpu[kLodScalarIndex];          // index from Task 2's bit-exactness check
    p.distance_scalar = ctx.vfpu[kDistanceScalarIndex];
    p.clip_threshold = f32(memory.aot_load32(kClipThreshold));
    p.default_ambient = memory.aot_load32(kDefaultAmbient);
    p.timecycle_ambient = f32(memory.aot_load32(memory.aot_load32(kTimecycle) + 0x2B80u));
    p.viewport_z = f32(memory.aot_load32(kViewportZ));
    p.z_bias = f32(memory.aot_load32(ws + 0x5BCu));
    p.uv_anim_u = f32(memory.aot_load32(ws + 0x5C4u));
    p.uv_anim_v = f32(memory.aot_load32(ws + 0x5C8u));
    p.base_cache = memory.aot_load32(kBaseCache);
    p.classify = &classify_box;                       // Task 4
    p.classify_context = &ctx;
    const std::uint32_t vertex_base = block + 8u + static_cast<std::uint32_t>(strips->size()) * 24u;
    CursorEmitter emitter(rt, ctx, memory, memory.aot_load32(kCursor));
    const auto r = vcsnx::world::emit_mesh(reader, p, *strips, vertex_base, emitter);
    memory.aot_store32(kCursor, emitter.cursor);
    memory.aot_store32(kBaseCache, r.base_cache);
    if (r.bias_flag_written) memory.aot_store8(ws + 0x5C0u, r.bias_flag);
    ctx.gpr[2] = r.v0 ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

}  // namespace psprecomp::world_native
```

Before compiling, define three things in this header, above `render_mesh_0895A760`:

- `constexpr std::size_t kLodScalarIndex` and `kDistanceScalarIndex`, both from Task 2's check;
- a temporary `inline vcsnx::world::BoxClass classify_box(const vcsnx::world::Strip &, void *) { return vcsnx::world::BoxClass::Inside; }`.
  Task 4 replaces it.

Register it in `install_native_fast_paths`:

```cpp
runtime.register_native_fast_path(0x0895A760u, &psprecomp::world_native::render_mesh_0895A760);
```

Add `0x0895A760u` to `native_targets` in `auto_generate.cpp`.

- [ ] **Step 2: Build, regenerate, run the test suite**

Run:

```bash
cmake --build build/mac && ctest --test-dir build/mac 2>&1 | grep -E "tests passed|Failed"
build/mac/bin/vcsnx_codegen ~/Documents/VCSNative/PSP_DATA/EBOOT.BIN --fast .cache/codegen/fast-prof --line-map > /dev/null 2>&1
grep -c "invoke_native_fast_path(0x0895A760u" .cache/codegen/fast-prof/*.cpp | grep -v ":0"
```

Expected: 100% of tests pass, and at least one unit calls the native fast path.

- [ ] **Step 3: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp vendor/vcs-recomp/profiles/vcs/host/vcs_native_fast_paths.cpp tools/vcsnx_codegen/auto_generate.cpp
git commit -m "feat(world): native WorldStream_RenderMesh behind VCSNX_NATIVE_WORLD

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_011rkqf9zKcPYjhcat8vGiG9"
```

Note: `vcs_native_fast_paths.cpp` and `auto_generate.cpp` also carry the uncommitted collision work. This commit waits
until the user decides how to commit that work (Global Constraints).

---

### Task 4: Box classifier from the VFPU planes (clip mode)

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp`

**Interfaces:**
- Produces: `vcsnx::world::BoxClass classify_box(const vcsnx::world::Strip &, void *ctx)`. It returns Culled, Inside
  or Crossing exactly as the original's VFPU test decides.

The original test, in the decompilation (lines 314–528 of 0x0895A760):

1. It loads the strip box, s16 at header +0xC..+0x16, through vs2i.p, vs2i.s and vi2f with scale 2^-31 (that is,
   /32768).
2. Against the 4 planes of M500 (V50, V54, V58, V5C), it picks per axis the far corner: vcmp GE of the plane against
   V73/V77/V7B, then vcmovf/vcmovt. It takes vhdp of corner·plane. If the result is > V73 for any plane, the strip is
   **Culled**.
3. Against the 4 planes of M400 (V40, V44, V48, V4C), it picks the near corner (the opposite vcmov pair) and takes
   vhdp. If all 4 give < V73, the strip is **Inside**; otherwise it is **Crossing**.

- [ ] **Step 1: Write the classifier from the generated code**

Extract the generated text of these instructions (same unit as Task 2). Write `classify_box` with the same float
operations, in the same order:

- vhdp: `x*a + y*b + z*c + d`, the runtime's order (see `execute_vfpu_vhdp` in `allegrex_context.hpp`);
- the compares;
- the vcmov selections.

Read the plane and threshold scalars from `ctx.vfpu` with the runtime's index mapping (`vfpu_scalar_index`). Add the
prefix case to Review Focus test 5: with `ctx.vfpu_ctrl[0] = 0x40C9`, `render_mesh_0895A760` must run the generated
body. Check it in Task 5's compare run, where every call goes through both paths.

- [ ] **Step 2: Build and run the suite**

Run: `cmake --build build/mac && ctest --test-dir build/mac 2>&1 | grep -E "tests passed|Failed"`
Expected: 100% of tests pass.

- [ ] **Step 3: Commit**

```bash
git add vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp
git commit -m "feat(world): classify a strip's box against the view planes like the game

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_011rkqf9zKcPYjhcat8vGiG9"
```

---

### Task 5: Compare mode and Mac validation

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp`

**Interfaces:**
- Consumes: `render_mesh_0895A760`, `collision_native::run_generated_until`.
- Produces: `VCSNX_NATIVE_WORLD_COMPARE=N`. It logs `[native-world] compared=… equal=… skipped_crossing=…` and throws
  on the first difference.

- [ ] **Step 1: Add the compare path**

At the start of `render_mesh_0895A760`, when compare is on and the count is below N:

1. **Save** the cursor C, the word at 0x08BC7384, the byte at ws+0x5C0, the word at 0x08BC737C (the vertex pool top)
   and the whole `ctx`.
2. **Run the generated original:** set `ctx.gpr[31] = 0xFFFFFFFF`, call `run_generated_until(rt, ctx, 0x0895A760u,
   0xFFFFFFFFu)`, and copy the words in [C, cursor) into `std::vector<std::uint32_t> original`.
3. **Restore** the saved cursor, 0x08BC7384, ws+0x5C0, 0x08BC737C and `ctx`.
4. **Run the native emission** (the code above). Collect its words [C, cursor) into `native`, keeping
   `MeshResult::crossing`.
5. **Compare:**
   - if `crossing == 0`, require `original == native` and the same v0;
   - on a difference, throw `psprecomp::Error` naming the mesh block, the first different word index and both words;
   - if `crossing != 0`, count the mesh as skipped.

   Log the totals every 1000 compared meshes.

The native output is the one that stays in the list.

- [ ] **Step 2: Run the Mac route in compare mode**

Run:

```bash
VCSNX_NATIVE_WORLD=1 VCSNX_NATIVE_WORLD_COMPARE=20000 VCSNX_BUILD_DIR=$PWD/build/mac-prof \
  VCSNX_PAD_SCRIPT=$PWD/tools/bench/route_newgame.pad tools/run_mac.sh ~/Documents/VCSNative/PSP_DATA \
  > $S/world1/stdout.log 2> $S/world1/stderr.log
```

`$S` is the session scratchpad. Rebuild `build/mac-prof` after regenerating `.cache/codegen/fast-prof`.

Expected:

- the route reaches `quit`;
- the `[native-world]` lines show `equal == compared`;
- there is no `VCSNative error`.

- [ ] **Step 3: Check the frames by eye**

Run the route twice, with `VCSNX_NATIVE_WORLD=0` and `=1`. Capture a screenshot at the same route time with
`screencapture -x` at t = 240 s, and compare them. They must look the same; small edge differences are allowed only
where a strip crosses the near plane.

- [ ] **Step 4: Per-function profile**

Run `run_prof.sh` and `guest_profile.py` (scratchpad) with `VCSNX_NATIVE_WORLD=1`.

Expected: `GeClip_ClipTriangle` and `GeClip_ProcessTriStrip` are near 0. `WorldStream_RenderMesh` is charged to its
caller, `WorldStream_RenderPass`, at a fraction of the old 1.38%.

- [ ] **Step 5: Make the native path the default and commit**

In `native_world_enabled()`, return true when the variable is unset; `VCSNX_NATIVE_WORLD=0` turns it off. Then commit:

```bash
git add vendor/vcs-recomp/profiles/vcs/host/vcs_world_renderer.hpp
git commit -m "feat(world): compare mode; the native mesh emission is the default

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_011rkqf9zKcPYjhcat8vGiG9"
```

---

### Task 6: Switch build and same-day A/B

**Files:**
- Modify: `local/notes/perf/task_plan_native.md` (results)

- [ ] **Step 1: Build for the Switch**

Run:

```bash
build/mac/bin/vcsnx_codegen ~/Documents/VCSNative/PSP_DATA/EBOOT.BIN --fast .cache/codegen/fast > .cache/codegen/fast.out 2> .cache/codegen/fast.err
DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM cmake --build build/switch-fast -j6
```

Copy `vcsnx.nro`, `vcs_game.so`, `route_newgame.pad` and an env file into
`local/notes/perf/switch-builds/native-world-1/`. The env file is the user's plus
`VCSNX_PAD_SCRIPT=sdmc:/switch/vcsnx/route_newgame.pad`.

- [ ] **Step 2: Session A (native on), then B (`VCSNX_NATIVE_WORLD=0`)**

Upload over DBI FTP (`ftp://<console address>:5000/switch/vcsnx/`), one file at a time, and check the sizes. For each
session the user runs the route. Then download `perf.log`, `vcsnx_boot.log` and `vcsnx_stderr.log` into
`local/console-logs/<date>-native-world-{on,off}/`.

- [ ] **Step 3: Compare and record**

Run `python3 -I tools/timeline_gaps.py <both stderr logs>` and the window-by-window difference. Record the result in
`task_plan_native.md`, then restore the user's `vcsnx_env.txt`.

Expected: game code per frame drops 0.8–1.2 ms with native on.
