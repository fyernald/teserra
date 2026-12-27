#pragma once

// Materials (docs/architecture/renderer.md#materials-shaders-and-uniforms): a Material is a vertex and a
// fragment shader, pipeline state and the layout of its parameters, which comes from the shaders'
// reflection of set 2 (rhi::kMaterialGroup); a MaterialInstance gives the parameters values and textures and
// owns the bind group of set 2. Neither knows what draws with it: sprites, tilemaps and later meshes use the
// same types (3D readiness #7).
//
//   assets::Asset<Material> glow = registry.load<Material>("assets://glow.tmat");
//   auto instance = *MaterialInstance::create(device, glow);
//   instance.set("tint", Vec4{1.0F, 0.5F, 0.0F, 1.0F});
//   sprite.material = &instance;

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi/binding.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/sampler.hpp>
#include <teserra/rhi/shader_blob.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// How a material's color combines with what is behind it.
enum class BlendMode : u8 {
    /// Replaces what is behind it.
    Opaque,
    /// Straight alpha: color * alpha + destination * (1 - alpha).
    Alpha,
    /// Color already multiplied by alpha: color + destination * (1 - alpha).
    Premultiplied,
    /// Color * alpha added to the destination.
    Additive,
};

/// The pipeline state a material draws with; part of the key of its pipelines.
struct MaterialState {
    /// How the color combines with what is behind it.
    BlendMode blend = BlendMode::Alpha;
    /// Whether fragments are compared with the stored depth.
    bool depthTest = false;
    /// Whether passing fragments write their depth.
    bool depthWrite = false;
    /// Which faces are discarded.
    rhi::CullMode cullMode = rhi::CullMode::None;

    /// Whether every member is equal.
    friend bool operator==(const MaterialState&, const MaterialState&) = default;
};

/// The color blend state of `mode`, the same for every material and the sprite pass.
[[nodiscard]] rhi::BlendState blendState(BlendMode mode) noexcept;

/// A parameter: a member of the material's parameter block.
struct MaterialParameter {
    /// The member's name in the shader's block.
    std::string name;
    /// Bytes from the start of the block, std140.
    u32 offset = 0;
    /// Bytes the member spans, its array included.
    u32 size = 0;
    /// Whether the member is made of floats, signed integers or unsigned integers.
    rhi::ShaderScalarType scalarType = rhi::ShaderScalarType::Float;
    /// Components of a vector or matrix column, 1 to 4.
    u32 rows = 1;
    /// 1 for scalars and vectors, 2 to 4 for matrices.
    u32 columns = 1;
    /// 0 for a member that is not an array.
    u32 arraySize = 0;
};

/// A texture of the material: a sampled texture of set 2.
struct MaterialTextureSlot {
    /// The texture's name in the shader.
    std::string name;
    /// The binding number in set 2.
    u32 binding = 0;
};

/// What set 2 of a material's shaders holds: at most one uniform block, the parameters, and textures.
struct MaterialLayout {
    /// The binding of the parameter block; nothing without one.
    std::optional<u32> blockBinding;
    /// The block's std140 size, rounded up to 16 bytes.
    u32 blockSize = 0;
    /// The members of the parameter block, in offset order.
    std::vector<MaterialParameter> parameters;
    /// Sorted by binding.
    std::vector<MaterialTextureSlot> textures;
    /// The stages that use set 2.
    rhi::ShaderStage visibility = rhi::ShaderStage::None;

    /// The layout of set 2 of `stages` (the reflection of each shader): their bindings at set 2 merged.
    /// Fails (InvalidData) if set 2 holds a storage buffer or more than one uniform block, or if two stages
    /// disagree about a binding or about where a member of the block is.
    [[nodiscard]] static Result<MaterialLayout>
    fromReflection(std::span<const rhi::ShaderReflection* const> stages);

    /// The parameter named `name`, or nullptr.
    [[nodiscard]] const MaterialParameter* parameter(std::string_view name) const noexcept;
    /// The texture slot named `name`, or nullptr.
    [[nodiscard]] const MaterialTextureSlot* texture(std::string_view name) const noexcept;
    /// Whether the layout has neither a parameter block nor a texture.
    [[nodiscard]] bool empty() const noexcept { return !blockBinding && textures.empty(); }
};

/// What a material is made of (Material::create()).
struct MaterialDesc {
    /// The vertex shader.
    assets::Asset<Shader> vertex;
    /// The fragment shader.
    assets::Asset<Shader> fragment;
    /// The pipeline state the material draws with.
    MaterialState state{};
    /// How the material's textures are filtered.
    rhi::Filter filter = rhi::Filter::Linear;
    /// Textures that instances start with, by slot name. Parameter defaults are zero; setDefault()
    /// changes them.
    std::vector<std::pair<std::string, assets::Asset<Texture>>> textures{};
    /// Shown by graphics debuggers and in validation messages.
    std::string_view debugName{};
};

