#pragma once

// The debug pass (docs/architecture/renderer.md#debug-draw): draws FramePacket::debugLines over what the
// passes before it drew, for every view, with the built-in debug_lines material; or, as the pass of
// DebugLayer::Under added before the scene's passes, FramePacket::debugUnderlay under the scene.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/render_pass.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/handles.hpp>

#include <memory>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// What the last frame drew.
struct DebugPassStats {
    /// How many lines the frame drew.
    u32 lines = 0;
    /// How many draw calls the lines took.
    u32 drawCalls = 0;
};

/// Which lines a debug pass draws, and so where it goes among the renderer's passes.
enum class DebugLayer : u8 {
    /// FramePacket::debugLines, over the scene: added after the scene's passes.
    Over,
    /// FramePacket::debugUnderlay, under the scene: added before the scene's passes, it clears a target it
    /// is the first to draw into (PassContext::firstLoad()), and the passes after it draw over its lines.
    Under,
};

/// Loads the target of each view (keeps what is there) and draws the frame's debug lines, one draw call per
/// view; consecutive views with the same target share a render pass. The pipeline of each target layout is
/// created when first needed; a steady-state frame creates nothing and
/// allocates nothing. A frame without lines records nothing.
class DebugPass final : public RenderPass {
public:
    /// `frameLayout` is Renderer::frameGroupLayout(), set 0 of the pass's pipelines.
    [[nodiscard]] static Result<std::unique_ptr<DebugPass>>
    create(rhi::Device& device, rhi::BindGroupLayoutHandle frameLayout, DebugLayer layer = DebugLayer::Over);
    ~DebugPass() override;

    DebugPass(const DebugPass&) = delete;
    DebugPass& operator=(const DebugPass&) = delete;
    DebugPass(DebugPass&&) = delete;
    DebugPass& operator=(DebugPass&&) = delete;

    /// RenderPass interface: "Debug" ("Debug underlay" under the scene), reading and writing SceneColor.
    [[nodiscard]] std::string_view name() const override {
        return m_layer == DebugLayer::Under ? "Debug underlay" : "Debug";
    }
    void declare(PassBuilder& builder) override;
    void execute(PassContext& context, rhi::CommandList& commands) override;

    /// What the last frame drew.
    [[nodiscard]] const DebugPassStats& stats() const noexcept { return m_stats; }

private:
    struct Pipeline {
        rhi::Format format = rhi::Format::Undefined;
        rhi::Format depthFormat = rhi::Format::Undefined;
        rhi::GraphicsPipelineHandle pipeline;
    };

    DebugPass(rhi::Device& device, DebugLayer layer) noexcept
        : m_device(device), m_layer(layer) {}

    [[nodiscard]] rhi::GraphicsPipelineHandle pipeline(const FrameTarget& target);

    rhi::Device& m_device;
    DebugLayer m_layer;
    rhi::ShaderModuleHandle m_vertexShader;
    rhi::ShaderModuleHandle m_fragmentShader;
    rhi::PipelineLayoutHandle m_pipelineLayout;
    std::vector<Pipeline> m_pipelines;
    DebugPassStats m_stats;
};

} // namespace teserra::renderer
