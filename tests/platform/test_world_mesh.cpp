// The world mesh emitter's pure parts (platform/switch/world_mesh.hpp), over a fake guest memory.
#include "world_mesh.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <bit>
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
constexpr std::uint32_t kWs = 0x08D00000u, kTable = 0x08D20000u, kRaster = 0x08E00000u;

void put_strip(FakeMemory &m, std::uint32_t index, std::uint16_t texture, std::uint16_t count, bool bias,
               std::uint16_t distance_half = 0x4000u) {
    const std::uint32_t h = kBlock + 8u + index * 24u;
    m.put16(h, texture);
    m.put16(h + 2u, static_cast<std::uint16_t>(count | (bias ? 0x8000u : 0u)));
    m.put16(h + 4u, 0x3C00u);  // UV scale 1.0, 2.0
    m.put16(h + 6u, 0x4000u);
    m.put16(h + 8u, 0x3C00u);  // LOD 1.0
    m.put16(h + 10u, distance_half);
}

// The WorldStream's texture table at **(ws + 0x18): 12-byte entries, raster at +0 and the cached GE list at +4. The
// raster's +4 word is the texel address; its low 4 bits are the UV animation modes (U in bits 2-3, V in 0-1).
std::uint32_t put_texture(FakeMemory &m, std::uint16_t id, std::uint32_t raster, std::uint32_t list,
                          std::uint32_t anim) {
    m.put32(kWs + 0x18u, 0x08D10000u);
    m.put32(0x08D10000u, kTable);
    const std::uint32_t entry = kTable + id * 12u;
    m.put32(entry, raster);
    m.put32(entry + 4u, list);
    if (raster != 0u) m.put32(raster + 4u, 0x04000000u | anim);
    return entry;
}

struct RecordingEmitter final : vcsnx::world::Emitter {
    std::vector<std::uint32_t> words;
    std::uint32_t lists{};
    void word(std::uint32_t value) override { words.push_back(value); }
    std::uint32_t texture_list(std::uint32_t entry, std::uint32_t) override {
        ++lists;
        return 0x08C00000u + entry;
    }
    [[nodiscard]] std::size_t count(std::uint32_t value) const { return std::ranges::count(words, value); }
    [[nodiscard]] bool has_command(std::uint32_t command) const {
        return std::ranges::any_of(words, [command](std::uint32_t w) { return (w >> 24u) == command; });
    }
};

vcsnx::world::MeshParams params() {
    vcsnx::world::MeshParams p{};
    p.world_stream = kWs;
    p.tslope_factor = 1.0f;
    p.clip_threshold = 1.0f;
    p.default_ambient = 0x808080u;
    p.timecycle_ambient = 0.5f;
    p.viewport_z = 100.0f;
    p.z_bias = 1.0f;
    p.uv_anim_u = 0.25f;
    p.uv_anim_v = 0.75f;
    return p;
}

std::uint32_t ge(float value) { return std::bit_cast<std::uint32_t>(value) >> 8u; }

vcsnx::world::MeshResult emit(const FakeMemory &m, const vcsnx::world::MeshParams &p, RecordingEmitter &out) {
    const auto strips = vcsnx::world::parse_block(m, kBlock);
    vcsnx_test::require(strips.has_value(), "block parses");
    return vcsnx::world::emit_mesh(m, p, *strips, kBlock + 8u + static_cast<std::uint32_t>(strips->size()) * 24u, out);
}

// Mode 0 opens with VTYPE, BASE and VADDR of the first vertex; then come the strip's two TEXSCALE words.
constexpr std::size_t kAfterScales = 5u;

}  // namespace