/// Where a parameter's value or a slot's texture comes from. When a material or its shaders are reloaded, a
/// value that a file or the game set is kept by name, and one that nobody set takes the new default.
enum class MaterialValueSource : u8 {
    /// Nobody set it: zero, or the material's default.
    Default,
    /// A `.tmat` or `.tmatinst` file.
    File,
    /// The game, in code; a file that is reloaded does not change it.
    Code,
};

/// A shader pair with its state and parameter layout. Created from Shader assets, which it keeps loaded,
/// or loaded from a `.tmat` file (MaterialLoader).
///
/// Hot reload: when a shader was reloaded, the material is built again from it (followShaders(), which the
/// sprite pass calls before it draws), and its revision() goes up. The build before is kept until a pipeline
/// of the new one was made, so shaders that do not fit together leave what is on the screen as it is.
class Material {
public:
    /// Builds the parameter layout from the shaders' reflection, and creates the bind group layout of set 2
    /// and the sampler of its textures. The shaders must be ready (Asset::isReady()). Fails if the layout is
    /// invalid (MaterialLayout::fromReflection()), a texture names no slot, or a GPU object cannot be
    /// created.
    [[nodiscard]] static Result<Material> create(rhi::Device& device, MaterialDesc desc);

    /// Takes the shaders and GPU objects of `other`, which is empty afterwards.
    Material(Material&&) noexcept = default;
    /// Replaces this material with `other`, which is empty afterwards.
    Material& operator=(Material&&) noexcept = default;
    Material(const Material&) = delete;
    Material& operator=(const Material&) = delete;
    ~Material() = default;

    /// The shader modules and state pipelines of this material are made of.
    [[nodiscard]] rhi::ShaderModuleHandle vertexShader() const { return m_vertexModule->handle(); }
    /// The fragment shader module.
    [[nodiscard]] rhi::ShaderModuleHandle fragmentShader() const { return m_fragmentModule->handle(); }
    /// The pipeline state the material draws with.
    [[nodiscard]] const MaterialState& state() const noexcept { return m_state; }
    /// Set 2 of the shaders: the parameter block and the texture slots.
    [[nodiscard]] const MaterialLayout& layout() const noexcept { return m_layout; }
    /// The layout of set 2; null for a material without parameters or textures.
    [[nodiscard]] rhi::BindGroupLayoutHandle groupLayout() const noexcept {
        return m_groupLayout != nullptr ? m_groupLayout->handle() : rhi::BindGroupLayoutHandle{};
    }
    /// The sampler of the material's textures.
    [[nodiscard]] rhi::SamplerHandle sampler() const noexcept { return m_sampler.handle(); }
    /// The parameter block that instances start with.
    [[nodiscard]] std::span<const std::byte> defaults() const noexcept { return m_defaults; }
    /// The texture of each slot (layout().textures order) that instances start with; null handles for
    /// slots without one.
    [[nodiscard]] std::span<const rhi::TextureHandle> defaultTextures() const noexcept {
        return m_defaultTextureHandles;
    }
    /// A number unique to this material among the live ones, for sort keys.
    [[nodiscard]] u32 id() const noexcept { return m_id; }
    /// The name the material was given.
    [[nodiscard]] const std::string& name() const noexcept { return m_name; }

    /// Goes up each time the material is built again, by a hot reload of its file or of its shaders.
    [[nodiscard]] u32 revision() const noexcept { return m_revision; }
    /// Builds the material again if one of its shaders was reloaded since: a new layout, with the defaults
    /// and textures that were set kept by name and type. Shaders that do not fit together are logged once,
    /// and the material stays as it is. Whether the material changed.
    bool followShaders();
    /// Whether no pipeline of the last build was made yet, so that restorePrevious() can take it back.
    [[nodiscard]] bool isUnproven() const noexcept { return m_previous != nullptr; }
    /// The last build draws: lets go of the one before.
    void confirm() noexcept { m_previous.reset(); }
    /// The last build does not draw: back to the one before, until a shader or the file changes again.
    void restorePrevious();

    /// Sets the default of parameter `name` (see MaterialInstance::set()); false if there is no such
    /// parameter or its type differs.
    template <typename T>
    bool setDefault(std::string_view name, const T& value);

private:
    friend class MaterialLoader; // sets the defaults from JSON
    friend class PipelineCache;  // knows by the modules when a pipeline is of no use any more
    friend class SpritePass;     // as above, by the group layout

