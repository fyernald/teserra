// Submit-time validation of command streams against a device's objects
// (docs/architecture/rhi.md#validation-layer).

#include <teserra/core/assert.hpp>
#include <teserra/rhi/backend/commands.hpp>
#include <teserra/rhi/backend/validation.hpp>
#include <teserra/rhi/format.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace teserra::rhi::backend {

namespace {

// Names of the usages the validation requires, one flag at a time, for its messages.
[[maybe_unused]] std::string_view usageName(BufferUsage usage) noexcept {
    switch (usage) {
        case BufferUsage::Vertex:
            return "BufferUsage::Vertex";
        case BufferUsage::Index:
            return "BufferUsage::Index";
        case BufferUsage::CopySrc:
            return "BufferUsage::CopySrc";
        case BufferUsage::CopyDst:
            return "BufferUsage::CopyDst";
        default:
            return "the required usage";
    }
}

[[maybe_unused]] std::string_view usageName(TextureUsage usage) noexcept {
    switch (usage) {
        case TextureUsage::RenderTarget:
            return "TextureUsage::RenderTarget";
        case TextureUsage::DepthStencil:
            return "TextureUsage::DepthStencil";
        case TextureUsage::CopySrc:
            return "TextureUsage::CopySrc";
        case TextureUsage::CopyDst:
            return "TextureUsage::CopyDst";
        default:
            return "the required usage";
    }
}

// The texture side of a copy.
TextureRegion regionOf(const BufferTextureCopy& copy) noexcept {
    return {.mipLevel = copy.mipLevel,
            .arrayLayer = copy.arrayLayer,
            .layerCount = copy.layerCount,
            .x = copy.x,
            .y = copy.y,
            .width = copy.width,
            .height = copy.height};
}

} // namespace

