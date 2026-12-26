#pragma once

// Render passes (docs/architecture/renderer.md#frame-structure). A pass declares the frame resources it reads
// and writes, then records its commands. In v1 passes run in the order they were added and the declarations
// guard against undeclared use; a render graph will order passes and insert barriers from the same
// declarations.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/render_pass.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace teserra::renderer {

class UploadRing;

/// The frame resources passes read and write (docs/architecture/renderer.md#render-targets).
enum class PassResource : u8 {
    /// The main scene target, color and depth, which views render into unless their camera has a target of
    /// its own. Declaring it also covers the targets of views (PassContext::viewTarget()).
    SceneColor,
    /// The texture the frame is presented from, usually the swapchain image. The renderer's composite pass
    /// writes it after every other pass, from SceneColor.
    Output,
};

/// The textures of a frame resource.
struct FrameTarget {
    /// The color texture.
    rhi::TextureHandle texture{};
    /// The format of the color texture.
    rhi::Format format = rhi::Format::Undefined;
    /// The size in texels.
    UVec2 size{0U};
    /// The depth attachment that goes with `texture`; null without one.
    rhi::TextureHandle depthTexture{};
    /// Format::Undefined without depth.
    rhi::Format depthFormat = rhi::Format::Undefined;

    /// The attachment formats of render passes into this target, for pipelines that draw into it.
    [[nodiscard]] rhi::RenderTargetLayout layout() const noexcept {
        return {.colorFormats = {format}, .depthStencilFormat = depthFormat};
    }
};

/// What a pass declares in RenderPass::declare().
class PassBuilder {
public:
    /// Declares that the pass reads, or writes, `resource`.
    void reads(PassResource resource) noexcept { m_reads |= bit(resource); }
    /// Declares that the pass writes `resource`.
    void writes(PassResource resource) noexcept { m_writes |= bit(resource); }

    /// What the pass declared: reads, writes, or either.
    [[nodiscard]] bool readsResource(PassResource resource) const noexcept {
        return (m_reads & bit(resource)) != 0;
    }
    /// Whether the pass declared that it writes `resource`.
    [[nodiscard]] bool writesResource(PassResource resource) const noexcept {
        return (m_writes & bit(resource)) != 0;
    }
    /// Whether the pass declared that it reads or writes `resource`.
    [[nodiscard]] bool usesResource(PassResource resource) const noexcept {
        return readsResource(resource) || writesResource(resource);
    }

private:
    [[nodiscard]] static constexpr u32 bit(PassResource resource) noexcept {
        return 1U << static_cast<u32>(resource);
    }

    u32 m_reads = 0;
    u32 m_writes = 0;
};

/// What a pass works with while it records, valid during RenderPass::execute().
class PassContext {
public:
    /// The device the frame records for.
    [[nodiscard]] rhi::Device& device() const noexcept { return *m_device; }
    /// The frame's render data, such as its sprites.
    [[nodiscard]] const FramePacket& packet() const noexcept { return *m_packet; }
    /// Upload memory of the current frame, for vertices, indices and uniforms.
    [[nodiscard]] UploadRing& uploads() const noexcept { return *m_uploads; }
    /// The frame's views, sorted by RenderView::order.
    [[nodiscard]] std::span<const RenderView> views() const noexcept { return m_views; }
    /// The device's frame slot, which the frame's per-slot GPU objects are indexed by.
    [[nodiscard]] u32 frameSlot() const noexcept { return m_device->frameSlot(); }
    /// The textures of `resource`. Asserts that the pass declared it in declare().
    [[nodiscard]] const FrameTarget& target(PassResource resource) const;
    /// The target view `view` (an index into views()) renders into: its camera's render target, or the main
    /// scene target. Asserts that the pass declared SceneColor.
    [[nodiscard]] const FrameTarget& viewTarget(usize view) const;
    /// Binds the camera of view `view` (an index into views()) at set 0, rhi::kFrameGroup. Pipelines include
    /// Renderer::frameGroupLayout() at set 0 of their layout. Call it inside a render pass.
    void bindView(rhi::CommandList& commands, usize view) const;
    /// Binds `camera` at set 0 like bindView(), for a pass that draws through a camera of its own, such as
    /// the UI. It is uploaded now. Call it inside a render pass.
    void bindCamera(rhi::CommandList& commands, const CameraData& camera) const;
    /// How the pass's render pass into `texture` starts: Clear for the frame's first render pass into it,
    /// whichever pass records it, and Load for every later one, so a pass can draw under another one's
    /// picture. Marks `texture` as cleared.
    [[nodiscard]] rhi::LoadOp firstLoad(rhi::TextureHandle texture);
    /// Whether a render pass of the frame has begun with `texture` already (firstLoad()).
    [[nodiscard]] bool isCleared(rhi::TextureHandle texture) const noexcept;

private:
    friend class Renderer;

    PassContext() = default;

    rhi::Device* m_device = nullptr;
    const FramePacket* m_packet = nullptr;
    UploadRing* m_uploads = nullptr;
    std::span<const RenderView> m_views{};
    std::span<const u32> m_viewOffsets{};
    rhi::BindGroupHandle m_frameGroup{};
    const FrameTarget* m_scene = nullptr;
    const FrameTarget* m_output = nullptr;
    std::span<const FrameTarget> m_viewTargets{};
    std::vector<rhi::TextureHandle>* m_cleared = nullptr;
    const PassBuilder* m_declared = nullptr;
    std::string_view m_passName{};
};

/// A step of the frame, such as drawing the scene's sprites or debug shapes.
class RenderPass {
public:
    RenderPass() = default;
    virtual ~RenderPass() = default;

    RenderPass(const RenderPass&) = delete;
    RenderPass& operator=(const RenderPass&) = delete;
    RenderPass(RenderPass&&) = delete;
    RenderPass& operator=(RenderPass&&) = delete;

    /// Shown by graphics debuggers around the pass's commands and in messages; at most
    /// rhi::kMaxDebugLabelLength characters.
    [[nodiscard]] virtual std::string_view name() const = 0;
    /// Declares the resources the pass reads and writes; called once, when the pass is added.
    virtual void declare(PassBuilder& builder) = 0;
    /// Records the pass's commands for the frame. Render passes it begins must also end in it.
    virtual void execute(PassContext& context, rhi::CommandList& commands) = 0;
};

} // namespace teserra::renderer
