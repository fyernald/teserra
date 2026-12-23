#pragma once

// 2D lighting (docs/architecture/renderer.md#2d-lighting), used by the sprite pass: a light buffer per view,
// cleared to the ambient color, into which every point light adds its quad (or, with shadows, the triangles
// it reaches), then multiplied over the view's lit sprites.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/camera.hpp>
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

    /// Uploads the frame's lights once, for every view's buffer: the whole squares of `lights`, and the
    /// triangles of `areas` in `areaVertices`.
    void prepare(UploadRing& uploads, std::span<const LightDrawItem> lights,
                 std::span<const LightAreaDrawItem> areas, std::span<const Vec2> areaVertices);
    /// Renders view `view`'s light buffer of `size` pixels. Outside render passes.
    void renderBuffer(PassContext& context, rhi::CommandList& commands, usize view, UVec2 size,
                      const Color& ambient);
    /// The same for a pixel-art buffer over `grid`, with `bands` steps of falloff (0: smooth), dithered or
    /// not.
    void renderPixelBuffer(PassContext& context, rhi::CommandList& commands, usize view,
                           const LightGrid& grid, const Color& ambient, u32 bands, bool dither);
    /// Multiplies the current viewport by view `view`'s light buffer, or shows it when `show`. Inside the
    /// render pass of `target`; binds its own pipeline and groups, set 0 included for a pixel-art buffer.
    void apply(PassContext& context, rhi::CommandList& commands, usize view, const FrameTarget& target,
               bool show);

private:
    struct Buffer {
        rhi::TextureHandle texture{};
        rhi::BindGroupHandle group{};
        UVec2 size{0U};
        // A pixel-art buffer is sampled nearest, and applied over what its grid covers.
        bool pixelated = false;
        std::optional<LightGrid> grid;
    };
    // The vertices of one LightAreaDrawItem in the uploaded area vertices.
    struct AreaDraw {
        u32 firstVertex = 0;
        u32 vertexCount = 0;
    };
    struct ApplyPipeline {
        rhi::Format format = rhi::Format::Undefined;
        rhi::Format depthFormat = rhi::Format::Undefined;
        bool show = false;
        bool pixelated = false;
        rhi::GraphicsPipelineHandle pipeline{};
    };

    explicit Lighting2D(rhi::Device& device)
        : m_device(device) {}
    [[nodiscard]] rhi::GraphicsPipelineHandle applyPipeline(const FrameTarget& target, bool show,
                                                            bool pixelated);
    [[nodiscard]] Buffer& buffer(usize view, UVec2 size, bool pixelated);
    // Every light adds to the buffer; `area` reads a position per vertex and the light per instance.
    [[nodiscard]] Result<rhi::GraphicsPipelineHandle> lightPipeline(rhi::ShaderModuleHandle vertex,
                                                                    rhi::ShaderModuleHandle fragment,
                                                                    rhi::PipelineLayoutHandle layout,
                                                                    bool area, const char* name);
    // Draws the uploaded lights into the bound light buffer, with `square` for the whole squares and `area`
    // for the triangles; `bind` binds the camera and the push constants after each pipeline.
    template <typename Bind>
    void drawLights(rhi::CommandList& commands, rhi::GraphicsPipelineHandle square,
                    rhi::GraphicsPipelineHandle area, const Bind& bind);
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
    rhi::ShaderModuleHandle m_areaVertex{};
    rhi::GraphicsPipelineHandle m_areaPipeline{};
    rhi::SamplerHandle m_sampler{};
    // The pixel-art mode, apart from the smooth one so that it draws as it always has.
    rhi::PipelineLayoutHandle m_pixelLightLayout{};
    rhi::PipelineLayoutHandle m_pixelApplyLayout{};
    rhi::ShaderModuleHandle m_pixelLightVertex{};
    rhi::ShaderModuleHandle m_pixelLightFragment{};
    rhi::ShaderModuleHandle m_pixelApplyVertex{};
    rhi::GraphicsPipelineHandle m_pixelLightPipeline{};
    rhi::ShaderModuleHandle m_pixelAreaVertex{};
    rhi::GraphicsPipelineHandle m_pixelAreaPipeline{};
    rhi::SamplerHandle m_pixelSampler{};
    std::vector<ApplyPipeline> m_applyPipelines;
    std::vector<Buffer> m_buffers;
    std::optional<UploadRing::Allocation> m_instances;
    u32 m_lightCount = 0;
    std::optional<UploadRing::Allocation> m_areaVertices;
    std::vector<AreaDraw> m_areaDraws;
};

} // namespace teserra::renderer
