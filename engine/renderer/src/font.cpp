#include <teserra/renderer/font.hpp>

#include <teserra/core/log.hpp>
#include <teserra/rhi/shader_blob.hpp>

#include <teserra_renderer/shaders.hpp>

#include <algorithm>
#include <array>
#include <mutex>
#include <string>
#include <utility>

namespace teserra::renderer {

namespace {

// A shader asset made from one of the renderer's embedded blobs, shared by every font through its path.
assets::Asset<Shader> embeddedShader(assets::AssetRegistry& registry, rhi::Device& device,
                                     std::string_view path, rhi::ShaderStage stage,
                                     std::span<const std::byte> blob) {
    return registry.load<Shader>(path, [&]() -> Result<Shader> {
        TESERRA_TRY_ASSIGN(const rhi::ShaderModuleHandle module,
                           device.createShaderModule({.stage = stage, .blob = blob, .debugName = path}));
        Result<rhi::ShaderBlobContents> contents = rhi::readShaderBlob(blob);
        return Shader(device, module, stage,
                      contents ? std::move(contents->reflection) : rhi::ShaderReflection{});
    });
}

// The material every font of `kind` draws with: the sprite vertex shader and the text fragment shader of the
// kind, alpha blended; MSDF atlases are sampled linearly, bitmap glyphs with nearest filtering.
assets::Asset<Material> textMaterial(assets::AssetRegistry& registry, rhi::Device& device, FontKind kind) {
    const bool msdf = kind == FontKind::Msdf;
    return registry.load<Material>(
        msdf ? "engine://materials/text_msdf" : "engine://materials/text_bitmap", [&]() -> Result<Material> {
            assets::Asset<Shader> vertex =
                embeddedShader(registry, device, "engine://shaders/sprite_unlit.vert",
                               rhi::ShaderStage::Vertex, shaders::kSpriteUnlitVert);
            assets::Asset<Shader> fragment =
                msdf ? embeddedShader(registry, device, "engine://shaders/text_msdf.frag",
                                      rhi::ShaderStage::Fragment, shaders::kTextMsdfFrag)
                     : embeddedShader(registry, device, "engine://shaders/text_bitmap.frag",
                                      rhi::ShaderStage::Fragment, shaders::kTextBitmapFrag);
            if (!vertex.isLoaded() || !fragment.isLoaded()) {
                return fail(ErrorCode::Internal, Module::Renderer, "The text shaders could not be created");
            }
            return Material::create(device, {.vertex = std::move(vertex),
                                             .fragment = std::move(fragment),
                                             .state = {.blend = BlendMode::Alpha},
                                             .filter = msdf ? rhi::Filter::Linear : rhi::Filter::Nearest,
                                             .debugName = msdf ? "Text (MSDF)" : "Text (bitmap)"});
        });
}

} // namespace

// The code points already reported for a font. A mutex: texts of one font may be extracted on several
// threads.
struct Font::MissingGlyphs {
    std::mutex mutex;
    std::vector<u32> reported;
};

Font::Font(FontData data, assets::Asset<Texture> atlas, MaterialInstance material, std::string name) noexcept
    : m_data(std::move(data)),
      m_atlas(std::move(atlas)),
      m_material(std::move(material)),
      m_name(std::move(name)),
      m_missing(std::make_shared<MissingGlyphs>()) {
}

Result<Font> Font::create(assets::AssetRegistry& registry, rhi::Device& device, FontData data,
                          std::string_view path) {
    if (data.atlasSize.x == 0 || data.atlasSize.y == 0 ||
        data.atlasPixels.size() != usize{data.atlasSize.x} * data.atlasSize.y * 4) {
        return fail(ErrorCode::InvalidData, Module::Renderer, "Font '{}' has no atlas of {}x{} RGBA8 texels",
                    path, data.atlasSize.x, data.atlasSize.y);
    }
    const std::string atlasPath = std::string(path) + "#atlas";
    assets::Asset<Texture> atlas = registry.load<Texture>(atlasPath, [&]() -> Result<Texture> {
        // Distances and coverage are data, never sRGB colors (ADR-0031); bitmap glyphs are colors.
        return Texture::create(device, data.atlasSize, data.atlasPixels,
                               data.kind == FontKind::Msdf ? rhi::Format::Rgba8Unorm : rhi::Format::Rgba8Srgb,
                               atlasPath);
    });
    if (!atlas.isLoaded()) {
        return fail(ErrorCode::DeviceFailure, Module::Renderer, "Cannot create the atlas of font '{}'", path);
    }
    assets::Asset<Material> material = textMaterial(registry, device, data.kind);
    if (!material.isLoaded()) {
        return fail(ErrorCode::Internal, Module::Renderer, "Cannot create the text material for font '{}'",
                    path);
    }
    TESERRA_TRY_ASSIGN(MaterialInstance instance, MaterialInstance::create(device, material));
    instance.setTexture("atlas", atlas);
    instance.set("distanceRange", data.metrics.distanceRange);
    instance.set("outlineWidth", 0.0F);
    instance.set("outlineColor", Vec4{0.0F});
    data.atlasPixels.clear();
    data.atlasPixels.shrink_to_fit();
    return Font(std::move(data), std::move(atlas), std::move(instance), std::string(path));
}

void Font::setOutline(const Color& color, f32 width) {
    m_material.set("outlineColor", color);
    m_material.set("outlineWidth", width < 0.0F ? 0.0F : (width > 0.5F ? 0.5F : width));
}

void Font::setFallbacks(std::vector<assets::Asset<Font>> fonts) {
    m_fallbacks = std::move(fonts);
}

void Font::setVariants(FontVariants variants) {
    m_variants = std::move(variants);
}

const Font* Font::variant(FontStyle style) const {
    const auto ready = [](const assets::Asset<Font>& font) -> const Font* {
        return !font.isNull() && font.isReady() && font.get().atlas().isReady() ? &font.get() : nullptr;
    };
    switch (style) {
        case FontStyle::Regular:
            return nullptr;
        case FontStyle::Bold:
            return ready(m_variants.bold);
        case FontStyle::Italic:
            return ready(m_variants.italic);
        case FontStyle::BoldItalic:
            break;
    }
    for (const assets::Asset<Font>* font : {&m_variants.boldItalic, &m_variants.bold, &m_variants.italic}) {
        if (const Font* const found = ready(*font)) {
            return found;
        }
    }
    return nullptr;
}

void Font::collectChain(std::vector<const Font*>& out) const {
    out.clear();
    out.push_back(this);
    // Depth first: a font's own fallbacks come before the next sibling's.
    const auto append = [&out](const auto& self, const Font& font) -> void {
        for (const assets::Asset<Font>& fallback : font.m_fallbacks) {
            if (out.size() >= kMaxChain) {
                return;
            }
            if (fallback.isNull() || !fallback.isReady() || !fallback.get().atlas().isReady()) {
                continue;
            }
            const Font* const next = &fallback.get();
            if (std::ranges::find(out, next) != out.end()) {
                continue;
            }
            out.push_back(next);
            self(self, *next);
        }
    };
    append(append, *this);
}

void Font::reportMissingGlyph(u32 codepoint) const {
    {
        const std::scoped_lock lock(m_missing->mutex);
        if (std::ranges::find(m_missing->reported, codepoint) != m_missing->reported.end()) {
            return;
        }
        m_missing->reported.push_back(codepoint);
    }
    TESERRA_LOG_WARN(LogCategory::Renderer, "Font '{}' and its fallbacks have no glyph for U+{:04X}", m_name,
                     codepoint);
}

std::span<const std::string_view> FontLoader::extensions() const {
    static constexpr std::array<std::string_view, 1> kExtensions{"tfont"};
    return kExtensions;
}

Result<Font> FontLoader::load(assets::AssetLoadContext& context, std::span<const std::byte> bytes) {
    TESERRA_TRY_ASSIGN(FontData data, FontData::read(bytes));
    return Font::create(context.registry(), *m_device, std::move(data), context.path());
}

} // namespace teserra::renderer
