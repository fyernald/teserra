#pragma once

// Graphics pipelines: shaders, vertex layout, every piece of fixed-function state and the formats of the
// render targets, baked into one immutable object (docs/architecture/rhi.md#graphics-pipelines). There are
// no commands that change blend, depth or raster state; a different state is a different pipeline.

#include <teserra/core/flags.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/limits.hpp>
#include <teserra/rhi/sampler.hpp>

#include <array>
#include <span>
#include <string_view>

namespace teserra::rhi {

/// Whether a vertex buffer advances per vertex or per instance.
enum class VertexStepRate : u8 {
    PerVertex,
    PerInstance,
};

/// One vertex buffer binding of a pipeline; its index is the binding slot used by draws.
struct VertexBufferLayout {
    /// Bytes between consecutive elements.
    u32 stride = 0;
    /// Whether the buffer advances for every vertex or for every instance.
    VertexStepRate stepRate = VertexStepRate::PerVertex;
};

/// One vertex shader input.
struct VertexAttribute {
    /// The shader's `layout(location = N)`.
    u32 location = 0;
    /// Index into GraphicsPipelineDesc::vertexBuffers.
    u32 bufferIndex = 0;
    /// The type of the input in the shader.
    VertexFormat format = VertexFormat::Float;
    /// Byte offset within an element of the buffer.
    u32 offset = 0;
};

/// How vertices are assembled into primitives.
enum class PrimitiveTopology : u8 {
    TriangleList,
    TriangleStrip,
    LineList,
    LineStrip,
    PointList,
};

/// Which triangle faces are discarded.
enum class CullMode : u8 {
    None,
    Front,
    Back,
};

/// Winding of front-facing triangles, as seen in the RHI's top-left-origin framebuffer.
enum class FrontFace : u8 {
    CounterClockwise,
    Clockwise,
};

/// Whether triangles are filled or drawn as outlines (debug views).
enum class FillMode : u8 {
    Fill,
    Line,
};

/// Depth offset applied to rasterized fragments, e.g. against shadow acne.
struct DepthBias {
    /// A bias that is the same for every fragment, in units of the smallest depth difference.
    f32 constantFactor = 0.0F;
    /// A bias that grows with the slope of the triangle.
    f32 slopeFactor = 0.0F;
    /// Largest absolute bias; 0 for no clamp.
    f32 clamp = 0.0F;
};

/// How triangles become fragments: culling, winding, fill and depth bias.
struct RasterState {
    /// Which faces are discarded.
    CullMode cullMode = CullMode::None;
    /// The winding of the faces that count as front.
    FrontFace frontFace = FrontFace::CounterClockwise;
    /// Whether triangles are filled or drawn as outlines.
    FillMode fillMode = FillMode::Fill;
    /// The depth offset.
    DepthBias depthBias{};
};

/// Depth test and write. Stencil state is future work and will be added here.
struct DepthStencilState {
    /// Whether fragments are compared with the stored depth.
    bool depthTest = false;
    /// Whether passing fragments write their depth.
    bool depthWrite = false;
    /// Passes when it compares the fragment's depth with the stored one as true. Depth is 0 (near) to 1
    /// (far).
    CompareOp depthCompare = CompareOp::Less;
};

/// Multiplier of a source or destination value in blending.
enum class BlendFactor : u8 {
    Zero,
    One,
    SrcColor,
    OneMinusSrcColor,
    DstColor,
    OneMinusDstColor,
    SrcAlpha,
    OneMinusSrcAlpha,
    DstAlpha,
    OneMinusDstAlpha,
};

/// How the weighted source and destination are combined.
enum class BlendOp : u8 {
    Add,
    Subtract,
    ReverseSubtract,
    Min,
    Max,
};

/// Color components a pipeline writes.
enum class ColorWriteMask : u8 {
    None = 0,
    Red = 1U << 0U,
    Green = 1U << 1U,
    Blue = 1U << 2U,
    Alpha = 1U << 3U,
    All = Red | Green | Blue | Alpha,
};
TESERRA_FLAGS(ColorWriteMask)

/// Blending of one color target. Disabled blending writes the source color.
struct BlendState {
    /// Whether blending is on; off writes the source color.
    bool enabled = false;
    /// The multiplier of the source color.
    BlendFactor srcColor = BlendFactor::One;
    /// The multiplier of the stored color.
    BlendFactor dstColor = BlendFactor::Zero;
    /// How the color of the source and the stored one are combined.
    BlendOp colorOp = BlendOp::Add;
    /// The multiplier of the source alpha.
    BlendFactor srcAlpha = BlendFactor::One;
    /// The multiplier of the stored alpha.
    BlendFactor dstAlpha = BlendFactor::Zero;
    /// How the alpha of the source and the stored one are combined.
    BlendOp alphaOp = BlendOp::Add;
    /// Which color components are written.
    ColorWriteMask writeMask = ColorWriteMask::All;
};

/// Formats of the render targets a pipeline draws into; a render pass using the pipeline must match.
struct RenderTargetLayout {
    /// One per color attachment; Format::Undefined for unused slots. Used slots come first.
    std::array<Format, kMaxColorAttachments> colorFormats{};
    /// Format::Undefined without a depth-stencil attachment.
    Format depthStencilFormat = Format::Undefined;
    /// The samples per pixel of the targets.
    u32 sampleCount = 1;
};

/// Creation parameters of a graphics pipeline.
struct GraphicsPipelineDesc {
    /// The vertex shader module.
    ShaderModuleHandle vertexShader{};
    /// The fragment shader module.
    ShaderModuleHandle fragmentShader{};
    /// Bind group layouts the shaders use (iteration 6); null for shaders without resources.
    PipelineLayoutHandle layout{};
    /// Indexed by VertexAttribute::bufferIndex and by the draw's vertex buffer slot. Only read during
    /// creation, like vertexAttributes.
    std::span<const VertexBufferLayout> vertexBuffers{};
    /// The vertex shader inputs, read during creation.
    std::span<const VertexAttribute> vertexAttributes{};
    /// How vertices are assembled into primitives.
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    /// Culling, winding, fill and depth bias.
    RasterState raster{};
    /// Depth test and write.
    DepthStencilState depthStencil{};
    /// Indexed like targets.colorFormats. A C array, like RenderPassDesc::colorAttachments, so that
    /// `.colorBlend = {{.enabled = true, ...}}` needs no third pair of braces.
    BlendState colorBlend[kMaxColorAttachments]{}; // NOLINT(modernize-avoid-c-arrays)
    /// The formats of the targets the pipeline draws into.
    RenderTargetLayout targets{};
    /// Shown by graphics debuggers and in validation messages.
    std::string_view debugName{};
};

/// Creation parameters of a compute pipeline (ADR-0043): one compute shader and the bind group layouts it
/// uses. Dispatched inside a compute pass (CommandList::beginComputePass()).
struct ComputePipelineDesc {
    /// A shader module of ShaderStage::Compute.
    ShaderModuleHandle shader{};
    /// Bind group layouts and push constants the shader uses; null for a shader without resources.
    PipelineLayoutHandle layout{};
    /// Shown by graphics debuggers and in validation messages.
    std::string_view debugName{};
};

} // namespace teserra::rhi