    using ShaderModule = detail::OwnedGpuObject<rhi::ShaderModuleHandle>;
    using GroupLayout = detail::OwnedGpuObject<rhi::BindGroupLayoutHandle>;

    Material() = default;

    // Makes this material `next`, with the ID it has, and keeps what it was as the previous build.
    void adopt(Material next);

    rhi::Device* m_device = nullptr;
    assets::Asset<Shader> m_vertex;
    assets::Asset<Shader> m_fragment;
    // The modules it was built from, which a reloaded shader has let go of.
    std::shared_ptr<const ShaderModule> m_vertexModule;
    std::shared_ptr<const ShaderModule> m_fragmentModule;
    u32 m_vertexVersion = 0;
    u32 m_fragmentVersion = 0;
    u32 m_revision = 0;
    std::unique_ptr<Material> m_previous;
    MaterialState m_state;
    MaterialLayout m_layout;
    std::shared_ptr<const GroupLayout> m_groupLayout; // null without parameters and textures
    rhi::Filter m_filter = rhi::Filter::Linear;
    detail::OwnedGpuObject<rhi::SamplerHandle> m_sampler;
    std::vector<std::byte> m_defaults;
    std::vector<MaterialValueSource> m_defaultSources; // of each parameter of the layout
    std::vector<assets::Asset<Texture>> m_defaultTextures;
    std::vector<rhi::TextureHandle> m_defaultTextureHandles;
    u32 m_id = 0;
    std::string m_name;
};

/// Writes `value` into a parameter block at `parameter`, if its type matches: float, int, uint, vec2, vec3,
/// vec4 (also from a Color) or mat4. An array takes its first element. False if the type differs or the
/// block is too small.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block, f32 value);
/// As above, for an int.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block, i32 value);
/// As above, for an unsigned int.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block, u32 value);
/// As above, for a vec2.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block,
                                  const Vec2& value);
/// As above, for a vec3.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block,
                                  const Vec3& value);
/// As above, for a vec4.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block,
                                  const Vec4& value);
/// As above, for a color, which fills a vec4.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block,
                                  const Color& value);
/// As above, for a mat4.
[[nodiscard]] bool writeParameter(const MaterialParameter& parameter, std::span<std::byte> block,
                                  const Mat4& value);

/// A material with parameter values and textures: the uniform buffer of its parameter block and the bind
/// group of set 2. Changing a parameter marks the block dirty; flush() writes it before a draw uses the
/// instance. When its material was built again (Material::revision()), the instance takes the new layout
/// before it draws (sync()), with the values and textures that were set kept by name and type. Created in
/// code, where the game can change it, or loaded from a `.tmatinst` file (MaterialInstanceLoader).
class MaterialInstance {
public:
    /// Starts with the material's defaults. `material` must be ready and stay alive with the instance.
    [[nodiscard]] static Result<MaterialInstance> create(rhi::Device& device,
                                                         assets::Asset<Material> material);

    /// Takes the values and GPU objects of `other`, which is empty afterwards.
    MaterialInstance(MaterialInstance&&) noexcept = default;
    /// Replaces this instance with `other`, which is empty afterwards.
    MaterialInstance& operator=(MaterialInstance&&) noexcept = default;
    MaterialInstance(const MaterialInstance&) = delete;
    MaterialInstance& operator=(const MaterialInstance&) = delete;
    ~MaterialInstance() = default;

    /// The material this instance gives values to.
    [[nodiscard]] const Material& material() const { return m_material.get(); }
    /// The asset of that material.
    [[nodiscard]] const assets::Asset<Material>& materialAsset() const noexcept { return m_material; }

    /// Takes the layout of the material if it was built again since. The sprite pass calls it before it draws
    /// with the instance; until then set() and block() have the layout from before.
    void sync() const;

    /// Sets parameter `name`: f32, i32, u32, Vec2, Vec3, Vec4, Color or Mat4, matching the shader's type.
    /// False (and nothing changes) if there is no such parameter or its type differs.
    template <typename T>
    bool set(std::string_view name, const T& value) {
        const MaterialParameter* parameter = m_layout.parameter(name);
        if (parameter == nullptr || !writeParameter(*parameter, m_block, value)) {
            return false;
        }
        m_sources[static_cast<usize>(parameter - m_layout.parameters.data())] = MaterialValueSource::Code;
        m_dirty = true;
        return true;
    }
    /// Shows `texture` in slot `name`; the instance keeps the asset loaded. False if there is no such slot,
    /// or the bind group cannot be recreated (logged).
    bool setTexture(std::string_view name, assets::Asset<Texture> texture);

