#pragma once

// The post-process chain (docs/architecture/renderer.md#post-processing), run by the renderer between the
// scene's passes and the composite: bloom into the scene target, a graded copy of it, and a vignette over
// whichever of the two is presented. Textures and pipelines are created
// when an effect first needs them.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/post_process.hpp>
#include <teserra/renderer/render_pass.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/handles.hpp>

#include <array>
#include <memory>
#include <vector>

namespace teserra::renderer {

class PostChain {
public:
    [[nodiscard]] static Result<std::unique_ptr<PostChain>> create(rhi::Device& device);
    ~PostChain();

    PostChain(const PostChain&) = delete;
    PostChain& operator=(const PostChain&) = delete;
    PostChain(PostChain&&) = delete;
    PostChain& operator=(PostChain&&) = delete;

    /// Records the enabled effects over `scene`, outside render passes, and returns what to present: `scene`
    /// itself, or the graded copy. Records nothing when no effect is enabled.
    [[nodiscard]] FrameTarget run(rhi::CommandList& commands, const FrameTarget& scene,
                                  const PostProcess& settings);

private:
    /// What a pipeline draws; each has one fragment shader and one blend state.
    enum class Step : u8 {
        BloomDown,
        BloomUp,
        Grade,
        Vignette
    };

    struct Pipeline {
        Step step = Step::BloomDown;
        rhi::Format format = rhi::Format::Undefined;
        rhi::GraphicsPipelineHandle pipeline{};
    };

    /// A texture the chain renders into and samples.
    struct Image {
        rhi::TextureHandle texture{};
        rhi::BindGroupHandle group{};
        UVec2 size{0U};
        rhi::Format format = rhi::Format::Undefined;
    };

    /// The push constants of the chain's fragment shaders.
    struct Constants {
        Vec4 first{0.0F};
        Vec4 second{0.0F};
    };

    explicit PostChain(rhi::Device& device) noexcept
        : m_device(device) {}

    [[nodiscard]] rhi::GraphicsPipelineHandle pipeline(Step step, rhi::Format format);
    [[nodiscard]] rhi::BindGroupHandle createGroup(rhi::TextureHandle texture);
    /// The group that samples the scene target, recreated when the target is.
    [[nodiscard]] rhi::BindGroupHandle sceneGroup(rhi::TextureHandle texture);
    /// Makes `image` a render target of `size` and `format`; false if it could not be.
    [[nodiscard]] bool resize(Image& image, UVec2 size, rhi::Format format, const char* name);
    void destroy(Image& image) noexcept;
    /// One render pass into `target` that draws a full-screen triangle, sampling `group` unless it is null.
    void draw(rhi::CommandList& commands, rhi::TextureHandle target, UVec2 size, rhi::LoadOp load,
              rhi::GraphicsPipelineHandle drawPipeline, rhi::BindGroupHandle group,
              const Constants& constants);
    void bloom(rhi::CommandList& commands, const FrameTarget& scene, const Bloom& settings);

    rhi::Device& m_device;
    rhi::ShaderModuleHandle m_vertex{};
    std::array<rhi::ShaderModuleHandle, 4> m_fragments{}; ///< by Step
    rhi::BindGroupLayoutHandle m_textureLayout{};
    rhi::PipelineLayoutHandle m_sampledLayout{};
    rhi::PipelineLayoutHandle m_plainLayout{}; ///< without a texture, for the vignette
    rhi::SamplerHandle m_sampler{};
    std::vector<Pipeline> m_pipelines;
    std::array<Image, kMaxBloomLevels> m_mips{};
    Image m_graded{};
    rhi::TextureHandle m_sceneTexture{};
    rhi::BindGroupHandle m_sceneGroup{};
};

} // namespace teserra::renderer
