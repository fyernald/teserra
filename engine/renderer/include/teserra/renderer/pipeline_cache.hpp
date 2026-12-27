#pragma once

// The pipeline cache (docs/architecture/renderer.md#materials-shaders-and-uniforms): pipelines are created
// when first needed and kept, keyed by the shaders and layout, the material's state, the vertex layout and
// the target layout. Creation is logged at Debug and never happens on a per-draw path.

#include <teserra/core/types.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/pipeline.hpp>

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// A vertex layout as RHI data. Layouts are compared by the address of their attributes, so each one is a
/// constant such as kSpriteVertexAttributes.
struct VertexLayoutRef {
    /// The vertex buffer bindings.
    std::span<const rhi::VertexBufferLayout> buffers{};
    /// The vertex shader inputs.
    std::span<const rhi::VertexAttribute> attributes{};
};

/// What a pipeline is made of.
struct PipelineKey {
    /// The vertex shader module.
    rhi::ShaderModuleHandle vertexShader{};
    /// The fragment shader module.
    rhi::ShaderModuleHandle fragmentShader{};
    /// The pipeline layout.
    rhi::PipelineLayoutHandle layout{};
    /// Blending, depth and culling.
    MaterialState state{};
    /// The layout of the vertices.
    VertexLayoutRef vertexLayout{};
    /// The format of the color target.
    rhi::Format colorFormat = rhi::Format::Undefined;
    /// The format of the depth target; Undefined for a pass without one.
    rhi::Format depthFormat = rhi::Format::Undefined;
};

/// Creates pipelines on first use and keeps them until it is destroyed or they are forgotten. Lookups go
/// through a small array: a steady-state frame allocates nothing.
class PipelineCache {
public:
    /// A cache that creates its pipelines on `device`, which must outlive it.
    explicit PipelineCache(rhi::Device& device) noexcept
        : m_device(device) {}
    ~PipelineCache();

    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;
    PipelineCache(PipelineCache&&) = delete;
    PipelineCache& operator=(PipelineCache&&) = delete;

    /// The pipeline of `key`, created now if needed (logged at Debug with `debugName`); null if creation
    /// failed, which is logged once and remembered.
    [[nodiscard]] rhi::GraphicsPipelineHandle get(const PipelineKey& key, std::string_view debugName);
    /// As above for the pipeline `key` of `material`, named after it. Once the material was built again from
    /// other shaders (a hot reload) and nothing has the old modules any more, the pipeline is destroyed when
    /// the cache makes its next one.
    [[nodiscard]] rhi::GraphicsPipelineHandle get(const PipelineKey& key, const Material& material);
    /// Destroys the pipelines that use `shader`, e.g. before a material's shaders unload.
    void forget(rhi::ShaderModuleHandle shader);

    /// How many pipelines the cache keeps.
    [[nodiscard]] usize size() const noexcept { return m_entries.size(); }

private:
    struct Entry {
        PipelineKey key;
        rhi::GraphicsPipelineHandle pipeline;
        bool ofMaterial = false; // whether the modules say when the pipeline is of no use
        std::weak_ptr<const void> vertexModule{};
        std::weak_ptr<const void> fragmentModule{};
    };

    [[nodiscard]] const Entry* find(const PipelineKey& key) const noexcept;
    Entry& create(const PipelineKey& key, std::string_view debugName);

    rhi::Device& m_device;
    std::vector<Entry> m_entries;
};

} // namespace teserra::renderer
