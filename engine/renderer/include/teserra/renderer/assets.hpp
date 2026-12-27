#pragma once

// GPU asset types and their loaders (docs/architecture/assets.md#loaders). The renderer owns them because
// it works on the rhi::Device; the asset system itself knows no GPU.
//
//   TESERRA_TRY(renderer::registerAssetLoaders(registry, device));
//   assets::Asset<renderer::Texture> hero = registry.load<renderer::Texture>("assets://sprites/hero.png");
//   sprite.texture = hero.get().handle();   // the magenta checkerboard if hero.png is missing or broken

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/image.hpp>
#include <teserra/assets/texture_sampling.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/shader.hpp>
#include <teserra/rhi/shader_blob.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace teserra::renderer {

namespace detail {

// Owns one GPU object of `device` and destroys it with itself. The device keeps the object on the GPU until
// no frame in flight uses it, so the asset registry may unload at the end of any frame.
template <typename Handle>
class OwnedGpuObject {
public:
    /// Owns nothing.
    OwnedGpuObject() noexcept
        : m_device(nullptr), m_handle{} {}
    OwnedGpuObject(rhi::Device& device, Handle handle) noexcept
        : m_device(&device), m_handle(handle) {}
    ~OwnedGpuObject() {
        if (m_device != nullptr) {
            m_device->destroy(m_handle);
        }
    }

    OwnedGpuObject(OwnedGpuObject&& other) noexcept
        : m_device(std::exchange(other.m_device, nullptr)),
          m_handle(std::exchange(other.m_handle, Handle{})) {}
    OwnedGpuObject& operator=(OwnedGpuObject&& other) noexcept {
        OwnedGpuObject moved(std::move(other));
        std::swap(m_device, moved.m_device);
        std::swap(m_handle, moved.m_handle);
        return *this;
    }
    OwnedGpuObject(const OwnedGpuObject&) = delete;
    OwnedGpuObject& operator=(const OwnedGpuObject&) = delete;

    [[nodiscard]] Handle handle() const noexcept { return m_handle; }

private:
    rhi::Device* m_device;
    Handle m_handle;
};

} // namespace detail

/// A texture asset: a GPU texture, destroyed when the asset unloads.
class Texture {
public:
    /// Takes ownership of `handle`, a texture of `device` of `size` texels in `format`, with a full mip chain
    /// if `mipmapped`.
    Texture(rhi::Device& device, rhi::TextureHandle handle, UVec2 size,
            rhi::Format format = rhi::Format::Rgba8Srgb, bool mipmapped = false) noexcept
        : m_texture(device, handle), m_size(size), m_format(format), m_mipmapped(mipmapped) {}

    /// A texture of `size` texels of `format` (one mip level, sampled) filled with `texels`: rows top row
    /// first, tightly packed. For art made in code:
    ///
    ///     registry.load<Texture>("game://atlas", [&] { return Texture::create(device, {64, 16}, texels); });
    ///
    /// Fails (InvalidArgument) if a size is 0 or `texels` is not exactly the texture's bytes, and if the
    /// device cannot create the texture.
    [[nodiscard]] static Result<Texture> create(rhi::Device& device, UVec2 size,
                                                std::span<const std::byte> texels,
                                                rhi::Format format = rhi::Format::Rgba8Srgb,
                                                std::string_view debugName = {});

    /// A texture of `image` as a PNG file of it loads with `settings` (TextureLoader): Rgba8Srgb, or
    /// Rgba8Unorm without "srgb", with a full mip chain generated on the GPU with "mipmaps", sampled as
    /// "filter" and "wrap" say. For images made
    /// or packed on the CPU (a texture atlas). Fails if the device cannot create the texture.
    [[nodiscard]] static Result<Texture> fromImage(rhi::Device& device, const assets::ImageData& image,
                                                   const assets::AssetImportSettings& settings,
                                                   std::string_view debugName = {});

    /// The GPU texture.
    [[nodiscard]] rhi::TextureHandle handle() const noexcept { return m_texture.handle(); }
    /// Width and height in texels.
    [[nodiscard]] UVec2 size() const noexcept { return m_size; }
    /// The format of the texture.
    [[nodiscard]] rhi::Format format() const noexcept { return m_format; }
    /// Whether the texture has a full mip chain.
    [[nodiscard]] bool mipmapped() const noexcept { return m_mipmapped; }
    /// How the texture is filtered and wrapped where it is drawn: its sidecar's "filter" and "wrap". The
    /// extraction copies it into the texture's draw items, and the sprite pass samples it so.
    [[nodiscard]] const assets::TextureSampling& sampling() const noexcept { return m_sampling; }
    /// Changes how the texture is sampled, for textures made in code and for a sidecar that changed.
    void setSampling(const assets::TextureSampling& sampling) noexcept { m_sampling = sampling; }

private:
    detail::OwnedGpuObject<rhi::TextureHandle> m_texture;
    UVec2 m_size;
    rhi::Format m_format;
    bool m_mipmapped;
    assets::TextureSampling m_sampling{};
};