void validateCommands(const CommandList& commands, const ResourceLookup& objects,
                      [[maybe_unused]] const DeviceLimits& limits) {
    // Formats of the open render pass's attachments, which a bound pipeline must declare.
    std::array<Format, kMaxColorAttachments> passColorFormats{};
    Format passDepthFormat = Format::Undefined;
    // The pass's bound pipeline with its layout, its vertex buffer slots (bit per slot) and its bind groups
    // by set, which draws need.
    std::optional<GraphicsPipelineDesc> passPipeline;
    std::optional<PipelineLayoutInfo> passPipelineLayout;
    u32 boundVertexSlots = 0;
    std::array<std::optional<BindGroupInfo>, kMaxBindGroups> boundGroups{};
    // Push constants written since the pass began or the range changed, a bit per 4-byte word.
    static_assert(kMaxPushConstantSize / 4 <= 32);
    u32 pushedWords = 0;
    const auto wordsOf = [](u32 offset, u32 size) {
        const u32 first = offset / 4;
        const u32 count = size / 4;
        return count >= 32 ? ~0U << first : ((1U << count) - 1U) << first;
    };

    const auto liveBuffer = [&](BufferHandle handle, [[maybe_unused]] std::string_view use,
                                BufferUsage usage) {
        std::optional<BufferDesc> desc = objects.buffer(handle);
        TESERRA_ASSERT(desc.has_value(), "{} uses buffer {}, which is not alive", use, handle);
        TESERRA_ASSERT(!desc || hasAll(desc->usage, usage), "{} uses buffer '{}', created without {}", use,
                       desc->debugName, usageName(usage));
        return desc;
    };
    const auto liveTexture = [&](TextureHandle handle, [[maybe_unused]] std::string_view use,
                                 TextureUsage usage) {
        std::optional<TextureDesc> desc = objects.texture(handle);
        TESERRA_ASSERT(desc.has_value(), "{} uses texture {}, which is not alive", use, handle);
        TESERRA_ASSERT(!desc || hasAll(desc->usage, usage), "{} uses texture '{}', created without {}", use,
                       desc->debugName, usageName(usage));
        return desc;
    };
    const auto checkTextureCopy = [&](const BufferTextureCopy& copy, [[maybe_unused]] std::string_view use,
                                      bool toTexture) {
        const std::optional<BufferDesc> bufferDesc =
            liveBuffer(copy.buffer, use, toTexture ? BufferUsage::CopySrc : BufferUsage::CopyDst);
        const std::optional<TextureDesc> textureDesc =
            liveTexture(copy.texture, use, toTexture ? TextureUsage::CopyDst : TextureUsage::CopySrc);
        if (!bufferDesc || !textureDesc) {
            return;
        }
        const TextureRegion region = regionOf(copy);
        validateTextureRegion(*textureDesc, region, use);
        // Vulkan copies one aspect of a depth-stencil image at a time, which copies cannot select in v1.
        TESERRA_ASSERT(!isDepthStencil(textureDesc->format),
                       "{} with depth texture '{}'; depth textures cannot be copied in v1", use,
                       textureDesc->debugName);
        [[maybe_unused]] const u32 texelSize = formatInfo(textureDesc->format).bytesPerTexel;
        TESERRA_ASSERT(
            copy.bytesPerRow == 0 ||
                (copy.bytesPerRow >= u64{copy.width} * texelSize && copy.bytesPerRow % texelSize == 0),
            "{} with texture '{}': {} bytes per row for {} texels of {} bytes; it must hold a row and be "
            "a multiple of the texel size",
            use, textureDesc->debugName, copy.bytesPerRow, copy.width, texelSize);
        [[maybe_unused]] const u64 size = textureDataSize(textureDesc->format, region, copy.bytesPerRow);
        TESERRA_ASSERT(copy.bufferOffset + size <= bufferDesc->sizeInBytes,
                       "{} needs {} bytes from offset {} of buffer '{}', which has {}", use, size,
                       copy.bufferOffset, bufferDesc->debugName, bufferDesc->sizeInBytes);
    };

    for (const Command command : commands.commands()) {
        switch (command.type()) {
            case CommandType::BeginRenderPass: {
                const RenderPassDesc& pass = command.as<BeginRenderPassCommand>().pass;
                passColorFormats.fill(Format::Undefined);
                passDepthFormat = Format::Undefined;
                passPipeline.reset();
                passPipelineLayout.reset();
                boundVertexSlots = 0;
                boundGroups.fill(std::nullopt);
                pushedWords = 0;
                for (u32 i = 0; i < kMaxColorAttachments && !pass.colorAttachments[i].texture.isNull(); ++i) {
                    if (const std::optional<TextureDesc> desc =
                            liveTexture(pass.colorAttachments[i].texture, "A color attachment",
                                        TextureUsage::RenderTarget)) {
                        passColorFormats[i] = desc->format;
                    }
                }
                if (!pass.depthStencil.texture.isNull()) {
                    if (const std::optional<TextureDesc> desc =
                            liveTexture(pass.depthStencil.texture, "The depth-stencil attachment",
                                        TextureUsage::DepthStencil)) {
                        passDepthFormat = desc->format;
                    }
                }
                break;
            }
            case CommandType::BindPipeline: {
                const GraphicsPipelineHandle handle = command.as<BindPipelineCommand>().pipeline;
                const std::optional<GraphicsPipelineDesc> desc = objects.graphicsPipeline(handle);
                TESERRA_ASSERT(desc.has_value(), "bindPipeline uses pipeline {}, which is not alive", handle);
                const std::optional<PipelineLayoutInfo> layout = objects.graphicsPipelineLayout(handle);
                // Vulkan's rule: a pipeline whose layout has another push-constant range discards the values.
                const PushConstantRange previous =
                    passPipelineLayout ? passPipelineLayout->pushConstants : PushConstantRange{};
                if (!layout || layout->pushConstants != previous) {
                    pushedWords = 0;
                }
                passPipeline = desc;
                passPipelineLayout = layout;
                if (!desc) {
                    break;
                }
                for (u32 i = 0; i < kMaxColorAttachments; ++i) {
                    TESERRA_ASSERT(
                        desc->targets.colorFormats[i] == passColorFormats[i],
                        "Pipeline '{}' declares {} for color target {}, but the render pass has {}",
                        desc->debugName, formatInfo(desc->targets.colorFormats[i]).name, i,
                        formatInfo(passColorFormats[i]).name);
                }
                TESERRA_ASSERT(
                    desc->targets.depthStencilFormat == passDepthFormat,
                    "Pipeline '{}' declares the depth-stencil format {}, but the render pass has {}",
                    desc->debugName, formatInfo(desc->targets.depthStencilFormat).name,
                    formatInfo(passDepthFormat).name);
                break;
            }
            case CommandType::BindVertexBuffers: {
                const u32 firstSlot = command.as<BindVertexBuffersCommand>().firstSlot;
                for (usize i = 0; i < command.vertexBuffers().size(); ++i) {
                    boundVertexSlots |= 1U << (firstSlot + i);
                }
                for (const VertexBufferBinding& binding : command.vertexBuffers()) {
                    if (const std::optional<BufferDesc> desc =
                            liveBuffer(binding.buffer, "bindVertexBuffers", BufferUsage::Vertex)) {
                        TESERRA_ASSERT(
                            binding.offset < desc->sizeInBytes,
                            "bindVertexBuffers offset {} is past the end of buffer '{}' ({} bytes)",
                            binding.offset, desc->debugName, desc->sizeInBytes);
                    }
                }
                break;
            }
            case CommandType::Draw:
            case CommandType::DrawIndexed:
                if (passPipeline) {
                    for (u32 slot = 0; slot < passPipeline->vertexBuffers.size(); ++slot) {
                        TESERRA_ASSERT((boundVertexSlots & (1U << slot)) != 0,
                                       "draw needs vertex buffer {} of pipeline '{}', which is not bound",
                                       slot, passPipeline->debugName);
                    }
                }
                if (passPipeline && passPipelineLayout) {
                    // Groups whose layout has no bindings need nothing bound.
                    for (u32 set = 0; set < kMaxBindGroups; ++set) {
                        const std::span<const BindGroupLayoutEntry> needed = passPipelineLayout->groups[set];
                        if (needed.empty()) {
                            continue;
                        }
                        const std::optional<BindGroupInfo>& bound = boundGroups[set];
                        TESERRA_ASSERT(
                            bound.has_value(),
                            "draw needs a bind group at set {} for pipeline '{}', and none is bound", set,
                            passPipeline->debugName);
                        TESERRA_ASSERT(!bound || std::ranges::equal(bound->layoutEntries, needed),
                                       "draw with bind group '{}' at set {}, whose layout differs from that "
                                       "set of pipeline '{}' (layout '{}')",
                                       bound->debugName, set, passPipeline->debugName,
                                       passPipelineLayout->debugName);
                    }
                    [[maybe_unused]] const u32 needed = wordsOf(0, passPipelineLayout->pushConstantsRead);
                    TESERRA_ASSERT(
                        (pushedWords & needed) == needed,
                        "draw with pipeline '{}', whose shaders read {} bytes of push constants, but "
                        "bytes {} to {} were not written by pushConstants since the render pass began "
                        "or a pipeline with another push-constant range was bound",
                        passPipeline->debugName, passPipelineLayout->pushConstantsRead,
                        4 * std::countr_zero(needed & ~pushedWords),
                        4 * std::countr_zero(needed & ~pushedWords) + 3);
                    // A short range would read zeros on OpenGL and is an error on Vulkan (#191).
                    for (const ShaderBinding& block : passPipelineLayout->uniformBlocks) {
                        const std::optional<BindGroupInfo>& bound =
                            block.group < kMaxBindGroups ? boundGroups[block.group] : std::nullopt;
                        if (!bound) {
                            continue; // reported above
                        }
                        const auto entry =
                            std::ranges::find(bound->entries, block.binding, &BindGroupEntry::binding);
                        if (entry == bound->entries.end()) {
                            continue;
                        }
                        const BufferBinding& range = entry->buffer;
                        const std::optional<BufferDesc> buffer = objects.buffer(range.buffer);
                        if (!buffer || range.offset > buffer->sizeInBytes) {
                            continue; // reported when the group was bound
                        }
                        [[maybe_unused]] const u64 seen =
                            range.size != 0 ? range.size : buffer->sizeInBytes - range.offset;
                        TESERRA_ASSERT(
                            seen >= block.size,
                            "draw with pipeline '{}' reads uniform block '{}' at (set {}, binding {}) "
                            "as {} bytes, but bind group '{}' binds {} bytes there",
                            passPipeline->debugName, block.name, block.group, block.binding, block.size,
                            bound->debugName, seen);
                    }
                }
                break;
            case CommandType::BindGroup: {
                const auto& bind = command.as<BindGroupCommand>();
                std::optional<BindGroupInfo> group = objects.bindGroup(bind.group);
                TESERRA_ASSERT(group.has_value(), "bindGroup uses bind group {}, which is not alive",
                               bind.group);
                if (bind.index < kMaxBindGroups) {
                    boundGroups[bind.index] = group;
                }
                if (!group) {
                    break;
                }
                [[maybe_unused]] const auto dynamicBindings =
                    std::ranges::count(group->layoutEntries, true, &BindGroupLayoutEntry::hasDynamicOffset);
                TESERRA_ASSERT(
                    std::cmp_equal(command.dynamicOffsets().size(), dynamicBindings),
                    "bindGroup '{}' at set {} has {} dynamic offsets for the {} dynamic binding(s) of "
                    "its layout",
                    group->debugName, bind.index, command.dynamicOffsets().size(), dynamicBindings);
                for (const BindGroupEntry& entry : group->entries) {
                    TESERRA_ASSERT(entry.buffer.buffer.isNull() ||
                                       objects.buffer(entry.buffer.buffer).has_value(),
                                   "bindGroup '{}' uses buffer {} at binding {}, which is not alive",
                                   group->debugName, entry.buffer.buffer, entry.binding);
                    TESERRA_ASSERT(entry.texture.isNull() || objects.texture(entry.texture).has_value(),
                                   "bindGroup '{}' uses texture {} at binding {}, which is not alive",
                                   group->debugName, entry.texture, entry.binding);
                    TESERRA_ASSERT(entry.sampler.isNull() || objects.sampler(entry.sampler).has_value(),
                                   "bindGroup '{}' uses sampler {} at binding {}, which is not alive",
                                   group->debugName, entry.sampler, entry.binding);
                }
                // The offsets pair with the dynamic bindings in binding order; layoutEntries and entries are
                // both sorted by binding.
                const std::span<const u32> offsets = command.dynamicOffsets();
                usize next = 0;
                for (usize i = 0; i < group->layoutEntries.size() && i < group->entries.size(); ++i) {
                    if (!group->layoutEntries[i].hasDynamicOffset || next == offsets.size()) {
                        continue;
                    }
                    [[maybe_unused]] const u32 offset = offsets[next++];
                    [[maybe_unused]] const BufferBinding& range = group->entries[i].buffer;
                    TESERRA_ASSERT(
                        offset % limits.uniformBufferOffsetAlignment == 0,
                        "bindGroup '{}' at set {}: dynamic offset {} of binding {} is not a multiple "
                        "of the device's uniformBufferOffsetAlignment ({})",
                        group->debugName, bind.index, offset, group->entries[i].binding,
                        limits.uniformBufferOffsetAlignment);
                    [[maybe_unused]] const std::optional<BufferDesc> buffer = objects.buffer(range.buffer);
                    TESERRA_ASSERT(
                        !buffer || range.offset + offset + range.size <= buffer->sizeInBytes,
                        "bindGroup '{}' at set {}: dynamic offset {} moves the {} bytes of binding {} "
                        "from offset {} past the end of buffer '{}' ({} bytes)",
                        group->debugName, bind.index, offset, range.size, group->entries[i].binding,
                        range.offset, buffer->debugName, buffer->sizeInBytes);
                }
                break;
            }
            case CommandType::PushConstants: {
                const auto& push = command.as<PushConstantsCommand>();
                TESERRA_ASSERT(passPipeline.has_value(),
                               "pushConstants without a pipeline bound in this render pass");
                [[maybe_unused]] const u32 range =
                    passPipelineLayout ? passPipelineLayout->pushConstants.size : 0;
                TESERRA_ASSERT(
                    !passPipeline || push.offset + push.size <= range,
                    "pushConstants writes bytes {} to {}, but the layout of pipeline '{}' has {} bytes of "
                    "push constants",
                    push.offset, push.offset + push.size, passPipeline->debugName, range);
                pushedWords |= wordsOf(push.offset, push.size);
                break;
            }
            case CommandType::BindIndexBuffer: {
                const auto& bind = command.as<BindIndexBufferCommand>();
                if (const std::optional<BufferDesc> desc =
                        liveBuffer(bind.buffer, "bindIndexBuffer", BufferUsage::Index)) {
                    TESERRA_ASSERT(bind.offset < desc->sizeInBytes,
                                   "bindIndexBuffer offset {} is past the end of buffer '{}' ({} bytes)",
                                   bind.offset, desc->debugName, desc->sizeInBytes);
                }
                break;
            }
            case CommandType::CopyBuffer: {
                const BufferCopy& copy = command.as<CopyBufferCommand>().copy;
                const std::optional<BufferDesc> source =
                    liveBuffer(copy.source, "copyBuffer", BufferUsage::CopySrc);
                const std::optional<BufferDesc> destination =
                    liveBuffer(copy.destination, "copyBuffer", BufferUsage::CopyDst);
                TESERRA_ASSERT(!source || copy.sourceOffset + copy.size <= source->sizeInBytes,
                               "copyBuffer reads {} bytes from offset {} of buffer '{}', which has {}",
                               copy.size, copy.sourceOffset, source->debugName, source->sizeInBytes);
                TESERRA_ASSERT(!destination || copy.destinationOffset + copy.size <= destination->sizeInBytes,
                               "copyBuffer writes {} bytes at offset {} of buffer '{}', which has {}",
                               copy.size, copy.destinationOffset, destination->debugName,
                               destination->sizeInBytes);
                break;
            }
            case CommandType::CopyBufferToTexture:
                checkTextureCopy(command.as<CopyBufferToTextureCommand>().copy, "copyBufferToTexture", true);
                break;
            case CommandType::CopyTextureToBuffer:
                checkTextureCopy(command.as<CopyTextureToBufferCommand>().copy, "copyTextureToBuffer", false);
                break;
            default:
                break;
        }
    }
}

} // namespace teserra::rhi::backend
