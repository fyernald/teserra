#pragma once

// Handles of RHI objects (docs/architecture/rhi.md#handles-and-resource-lifetime). The device that created
// an object owns it; a handle is a non-owning reference that becomes stale when the object is destroyed.
// The default value is the null handle.

#include <teserra/core/handle.hpp>

namespace teserra::rhi {

/// Handles of buffers, textures, samplers and shader modules.
using BufferHandle = Handle<struct BufferTag>;
/// A texture.
using TextureHandle = Handle<struct TextureTag>;
/// A sampler.
using SamplerHandle = Handle<struct SamplerTag>;
/// One compiled shader stage.
using ShaderModuleHandle = Handle<struct ShaderModuleTag>;
/// Shape of a group of shader resources (iteration 6).
using BindGroupLayoutHandle = Handle<struct BindGroupLayoutTag>;
/// Ordered bind group layouts of a pipeline (iteration 6).
using PipelineLayoutHandle = Handle<struct PipelineLayoutTag>;
/// Concrete resources matching a bind group layout (iteration 6).
using BindGroupHandle = Handle<struct BindGroupTag>;
/// A graphics pipeline: shaders and fixed-function state.
using GraphicsPipelineHandle = Handle<struct GraphicsPipelineTag>;
/// A compute shader and its layout (ADR-0043).
using ComputePipelineHandle = Handle<struct ComputePipelineTag>;

} // namespace teserra::rhi
