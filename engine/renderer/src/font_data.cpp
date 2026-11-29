#include <teserra/renderer/font_data.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace teserra::renderer {

namespace {

// .tfont layout (little-endian): "TFNT", u32 version, u32 kind, 5 × f32 metrics, u32 glyph count, u32 kerning
// count, u32 atlas width, u32 atlas height; glyphs (u32 code point, 9 × f32: advance, plane min/max, uv
// min/max); kerning pairs (u32, u32, f32); then width × height × 4 atlas bytes.
constexpr std::array<char, 4> kMagic{'T', 'F', 'N', 'T'};
constexpr usize kGlyphBytes = 4 + (9 * 4);
constexpr usize kKerningBytes = 12;
constexpr usize kHeaderBytes = 4 + (4 * 2) + (5 * 4) + (4 * 4);
// Far beyond any real font; rejects garbage counts before any allocation.
constexpr u32 kMaxGlyphs = 1U << 20;
constexpr u32 kMaxAtlasSide = 16384;

static_assert(std::endian::native == std::endian::little, "the .tfont reader assumes a little-endian host");

class Writer {
public:
    explicit Writer(std::vector<std::byte>& out)
        : m_out(out) {}

    template <typename T>
    void put(T value) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T) == 4);
        const auto bytes = std::bit_cast<std::array<std::byte, 4>>(value);
        m_out.insert(m_out.end(), bytes.begin(), bytes.end());
    }

private:
    std::vector<std::byte>& m_out;
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes)
        : m_bytes(bytes) {}

    [[nodiscard]] bool has(usize count) const noexcept { return m_bytes.size() - m_offset >= count; }

    template <typename T>
    [[nodiscard]] T get() noexcept {
        std::array<std::byte, 4> bytes{};
        std::memcpy(bytes.data(), m_bytes.data() + m_offset, 4);
        m_offset += 4;
        return std::bit_cast<T>(bytes);
    }

    [[nodiscard]] std::span<const std::byte> take(usize count) noexcept {
        const std::span<const std::byte> part = m_bytes.subspan(m_offset, count);
        m_offset += count;
        return part;
    }

private:
    std::span<const std::byte> m_bytes;
    usize m_offset = 0;
};

[[nodiscard]] Unexpected invalid(std::string_view what) {
    return fail(ErrorCode::InvalidData, Module::Renderer, "Not a valid .tfont: {}", what);
}

} // namespace

const GlyphMetrics* FontData::find(u32 codepoint) const noexcept {
    const auto found = std::ranges::lower_bound(glyphs, codepoint, {}, &GlyphMetrics::codepoint);
    return found != glyphs.end() && found->codepoint == codepoint ? &*found : nullptr;
}

f32 FontData::kerningBetween(u32 first, u32 second) const noexcept {
    const auto found =
        std::ranges::lower_bound(kerning, std::pair{first, second}, {},
                                 [](const KerningPair& pair) { return std::pair{pair.first, pair.second}; });
    return found != kerning.end() && found->first == first && found->second == second ? found->advance : 0.0F;
}

const GlyphMetrics* FontData::fallback() const noexcept {
    if (const GlyphMetrics* replacement = find(0xFFFD)) {
        return replacement;
    }
    return find('?');
}

void FontData::sort() {
    std::ranges::sort(glyphs, {}, &GlyphMetrics::codepoint);
    std::ranges::sort(kerning, {},
                      [](const KerningPair& pair) { return std::pair{pair.first, pair.second}; });
}

