#include <teserra/renderer/bitmap_font.hpp>

#include <array>
#include <charconv>
#include <cmath>
#include <optional>

namespace teserra::renderer {

namespace {

// One line of a BMFont text file: its tag ("char") and its key=value pairs, values quoted or not.
class Line {
public:
    explicit Line(std::string_view text)
        : m_text(text) {
        const usize space = text.find_first_of(" \t");
        m_tag = text.substr(0, space);
    }

    [[nodiscard]] std::string_view tag() const noexcept { return m_tag; }

    // The raw value of `key`, without quotes, or nothing.
    [[nodiscard]] std::optional<std::string_view> value(std::string_view key) const noexcept {
        usize at = m_tag.size();
        while (at < m_text.size()) {
            at = m_text.find_first_not_of(" \t", at);
            if (at == std::string_view::npos) {
                break;
            }
            const usize equals = m_text.find('=', at);
            if (equals == std::string_view::npos) {
                break;
            }
            const std::string_view name = m_text.substr(at, equals - at);
            usize start = equals + 1;
            usize end = 0;
            if (start < m_text.size() && m_text[start] == '"') {
                ++start;
                end = m_text.find('"', start);
                if (end == std::string_view::npos) {
                    end = m_text.size();
                }
                at = end + 1;
            } else {
                end = m_text.find_first_of(" \t", start);
                if (end == std::string_view::npos) {
                    end = m_text.size();
                }
                at = end;
            }
            if (name == key) {
                return m_text.substr(start, end - start);
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<i64> number(std::string_view key) const noexcept {
        const std::optional<std::string_view> text = value(key);
        i64 result = 0;
        if (!text) {
            return std::nullopt;
        }
        const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), result);
        return error == std::errc{} && end == text->data() + text->size() ? std::optional{result}
                                                                          : std::nullopt;
    }

private:
    std::string_view m_text;
    std::string_view m_tag;
};

template <typename Visit>
void forEachLine(std::string_view text, Visit&& visit) {
    while (!text.empty()) {
        const usize newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        visit(Line(line));
        text = newline == std::string_view::npos ? std::string_view{} : text.substr(newline + 1);
    }
}

} // namespace

Result<std::string> bmFontPageFile(std::string_view fnt) {
    std::optional<std::string> file;
    forEachLine(fnt, [&](const Line& line) {
        if (line.tag() == "page" && line.number("id") == 0) {
            if (const std::optional<std::string_view> name = line.value("file")) {
                file = std::string(*name);
            }
        }
    });
    if (!file || file->empty()) {
        return fail(ErrorCode::InvalidData, Module::Renderer, "The BMFont file names no page 0 image");
    }
    return *file;
}

Result<FontData> parseBmFont(std::string_view fnt, const assets::ImageData& page) {
    FontData font;
    font.kind = FontKind::Bitmap;
    f32 em = 0.0F;
    i64 lineHeight = 0;
    i64 base = 0;
    i64 pages = 1;
    i64 scaleW = 0;
    i64 scaleH = 0;
    bool malformed = false;
    forEachLine(fnt, [&](const Line& line) {
        if (line.tag() == "info") {
            em = static_cast<f32>(std::abs(line.number("size").value_or(0)));
        } else if (line.tag() == "common") {
            lineHeight = line.number("lineHeight").value_or(0);
            base = line.number("base").value_or(0);
            scaleW = line.number("scaleW").value_or(0);
            scaleH = line.number("scaleH").value_or(0);
            pages = line.number("pages").value_or(1);
        } else if (line.tag() == "char") {
            const auto id = line.number("id");
            const auto x = line.number("x");
            const auto y = line.number("y");
            const auto width = line.number("width");
            const auto height = line.number("height");
            const auto xoffset = line.number("xoffset");
            const auto yoffset = line.number("yoffset");
            const auto xadvance = line.number("xadvance");
            if (!id || !x || !y || !width || !height || !xoffset || !yoffset || !xadvance || *id < 0) {
                malformed = true;
                return;
            }
            // Stored in pixels for now; converted to ems once `info size` and the page size are known.
            font.glyphs.push_back(
                {.codepoint = static_cast<u32>(*id),
                 .advance = static_cast<f32>(*xadvance),
                 .planeMin = {static_cast<f32>(*xoffset), static_cast<f32>(*yoffset + *height)},
                 .planeMax = {static_cast<f32>(*xoffset + *width), static_cast<f32>(*yoffset)},
                 .uv = {.min = {static_cast<f32>(*x), static_cast<f32>(*y)},
                        .max = {static_cast<f32>(*x + *width), static_cast<f32>(*y + *height)}}});
        } else if (line.tag() == "kerning") {
            const auto first = line.number("first");
            const auto second = line.number("second");
            const auto amount = line.number("amount");
            if (first && second && amount && *first >= 0 && *second >= 0) {
                font.kerning.push_back({.first = static_cast<u32>(*first),
                                        .second = static_cast<u32>(*second),
                                        .advance = static_cast<f32>(*amount)});
            }
        }
    });
    if (malformed || em <= 0.0F || lineHeight <= 0 || scaleW <= 0 || scaleH <= 0 || font.glyphs.empty()) {
        return fail(
            ErrorCode::InvalidData, Module::Renderer,
            "Not a valid BMFont text file: it needs info size, common lineHeight / scaleW / scaleH and char "
            "lines with id, x, y, width, height, xoffset, yoffset and xadvance");
    }
    if (pages != 1) {
        return fail(ErrorCode::InvalidData, Module::Renderer,
                    "BMFont files with {} pages are not supported: use one", pages);
    }
    if (static_cast<i64>(page.width) != scaleW || static_cast<i64>(page.height) != scaleH ||
        page.format != assets::ImageFormat::Rgba8) {
        return fail(ErrorCode::InvalidData, Module::Renderer,
                    "The BMFont page is {}x{}, but the file says scaleW={} scaleH={}", page.width,
                    page.height, scaleW, scaleH);
    }

    // Pixels (y down from the line's top) to ems (y up from the baseline).
    const auto w = static_cast<f32>(scaleW);
    const auto h = static_cast<f32>(scaleH);
    const auto baseline = static_cast<f32>(base);
    for (GlyphMetrics& glyph : font.glyphs) {
        glyph.advance /= em;
        glyph.planeMin = {glyph.planeMin.x / em, (baseline - glyph.planeMin.y) / em};
        glyph.planeMax = {glyph.planeMax.x / em, (baseline - glyph.planeMax.y) / em};
        glyph.uv = {.min = {glyph.uv.min.x / w, glyph.uv.min.y / h},
                    .max = {glyph.uv.max.x / w, glyph.uv.max.y / h}};
    }
    for (KerningPair& pair : font.kerning) {
        pair.advance /= em;
    }
    font.metrics = {.ascender = baseline / em,
                    .descender = -static_cast<f32>(lineHeight - base) / em,
                    .lineHeight = static_cast<f32>(lineHeight) / em,
                    .atlasPixelsPerEm = em,
                    .distanceRange = 0.0F};
    font.atlasSize = {page.width, page.height};
    font.atlasPixels = page.pixels;
    font.sort();
    return font;
}

std::span<const std::string_view> BitmapFontLoader::extensions() const {
    static constexpr std::array<std::string_view, 1> kExtensions{"fnt"};
    return kExtensions;
}

Result<Font> BitmapFontLoader::load(assets::AssetLoadContext& context, std::span<const std::byte> bytes) {
    const std::string_view fnt(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    TESERRA_TRY_ASSIGN(const std::string pageFile, bmFontPageFile(fnt));
    const std::string_view path = context.path();
    const usize slash = path.rfind('/');
    const std::string pagePath =
        std::string(path.substr(0, slash == std::string_view::npos ? 0 : slash + 1)) + pageFile;
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> pageBytes, context.readFile(pagePath));
    TESERRA_TRY_ASSIGN(const assets::ImageData page, assets::decodeImage(pageBytes));
    TESERRA_TRY_ASSIGN(FontData data, parseBmFont(fnt, page));
    return Font::create(context.registry(), *m_device, std::move(data), path);
}

} // namespace teserra::renderer
