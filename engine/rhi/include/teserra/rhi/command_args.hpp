#pragma once

// The arguments of CommandList's commands (docs/architecture/rhi.md#command-recording-and-submission): the
// structs games pass to draw, bind, copy and set the viewport and scissor.

#include <teserra/core/types.hpp>
#include <teserra/rhi/handles.hpp>

namespace teserra::rhi {

/// A vertex buffer bound to a slot, read from `offset` bytes on.
struct VertexBufferBinding {
    BufferHandle buffer{};
    u64 offset = 0;
};

/// The area of the render targets that draws map to, in pixels from the top-left corner, and the depth
/// range they map to.
struct Viewport {
    f32 x = 0.0F;
    f32 y = 0.0F;
    f32 width = 0.0F;
    f32 height = 0.0F;
    f32 minDepth = 0.0F;
    f32 maxDepth = 1.0F;
};

/// The area of the render targets that draws may write, in pixels from the top-left corner.
struct ScissorRect {
    u32 x = 0;
    u32 y = 0;
    u32 width = 0;
    u32 height = 0;
};

/// A non-indexed draw.
struct DrawArgs {
    u32 vertexCount = 0;
    u32 instanceCount = 1;
    u32 firstVertex = 0;
    u32 firstInstance = 0;
};

/// An indexed draw, with indices from the bound index buffer.
struct DrawIndexedArgs {
    u32 indexCount = 0;
    u32 instanceCount = 1;
    u32 firstIndex = 0;
    /// Added to each index before it selects a vertex.
    i32 vertexOffset = 0;
    u32 firstInstance = 0;
};

/// A copy of `size` bytes between buffers.
struct BufferCopy {
    BufferHandle source{};
    u64 sourceOffset = 0;
    BufferHandle destination{};
    u64 destinationOffset = 0;
    u64 size = 0;
};

/// A copy between texel data in a buffer and a region of a texture, in either direction. Rows are in
/// top-to-bottom order in both (docs/architecture/rhi.md#conventions); the layers of a multi-layer copy
/// follow each other in the buffer.
struct BufferTextureCopy {
    BufferHandle buffer{};
    u64 bufferOffset = 0;
    /// Bytes from the start of one texel row to the next in the buffer; 0 means tightly packed.
    u32 bytesPerRow = 0;
    TextureHandle texture{};
    u32 mipLevel = 0;
    /// First array layer, cube face or depth slice.
    u32 arrayLayer = 0;
    u32 layerCount = 1;
    /// Top-left texel of the region.
    u32 x = 0;
    u32 y = 0;
    u32 width = 0;
    u32 height = 0;
};

} // namespace teserra::rhi