int main() {
    using vcsnx_test::require;
    using namespace vcsnx::world;
    return vcsnx_test::run({
        {"parses strips and their vertex ranges", [] {
             FakeMemory m;
             m.put32(kBlock, 2u);
             put_strip(m, 0, 7, 4, false);
             put_strip(m, 1, 0xFFFF, 3, true, 0x3C00u);
             const auto strips = parse_block(m, kBlock);
             require(strips && strips->size() == 2u, "two strips");
             require((*strips)[0].vertices == kBlock + 8u + 48u, "first vertices after the headers");
             require((*strips)[1].vertices == kBlock + 8u + 48u + 40u, "second after 4 x 10 B");
             require((*strips)[1].depth_bias && (*strips)[1].count == 3u && (*strips)[1].texture == 0xFFFFu, "flags");
             require((*strips)[0].scale_u_half == 0x3C00u && (*strips)[0].scale_v_half == 0x4000u, "uv scale");
             require((*strips)[0].lod_half == 0x3C00u && (*strips)[1].distance_half == 0x3C00u, "lod and distance");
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
        {"untextured mode 0", [] {
             FakeMemory m;
             m.put32(kBlock, 1u);
             put_strip(m, 0, 0xFFFF, 4, false);
             RecordingEmitter out;
             const auto r = emit(m, params(), out);
             const std::uint32_t vb = kBlock + 8u + 24u;
             const std::vector<std::uint32_t> expected{
                 0x12000115u, 0x10000000u | ((vb & 0x0F000000u) >> 8u), 0x01000000u | (vb & 0xFFFFFFu),
                 0x48000000u | ge(1.0f), 0x49000000u | ge(2.0f), 0x1E000000u, 0x04040004u};
             require(out.words == expected, "words");
             require(!r.v0 && r.base_cache == ((vb & 0x0F000000u) >> 8u), "result");
         }},
        {"missing raster", [] {
             FakeMemory m;
             m.put32(kBlock, 1u);
             put_strip(m, 0, 7, 4, false);
             put_texture(m, 7, 0u, 0u, 0u);
             RecordingEmitter out;
             emit(m, params(), out);
             require(out.count(0x1E000000u) == 1u, "texturing off once");
             require(!out.has_command(0x0Au) && !out.has_command(0xD0u), "no CALL, no TSLOPE");
         }},
        {"textured, cached list", [] {
             FakeMemory m;
             m.put32(kBlock, 1u);
             put_strip(m, 0, 7, 4, false);
             put_texture(m, 7, kRaster, 0x08C12340u, 0u);
             RecordingEmitter out;
             emit(m, params(), out);
             const std::vector<std::uint32_t> tail(out.words.begin() + kAfterScales, out.words.end());
             const std::vector<std::uint32_t> expected{
                 0xD0000000u | ge(1.0f * 1.0f), 0x4A000000u, 0x4B000000u,
                 0x10000000u | ((0x08C12340u & 0x0F000000u) >> 8u), 0x0A000000u | (0x08C12340u & 0xFFFFFFu),
                 0x04040004u};
             require(tail == expected, "TSLOPE, UV offset 0, BASE of the list, CALL, PRIM");
             require(out.lists == 0u, "list not rebuilt");
         }},
        {"uncached list", [] {
             FakeMemory m;
             m.put32(kBlock, 2u);
             put_strip(m, 0, 7, 4, false);
             put_strip(m, 1, 7, 3, false);
             const std::uint32_t entry = put_texture(m, 7, kRaster, 0u, 0u);
             RecordingEmitter out;
             emit(m, params(), out);
             require(out.lists == 1u, "list built once");
             require(out.count(0x0A000000u | ((0x08C00000u + entry) & 0xFFFFFFu)) == 1u, "one CALL of the new list");
             require(std::ranges::count_if(out.words, [](std::uint32_t w) { return (w >> 24u) == 0x0Au; }) == 1,
                     "no second CALL for the same texture");
         }},
        {"mode 3", [] {
             FakeMemory m;
             m.put32(kBlock, 1u);
             put_strip(m, 0, 7, 4, false);
             put_texture(m, 7, kRaster, 0x08C12340u, 0b1100u);
             RecordingEmitter out;
             const auto r = emit(m, params(), out);
             require(out.words[kAfterScales + 1u] == 0x4A000000u && out.words[kAfterScales + 2u] == 0x4B000000u,
                     "zero UV offsets");
             require(out.words[kAfterScales + 3u] == (0x5C000000u | (127u * 0x10101u)), "ambient 0.5 x 255 -> 127");
             require(out.words.back() == 0x5C808080u, "ambient restored at the end");
             require(out.words[out.words.size() - 2u] == 0x04040004u, "no trailing UV reset");
             require(r.v0, "ambient changed");
         }},
        {"mode 2 offsets truncate toward zero", [] {
             FakeMemory m;
             m.put32(kBlock, 1u);
             put_strip(m, 0, 7, 4, false);
             put_texture(m, 7, kRaster, 0x08C12340u, 0b1010u);
             auto p = params();
             p.uv_anim_u = 0.6f;   // 1.2 -> 1 -> 0.25
             p.uv_anim_v = -0.6f;  // -1.2 -> -1 -> -0.25
             RecordingEmitter out;
             const auto r = emit(m, p, out);
             require(out.words[kAfterScales + 1u] == (0x4A000000u | ge(0.25f)), "U offset");
             require(out.words[kAfterScales + 2u] == (0x4B000000u | ge(-0.25f)), "V offset");
             const std::size_t n = out.words.size();
             require(out.words[n - 3u] == 0x5C808080u && out.words[n - 2u] == 0x4A000000u &&
                         out.words[n - 1u] == 0x4B000000u,
                     "ambient restored, then the UV offset reset");
             require(r.v0, "UV changed");
         }},
        {"depth bias", [] {
             FakeMemory m;
             m.put32(kBlock, 1u);
             put_strip(m, 0, 0xFFFF, 4, true);
             auto p = params();
             p.viewport_z = 16777724.0f;  // 2^24 + 508: the sum's association shows in the GE word
             RecordingEmitter out;
             const auto r = emit(m, p, out);
             const std::size_t prim = static_cast<std::size_t>(std::ranges::find(out.words, 0x04040004u) - out.words.begin());
             require(out.words[prim - 2u] == 0x474B8001u && out.words[prim - 1u] == 0x1D000001u,
                     "viewport_z + (z_bias + 2), culling on");
             require(out.words[prim + 1u] == 0x474B8000u && out.words[prim + 2u] == 0x1D000000u,
                     "viewport_z + z_bias, culling off");
             require(r.bias_flag_written && r.bias_flag == 0u, "bias flag left 0");
         }},
        {"clip mode", [] {
             FakeMemory m;
             m.put32(kBlock, 4u);
             put_strip(m, 0, 0xFFFF, 4, false);
             put_strip(m, 1, 0xFFFF, 5, false);
             put_strip(m, 2, 0xFFFF, 6, false);
             put_strip(m, 3, 0xFFFF, 7, false, 0x3C00u);  // distance 1.0, not above the threshold: not tested
             struct Calls { std::uint32_t classified{}, begun{}; } calls;
             auto p = params();
             p.mode = 1u;
             p.classify = [](const Strip &, void *c) {
                 constexpr BoxClass order[]{BoxClass::Culled, BoxClass::Inside, BoxClass::Crossing};
                 return order[static_cast<Calls *>(c)->classified++ % 3u];
             };
             p.classify_context = &calls;
             p.begin_strip = [](const Strip &, void *c) { ++static_cast<Calls *>(c)->begun; };
             p.begin_strip_context = &calls;
             RecordingEmitter out;
             const auto r = emit(m, p, out);
             const auto strips = *parse_block(m, kBlock);
             const auto draw = [](const Strip &s) {
                 return std::vector<std::uint32_t>{0x12000115u, 0x10000000u | ((s.vertices >> 8u) & 0xF0000u),
                                                   0x01000000u | (s.vertices & 0xFFFFFFu), 0x04040000u | s.count};
             };
             std::vector<std::uint32_t> expected{0x48000000u | ge(1.0f), 0x49000000u | ge(2.0f), 0x1E000000u};
             for (const std::uint32_t w : draw(strips[1])) expected.push_back(w);
             for (const std::uint32_t w : draw(strips[2])) expected.push_back(w);
             expected.push_back(0x9B000000u);
             for (const std::uint32_t w : draw(strips[3])) expected.push_back(w);
             require(out.words == expected, "culled skipped, inside and crossing drawn whole, cull direction reset");
             require(r.crossing == 1u && calls.classified == 3u && calls.begun == 4u, "counts");
         }},
    });
}
