#pragma once

// 2D lighting (docs/architecture/renderer.md#2d-lighting), used by the sprite pass: a light buffer per view,
// cleared to the ambient color, into which every point light adds its quad, then multiplied over the view's
// lit sprites.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/render_pass.hpp>
#include <teserra/renderer/upload_ring.hpp>
#include <teserra/rhi/device.hpp>

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace teserra::renderer {

class Lighting2D {
public:
    [[nodiscard]] static Result<std::unique_ptr<Lighting2D>> create(rhi::Device& device,
                                                                    rhi::BindGroupLayoutHandle frameLayout,
                                                                    rhi::BindGroupLayoutHandle textureLayout);
    ~Lighting2D();

    Lighting2D(const Lighting2D&) = delete;
    Lighting2D& operator=(const Lighting2D&) = delete;
    Lighting2D(Lighting2D&&) = delete;
    Lighting2D& operator=(Lighting2D&&) = delete;

    /// Uploads the frame's lights once, for every view's buffer.
    void prepare(UploadRing& uploads, std::span<const LightDrawItem> lights);
    /// Renders view `view`'s light buffer of `size` pixels. Outside render passes.
    void renderBuffer(PassContext& context, rhi::CommandList& commands, usize view, UVec2 size,
                      const Color& ambient);
    /// Multiplies the current viewport by view `view`'s light buffer, or shows it when `show`. Inside the
    /// render pass of `target`; binds its own pipeline and group.
    void apply(rhi::CommandList& commands, usize view, const FrameTarget& target, bool show);

private:
    struct Buffer {
        rhi::TextureHandle texture{};
        rhi::BindGroupHandle group{};
        UVec2 size{0U};
    };
    struct ApplyPipeline {
        rhi::Format format = rhi::Format::Undefined;
        rhi::Format depthFormat = rhi::Format::Undefined;
        bool show = false;
        rhi::GraphicsPipelineHandle pipeline{};
    };

    explicit Lighting2D(rhi::Device& device)
        : m_device(device) {}
    [[nodiscard]] rhi::GraphicsPipelineHandle applyPipeline(const FrameTarget& target, bool show);
    [[nodiscard]] Buffer& buffer(usize view, UVec2 size);
    void destroy(Buffer& buffer);

    rhi::Device& m_device;
    rhi::BindGroupLayoutHandle m_textureLayout{};
    rhi::PipelineLayoutHandle m_lightLayout{};
    rhi::PipelineLayoutHandle m_applyLayout{};
    rhi::ShaderModuleHandle m_lightVertex{};
    rhi::ShaderModuleHandle m_lightFragment{};
    rhi::ShaderModuleHandle m_applyVertex{};
    rhi::ShaderModuleHandle m_applyFragment{};
    rhi::GraphicsPipelineHandle m_lightPipeline{};
    rhi::SamplerHandle m_sampler{};
    std::vector<ApplyPipeline> m_applyPipelines;
    std::vector<Buffer> m_buffers;
    std::optional<UploadRing::Allocation> m_instances;
    u32 m_lightCount = 0;
};

} // namespace teserra::renderer