    /// The parameter block as it is on the CPU.
    [[nodiscard]] std::span<const std::byte> block() const noexcept { return m_block; }
    /// Writes the parameter block to its buffer if it changed. Passes call it before drawing with the
    /// instance; the device orders the write before the frame's draws.
    void flush() const;
    /// The bind group of set 2; null for a material without parameters or textures.
    [[nodiscard]] rhi::BindGroupHandle group() const noexcept { return m_group.handle(); }

private:
    friend class MaterialInstanceLoader; // sets parameters from JSON

    MaterialInstance() = default;

    // The layout, defaults and buffer of the material as it is now, with nothing set.
    [[nodiscard]] Result<void> start() const;
    // Takes from `other` what was set by `source` or a stronger one and still has a place of its name and
    // type.
    void carry(const MaterialInstance& other, MaterialValueSource source) const;
    [[nodiscard]] Result<void> createGroup() const;
    bool setTexture(std::string_view name, assets::Asset<Texture> texture, MaterialValueSource source);

    rhi::Device* m_device = nullptr;
    assets::Asset<Material> m_material;
    // What follows the material is changed by sync(), which a draw with a const instance calls.
    mutable MaterialLayout m_layout; // the material's, of m_revision
    mutable u32 m_revision = 0;
    mutable std::vector<std::byte> m_block;
    mutable std::vector<MaterialValueSource> m_sources; // of each parameter
    mutable bool m_dirty = false;
    mutable detail::OwnedGpuObject<rhi::BufferHandle> m_buffer;
    mutable std::vector<assets::Asset<Texture>> m_textureAssets;
    mutable std::vector<rhi::TextureHandle> m_textures;
    mutable std::vector<MaterialValueSource> m_textureSources; // of each slot
    mutable detail::OwnedGpuObject<rhi::BindGroupHandle> m_group;
};

/// Loads Material assets from material files (`.tmat`; `.json` too, the name of files made before
/// docs/adr/0039):
///
///     {
///       "vertex": "assets://shaders/glow.vert.tshader",      // required
///       "fragment": "assets://shaders/glow.frag.tshader",    // required
///       "blend": "alpha",           // opaque | alpha | premultiplied | additive
///       "depthTest": false, "depthWrite": false,
///       "cull": "none",             // none | front | back
///       "filter": "linear",         // nearest | linear, for the textures
///       "parameters": {"tint": [1, 0.5, 0, 1], "speed": 2},
///       "textures": {"noise": "assets://noise.png"}
///     }
///
/// Shaders and textures load as dependencies. Numbers fill scalars, arrays of 2 to 4 numbers vectors and
/// arrays of 16 numbers (column by column) matrices. Errors (InvalidData) name the field.
///
/// Hot reload builds the material again from the changed file; defaults that the game set in code are kept.
class MaterialLoader final : public assets::AssetLoader<Material> {
public:
    /// A loader that makes the materials' GPU objects on `device`, which must outlive it.
    explicit MaterialLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Material".
    [[nodiscard]] std::string_view typeName() const override { return "Material"; }

    /// {"tmat", "json"}: asset types are part of the key, so other JSON assets have their own loaders.
    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<Material> load(assets::AssetLoadContext& context,
                                        std::span<const std::byte> bytes) override;
    /// Builds `asset` again from the changed file; on failure it keeps what it had.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      Material& asset) override;
    /// Names the shaders and textures as dependencies, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;

private:
    rhi::Device* m_device;
};

/// Loads MaterialInstance assets from material instance files (`.tmatinst`; `.json` too, the name of files
/// made before docs/adr/0039): {"material": "<path>", "parameters": {...}, "textures": {...}}, with
/// parameters and textures as in MaterialLoader, over the material's defaults. Hot reload takes the changed
/// file's values, except for those that the game set in code.
class MaterialInstanceLoader final : public assets::AssetLoader<MaterialInstance> {
public:
    /// A loader that makes the instances' GPU objects on `device`, which must outlive it.
    explicit MaterialInstanceLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Material instance".
    [[nodiscard]] std::string_view typeName() const override { return "Material instance"; }

    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<MaterialInstance> load(assets::AssetLoadContext& context,
                                                std::span<const std::byte> bytes) override;
    /// Gives `asset` the values of the changed file; on failure it keeps what it had.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      MaterialInstance& asset) override;
    /// Names the material and textures as dependencies, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;

private:
    rhi::Device* m_device;
};

template <typename T>
bool Material::setDefault(std::string_view name, const T& value) {
    const MaterialParameter* parameter = m_layout.parameter(name);
    if (parameter == nullptr || !writeParameter(*parameter, m_defaults, value)) {
        return false;
    }
    m_defaultSources[static_cast<usize>(parameter - m_layout.parameters.data())] = MaterialValueSource::Code;
    return true;
}

} // namespace teserra::renderer
