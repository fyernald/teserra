#pragma once

// The arguments of CommandList's commands (docs/architecture/rhi.md#command-recording-and-submission): the
// structs games pass to draw, bind, copy and set the viewport and scissor.

#include <teserra/core/types.hpp>
#include <teserra/rhi/handles.hpp>

namespace teserra::rhi {

/// A vertex buffer bound to a slot, read from `offset` bytes on.
struct VertexBufferBinding {
    /// The buffer to read vertices from.
    BufferHandle buffer{};
    /// Where the vertices start in the buffer, in bytes.
    u64 offset = 0;
};

/// The area of the render targets that draws map to, in pixels from the top-left corner, and the depth
/// range they map to.
struct Viewport {
    /// The left edge in pixels.
    f32 x = 0.0F;
    /// The top edge in pixels.
    f32 y = 0.0F;
    /// The width in pixels.
    f32 width = 0.0F;
    /// The height in pixels.
    f32 height = 0.0F;
    /// The depth that the clip depth 0 maps to.
    f32 minDepth = 0.0F;
    /// The depth that the clip depth 1 maps to.
    f32 maxDepth = 1.0F;
};

/// The area of the render targets that draws may write, in pixels from the top-left corner.
struct ScissorRect {
    /// The left edge in pixels.
    u32 x = 0;
    /// The top edge in pixels.
    u32 y = 0;
    /// The width in pixels.
    u32 width = 0;
    /// The height in pixels.
    u32 height = 0;
};

/// A non-indexed draw. Also the layout of the arguments that drawIndirect() reads from a buffer.
struct DrawArgs {
    /// How many vertices each instance draws.
    u32 vertexCount = 0;
    /// How many instances to draw.
    u32 instanceCount = 1;
    /// The index of the first vertex.
    u32 firstVertex = 0;
    /// The index of the first instance.
    u32 firstInstance = 0;
};

/// An indexed draw, with indices from the bound index buffer. Also the layout of the arguments that
/// drawIndexedIndirect() reads from a buffer.
struct DrawIndexedArgs {
    /// How many indices each instance draws.
    u32 indexCount = 0;
    /// How many instances to draw.
    u32 instanceCount = 1;
    /// The position of the first index in the index buffer, in indices.
    u32 firstIndex = 0;
    /// Added to each index before it selects a vertex.
    i32 vertexOffset = 0;
    /// The index of the first instance.
    u32 firstInstance = 0;
};

/// The workgroups of a dispatch, per dimension (ADR-0043). Also the layout of the arguments that
/// dispatchIndirect() reads from a buffer.
struct DispatchArgs {
    /// Workgroups along X.
    u32 x = 1;
    /// Workgroups along Y.
    u32 y = 1;
    /// Workgroups along Z.
    u32 z = 1;
};

// The indirect argument layouts are those of OpenGL and Vulkan, so a shader writes them as tightly packed
// u32s (the vertex offset an i32).
static_assert(sizeof(DrawArgs) == 16 && sizeof(DrawIndexedArgs) == 20 && sizeof(DispatchArgs) == 12);

/// Where an indirect draw or dispatch reads its arguments: a DrawArgs, DrawIndexedArgs or DispatchArgs at
/// `offset` of `buffer`, which needs BufferUsage::Indirect. The offset is a multiple of 4.
struct IndirectArgs {
    /// The buffer that holds the arguments.
    BufferHandle buffer{};
    /// Where they start in it, in bytes.
    u64 offset = 0;
};

/// A copy of `size` bytes between buffers.
struct BufferCopy {
    /// The buffer to read from.
    BufferHandle source{};
    /// Where the bytes start in the source, in bytes.
    u64 sourceOffset = 0;
    /// The buffer to write to.
    BufferHandle destination{};
    /// Where the bytes go in the destination, in bytes.
    u64 destinationOffset = 0;
    /// How many bytes to copy.
    u64 size = 0;
};

/// A copy between texel data in a buffer and a region of a texture, in either direction. Rows are in
/// top-to-bottom order in both (docs/architecture/rhi.md#conventions); the layers of a multi-layer copy
/// follow each other in the buffer.
struct BufferTextureCopy {
    /// The buffer that holds or receives the texels.
    BufferHandle buffer{};
    /// Where the texels start in the buffer, in bytes.
    u64 bufferOffset = 0;
    /// Bytes from the start of one texel row to the next in the buffer; 0 means tightly packed.
    u32 bytesPerRow = 0;
    /// The texture to copy to or from.
    TextureHandle texture{};
    /// The mip level of the texture.
    u32 mipLevel = 0;
    /// First array layer, cube face or depth slice.
    u32 arrayLayer = 0;
    /// How many array layers, cube faces or depth slices to copy.
    u32 layerCount = 1;
    /// Top-left texel of the region.
    u32 x = 0;
    /// The top row of the region.
    u32 y = 0;
    /// The width of the region in texels.
    u32 width = 0;
    /// The height of the region in texels.
    u32 height = 0;
};

} // namespace teserra::rhi