std::vector<std::byte> FontData::write() const {
    std::vector<std::byte> out;
    out.reserve(kHeaderBytes + (glyphs.size() * kGlyphBytes) + (kerning.size() * kKerningBytes) +
                atlasPixels.size());
    for (const char c : kMagic) {
        out.push_back(static_cast<std::byte>(c));
    }
    Writer writer(out);
    writer.put(kFormatVersion);
    writer.put(static_cast<u32>(kind));
    writer.put(metrics.ascender);
    writer.put(metrics.descender);
    writer.put(metrics.lineHeight);
    writer.put(metrics.atlasPixelsPerEm);
    writer.put(metrics.distanceRange);
    writer.put(static_cast<u32>(glyphs.size()));
    writer.put(static_cast<u32>(kerning.size()));
    writer.put(atlasSize.x);
    writer.put(atlasSize.y);
    for (const GlyphMetrics& glyph : glyphs) {
        writer.put(glyph.codepoint);
        writer.put(glyph.advance);
        writer.put(glyph.planeMin.x);
        writer.put(glyph.planeMin.y);
        writer.put(glyph.planeMax.x);
        writer.put(glyph.planeMax.y);
        writer.put(glyph.uv.min.x);
        writer.put(glyph.uv.min.y);
        writer.put(glyph.uv.max.x);
        writer.put(glyph.uv.max.y);
    }
    for (const KerningPair& pair : kerning) {
        writer.put(pair.first);
        writer.put(pair.second);
        writer.put(pair.advance);
    }
    out.insert(out.end(), atlasPixels.begin(), atlasPixels.end());
    return out;
}

Result<FontData> FontData::read(std::span<const std::byte> bytes) {
    Reader reader(bytes);
    if (!reader.has(kHeaderBytes)) {
        return invalid("the file is shorter than the header");
    }
    const std::span<const std::byte> magic = reader.take(4);
    if (!std::ranges::equal(magic, kMagic, {}, {}, [](char c) { return static_cast<std::byte>(c); })) {
        return invalid("the file does not start with TFNT");
    }
    if (const u32 version = reader.get<u32>(); version != kFormatVersion) {
        return fail(
            ErrorCode::InvalidData, Module::Renderer,
            "The .tfont has format version {}; this engine reads version {}. Rebuild it with this engine's "
            "teserra_fontc",
            version, kFormatVersion);
    }
    FontData font;
    const u32 kind = reader.get<u32>();
    if (kind > static_cast<u32>(FontKind::Bitmap)) {
        return invalid("unknown font kind");
    }
    font.kind = static_cast<FontKind>(kind);
    font.metrics.ascender = reader.get<f32>();
    font.metrics.descender = reader.get<f32>();
    font.metrics.lineHeight = reader.get<f32>();
    font.metrics.atlasPixelsPerEm = reader.get<f32>();
    font.metrics.distanceRange = reader.get<f32>();
    const u32 glyphCount = reader.get<u32>();
    const u32 kerningCount = reader.get<u32>();
    font.atlasSize.x = reader.get<u32>();
    font.atlasSize.y = reader.get<u32>();
    if (glyphCount > kMaxGlyphs || kerningCount > kMaxGlyphs * 4 || font.atlasSize.x > kMaxAtlasSide ||
        font.atlasSize.y > kMaxAtlasSide) {
        return invalid("counts or atlas size out of range");
    }
    const usize atlasBytes = usize{font.atlasSize.x} * font.atlasSize.y * 4;
    if (!reader.has((usize{glyphCount} * kGlyphBytes) + (usize{kerningCount} * kKerningBytes) + atlasBytes)) {
        return invalid("the file is truncated");
    }
    font.glyphs.resize(glyphCount);
    for (GlyphMetrics& glyph : font.glyphs) {
        glyph.codepoint = reader.get<u32>();
        glyph.advance = reader.get<f32>();
        glyph.planeMin.x = reader.get<f32>();
        glyph.planeMin.y = reader.get<f32>();
        glyph.planeMax.x = reader.get<f32>();
        glyph.planeMax.y = reader.get<f32>();
        glyph.uv.min.x = reader.get<f32>();
        glyph.uv.min.y = reader.get<f32>();
        glyph.uv.max.x = reader.get<f32>();
        glyph.uv.max.y = reader.get<f32>();
    }
    font.kerning.resize(kerningCount);
    for (KerningPair& pair : font.kerning) {
        pair.first = reader.get<u32>();
        pair.second = reader.get<u32>();
        pair.advance = reader.get<f32>();
    }
    const std::span<const std::byte> atlas = reader.take(atlasBytes);
    font.atlasPixels.assign(atlas.begin(), atlas.end());
    font.sort();
    return font;
}

} // namespace teserra::renderer
