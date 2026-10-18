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
    std::uint16_t lod_half{};      // +8, half float: multiplies the TSLOPE factor
    std::uint16_t distance_half{}; // +10, half float: the box is tested against the view planes above the threshold
    std::uint32_t vertices{};
};

// Strip headers start at +8 (int n at +0); vertices follow the n headers. nullopt for n <= 0 or n > max_strips.
[[nodiscard]] std::optional<std::vector<Strip>> parse_block(const GuestReader &memory, std::uint32_t block,
                                                            std::uint32_t max_strips = 4096u);

// The GE list RenderMesh builds once per texture and CALLs: TME on, TMODE, TPSM, filter, CLUT mode, one
// TBP/TBW/TSIZE triple per mip level, CLUT address right after the levels, CLOAD, TFLUSH, RET.
[[nodiscard]] std::vector<std::uint32_t> texture_list_words(std::uint8_t format_byte, std::uint8_t size_byte,
                                                            std::uint32_t address_word);

enum class BoxClass { Culled, Inside, Crossing };

// What RenderMesh reads besides the block (guest globals and WorldStream fields at the call).
struct MeshParams {
    std::uint32_t world_stream{};    // a0
    std::uint32_t mode{};            // a2 & 0xFF: 0 = no per-strip box test
    float tslope_factor{};           // 0x08BB3E3C
    float clip_threshold{};          // 0x08BB3E38
    std::uint32_t default_ambient{}; // 0x08BB408C
    float timecycle_ambient{};       // *(*(u32*)0x08BAC1D0 + 0x2B80)
    float viewport_z{};              // 0x08BC7380
    float z_bias{};                  // ws+0x5BC
    float uv_anim_u{};               // ws+0x5C4
    float uv_anim_v{};               // ws+0x5C8
    std::uint32_t base_cache{};      // 0x08BC7384 at entry
    // Called when mode != 0 and clip_threshold < the strip's distance; nullptr counts the strip as Inside.
    BoxClass (*classify)(const Strip &, void *){};
    void *classify_context{};
    // Called at the start of every strip, before classify (the host replays the strip's VFPU loads there).
    void (*begin_strip)(const Strip &, void *){};
    void *begin_strip_context{};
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

}  // namespace vcsnx::world