/// A shader asset: one compiled stage as a shader module, destroyed when the asset unloads, and the
/// reflection of its blob, which materials build their parameters from.
class Shader {
public:
    /// Takes ownership of `handle`, a shader module of `device` for `stage`.
    Shader(rhi::Device& device, rhi::ShaderModuleHandle handle, rhi::ShaderStage stage,
           rhi::ShaderReflection reflection = {}) noexcept
        : m_module(std::make_shared<const Module>(device, handle)),
          m_stage(stage),
          m_reflection(std::move(reflection)) {}

    /// The shader module.
    [[nodiscard]] rhi::ShaderModuleHandle handle() const noexcept { return m_module->handle(); }
    /// The shader module to keep: it stays on the device while anyone has it, also after a hot reload gave
    /// the shader another one.
    [[nodiscard]] const std::shared_ptr<const detail::OwnedGpuObject<rhi::ShaderModuleHandle>>&
    module() const noexcept {
        return m_module;
    }
    /// The stage the shader runs in.
    [[nodiscard]] rhi::ShaderStage stage() const noexcept { return m_stage; }
    /// What the shader uses: bindings with their block members, and vertex inputs.
    [[nodiscard]] const rhi::ShaderReflection& reflection() const noexcept { return m_reflection; }

private:
    using Module = detail::OwnedGpuObject<rhi::ShaderModuleHandle>;

    std::shared_ptr<const Module> m_module;
    rhi::ShaderStage m_stage;
    rhi::ShaderReflection m_reflection;
};

/// Loads Texture assets from PNG files, named after the path: Rgba8Srgb with one mip level by default. The
/// import settings of the `.tmeta` sidecar choose Rgba8Unorm ("srgb": false) and a full mip chain
/// generated on the GPU ("mipmaps": true); "filter" and "wrap" say how it is sampled where it is drawn.
///
/// Hot reload writes the changed image into the same GPU texture, so every copy of its handle (sprites,
/// materials) shows it at once. A change of size, color space or mipmaps cannot be made in place: it is
/// refused with a message, and the texture keeps its content until the game restarts.
class TextureLoader final : public assets::AssetLoader<Texture> {
public:
    /// `device` must outlive the loader and the textures it loads.
    explicit TextureLoader(rhi::Device& device, const assets::ImageDecodeConfig& config = {}) noexcept
        : m_device(&device), m_config(config) {}

    /// The name of the asset type, "Texture".
    [[nodiscard]] std::string_view typeName() const override { return "Texture"; }

    /// {"png"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<Texture> load(assets::AssetLoadContext& context,
                                       std::span<const std::byte> bytes) override;
    /// Decodes the image, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    /// Writes the changed image into `asset`'s texture and regenerates its mips. Unsupported if the size,
    /// color space or mipmaps changed.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      Texture& asset) override;

private:
    rhi::Device* m_device;
    assets::ImageDecodeConfig m_config;
};

/// Loads Shader assets from .tshader blobs (ADR-0017): a shader module of the blob's stage, named after the
/// path.
///
/// Hot reload gives the shader a new module and reflection in place; the materials made of it follow
/// (Material::followShaders()). A blob that does not load, or one of another stage, leaves the shader as it
/// is.
class ShaderLoader final : public assets::AssetLoader<Shader> {
public:
    /// `device` must outlive the loader and the shaders it loads.
    explicit ShaderLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Shader".
    [[nodiscard]] std::string_view typeName() const override { return "Shader"; }

    /// {"tshader"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<Shader> load(assets::AssetLoadContext& context,
                                      std::span<const std::byte> bytes) override;
    /// Gives `asset` the changed blob's module and reflection. InvalidData if the stage changed.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      Shader& asset) override;

private:
    rhi::Device* m_device;
};

/// Side of the fallback texture in texels: magenta and black checks of kFallbackCheckSize texels.
inline constexpr u32 kFallbackTextureSize = 8;
/// The side of one check of the fallback texture, in texels.
inline constexpr u32 kFallbackCheckSize = 4;

/// Registers the renderer's loaders (TextureLoader, ShaderLoader, SpriteSheetLoader, AtlasLoader,
/// AnimationClipLoader, MaterialLoader, MaterialInstanceLoader) for `device` with `registry`, and creates the
/// fallbacks of their failed loads once:
/// - Texture: kFallbackTextureSize² magenta and black checks (Rgba8Srgb), magenta at the top left.
/// - Shader, for paths ending with ".vert.tshader": a vertex shader without inputs whose triangles are
///   empty; ".frag.tshader": opaque magenta. teserra_add_shaders() names blobs after their sources, so the
///   stage is in the path. Other shader paths have no fallback.
/// `device` must outlive the registry. Fails if a fallback cannot be created on the device.
[[nodiscard]] Result<void> registerAssetLoaders(assets::AssetRegistry& registry, rhi::Device& device);

/// The path whiteTexture() keeps its texture under.
inline constexpr std::string_view kWhiteTexturePath = "engine://textures/white";

/// A white texture of one texel, made on `device` the first time and kept in `registry` as
/// kWhiteTexturePath: what a mesh, a line or a polygon in plain colors draws with, its vertex colors showing
/// as they are.
[[nodiscard]] assets::Asset<Texture> whiteTexture(assets::AssetRegistry& registry, rhi::Device& device);

} // namespace teserra::renderer
