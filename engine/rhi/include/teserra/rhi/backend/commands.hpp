#pragma once

// Backend API (docs/architecture/rhi.md#backend-api): the records CommandList appends to its byte stream
// (docs/architecture/rhi.md#command-recording-and-submission), which backends read back through Command.
// Games do not include this header; the arguments of CommandList are in <teserra/rhi/command_args.hpp>.
//
// Stream layout (spike #15): every record starts on an 8-byte boundary with a CommandHeader, followed by
// its payload (one of the *Command structs below, none for EndRenderPass, PopDebugGroup, BeginComputePass and
// EndComputePass) and, for some
// commands, a trailing array at the next 8-byte boundary. CommandHeader::size covers all of it, padding
// included, so a reader can skip a record without knowing its type. Payloads are trivially copyable and
// written with memcpy; readers use them in place.

#include <teserra/core/assert.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/command_args.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/render_pass.hpp>

#include <concepts>
#include <cstddef>
#include <iterator>
#include <new>
#include <span>
#include <string_view>
#include <type_traits>

namespace teserra::rhi::backend {

// ---------------------------------------------------------------------------------------------------------
// Records

/// The kind of each record of a command stream.
// NOLINTNEXTLINE(performance-enum-size): the stream layout of spike #15 has a u16 type in the header
enum class CommandType : u16 {
    BeginRenderPass,
    EndRenderPass,
    BindPipeline,
    BindGroup,
    BindVertexBuffers,
    BindIndexBuffer,
    SetViewport,
    SetScissor,
    Draw,
    DrawIndexed,
    CopyBuffer,
    CopyBufferToTexture,
    CopyTextureToBuffer,
    PushDebugGroup,
    PopDebugGroup,
    PushConstants,
    BeginComputePass,
    EndComputePass,
    BindComputePipeline,
    Dispatch,
    DispatchIndirect,
    DrawIndirect,
    DrawIndexedIndirect,
};

/// Number of CommandType values.
inline constexpr usize kCommandTypeCount = 23;

/// Name of a command type, e.g. "BeginRenderPass".
[[nodiscard]] std::string_view commandTypeName(CommandType type) noexcept;

/// Alignment of records and of their trailing arrays.
inline constexpr usize kCommandAlignment = 8;

/// Start of every record.
struct CommandHeader {
    /// The kind of the record.
    CommandType type = CommandType::EndRenderPass;
    /// Unused, so that the header is 8 bytes; 0.
    u16 reserved = 0;
    /// Bytes of the whole record: header, payload, trailing array and padding.
    u32 size = 0;
};
static_assert(sizeof(CommandHeader) == kCommandAlignment);

/// The records of a command stream, one per CommandList call, read in place by backends.
struct BeginRenderPassCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::BeginRenderPass;
    /// The pass to begin.
    RenderPassDesc pass;
};

/// CommandList::bindPipeline() for a graphics pipeline: the pipeline later draws use.
struct BindPipelineCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::BindPipeline;
    /// The pipeline to bind.
    GraphicsPipelineHandle pipeline;
};

/// Followed by `dynamicOffsetCount` u32 dynamic offsets.
struct BindGroupCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::BindGroup;
    /// The bind group index (the set) to bind at.
    u32 index;
    /// The bind group to bind.
    BindGroupHandle group;
    /// How many dynamic offsets follow the record.
    u32 dynamicOffsetCount;
};

/// Followed by `count` VertexBufferBindings for the slots from `firstSlot` on.
struct BindVertexBuffersCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::BindVertexBuffers;
    /// The first vertex buffer slot to bind.
    u32 firstSlot;
    /// How many bindings follow the record, one per slot from `firstSlot` on.
    u32 count;
};

/// CommandList::bindIndexBuffer(): the buffer that indexed draws read.
struct BindIndexBufferCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::BindIndexBuffer;
    /// The index buffer.
    BufferHandle buffer;
    /// Whether the indices are 16 or 32 bits.
    IndexType indexType;
    /// The byte offset of the first index in the buffer.
    u64 offset;
};

/// CommandList::setViewport(): the viewport of later draws.
struct SetViewportCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::SetViewport;
    /// The viewport.
    Viewport viewport;
};

/// CommandList::setScissor(): the scissor rectangle of later draws.
struct SetScissorCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::SetScissor;
    /// The scissor rectangle.
    ScissorRect scissor;
};

/// CommandList::draw(): a draw of vertices.
struct DrawCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::Draw;
    /// The arguments of the draw.
    DrawArgs args;
};

/// CommandList::drawIndexed(): a draw of indexed vertices.
struct DrawIndexedCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::DrawIndexed;
    /// The arguments of the draw.
    DrawIndexedArgs args;
};

/// CommandList::copyBuffer(): a copy from one buffer to another.
struct CopyBufferCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::CopyBuffer;
    /// What to copy.
    BufferCopy copy;
};

/// CommandList::copyBufferToTexture(): a copy from a buffer to a texture.
struct CopyBufferToTextureCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::CopyBufferToTexture;
    /// What to copy.
    BufferTextureCopy copy;
};

/// CommandList::copyTextureToBuffer(): a copy from a texture to a buffer.
struct CopyTextureToBufferCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::CopyTextureToBuffer;
    /// What to copy.
    BufferTextureCopy copy;
};

/// Followed by the `labelLength` characters of the label, not null-terminated.
struct PushDebugGroupCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::PushDebugGroup;
    /// How many characters of the label follow the record.
    u32 labelLength;
};

/// Followed by the `size` bytes written to the push constants from `offset` on.
struct PushConstantsCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::PushConstants;
    /// The byte offset in the push constants where the data goes.
    u32 offset;
    /// How many bytes of data follow the record.
    u32 size;
};

/// Makes a compute pipeline the one later dispatches of the pass use.
struct BindComputePipelineCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::BindComputePipeline;
    /// The pipeline to bind.
    ComputePipelineHandle pipeline;
};

/// Runs the bound compute pipeline over a grid of workgroups.
struct DispatchCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::Dispatch;
    /// The workgroup counts.
    DispatchArgs args;
};

/// A dispatch whose DispatchArgs are read from a buffer.
struct DispatchIndirectCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::DispatchIndirect;
    /// Where the DispatchArgs are.
    IndirectArgs args;
};

/// A draw whose DrawArgs are read from a buffer.
struct DrawIndirectCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::DrawIndirect;
    /// Where the DrawArgs are.
    IndirectArgs args;
};

/// An indexed draw whose DrawIndexedArgs are read from a buffer.
struct DrawIndexedIndirectCommand {
    /// The record's type.
    static constexpr CommandType kType = CommandType::DrawIndexedIndirect;
    /// Where the DrawIndexedArgs are.
    IndirectArgs args;
};

/// A record payload: trivially copyable, no stricter alignment than the records, and naming its type.
template <typename T>
concept CommandPayload = std::is_trivially_copyable_v<T> && alignof(T) <= kCommandAlignment && requires {
    { T::kType } -> std::convertible_to<CommandType>;
};

/// Offset of the trailing array in a record whose payload has `payloadSize` bytes.
[[nodiscard]] constexpr usize commandTrailingOffset(usize payloadSize) noexcept {
    return (sizeof(CommandHeader) + payloadSize + kCommandAlignment - 1) / kCommandAlignment *
           kCommandAlignment;
}

// ---------------------------------------------------------------------------------------------------------
// Reading

/// One record of a command stream, as backends read it: a view into the CommandList, valid while the list
/// is neither recorded into nor reset. Payloads and trailing arrays are read in place.
///
///     for (const Command command : list.commands()) {
///         switch (command.type()) {
///         case CommandType::Draw:
///             draw(command.as<DrawCommand>().args);
///             break;
///         case CommandType::BindVertexBuffers:
///             bindVertexBuffers(command.as<BindVertexBuffersCommand>().firstSlot, command.vertexBuffers());
///             break;
///         ...
class Command {
public:
    /// The record that starts at `record`, which must be the header of one.
    explicit Command(const std::byte* record) noexcept
        : m_record(record) {}

    /// The kind of the record.
    [[nodiscard]] CommandType type() const noexcept { return at<CommandHeader>(0)->type; }
    /// Bytes of the record, padding included.
    [[nodiscard]] u32 size() const noexcept { return at<CommandHeader>(0)->size; }

    /// The payload. `T` must be the payload of this command's type.
    template <CommandPayload T>
    [[nodiscard]] const T& as() const {
        TESERRA_ASSERT(type() == T::kType, "Reading a {} command as {}", commandTypeName(type()),
                       commandTypeName(T::kType));
        return *at<T>(sizeof(CommandHeader));
    }

    /// The dynamic offsets of a BindGroup command.
    [[nodiscard]] std::span<const u32> dynamicOffsets() const {
        return trailing<BindGroupCommand, u32>(as<BindGroupCommand>().dynamicOffsetCount);
    }

    /// The bindings of a BindVertexBuffers command, for consecutive slots from its firstSlot on.
    [[nodiscard]] std::span<const VertexBufferBinding> vertexBuffers() const {
        return trailing<BindVertexBuffersCommand, VertexBufferBinding>(as<BindVertexBuffersCommand>().count);
    }

    /// The bytes of a PushConstants command.
    [[nodiscard]] std::span<const std::byte> pushConstantData() const {
        return trailing<PushConstantsCommand, std::byte>(as<PushConstantsCommand>().size);
    }

    /// The label of a PushDebugGroup command.
    [[nodiscard]] std::string_view debugLabel() const {
        const std::span<const char> label =
            trailing<PushDebugGroupCommand, char>(as<PushDebugGroupCommand>().labelLength);
        return {label.data(), label.size()};
    }

private:
    // The objects in the stream were created implicitly by memcpy into suitably aligned byte storage.
    template <typename T>
    [[nodiscard]] const T* at(usize offset) const noexcept {
        return std::launder(reinterpret_cast<const T*>(m_record + offset));
    }

    template <CommandPayload Payload, typename T>
    [[nodiscard]] std::span<const T> trailing(u32 count) const {
        constexpr usize kOffset = commandTrailingOffset(sizeof(Payload));
        TESERRA_ASSERT(kOffset + (usize{count} * sizeof(T)) <= size(),
                       "{} elements do not fit in the trailing array of a {} command", count,
                       commandTypeName(type()));
        return {at<T>(kOffset), count};
    }

    const std::byte* m_record;
};

/// Forward iteration over the records of a command stream.
class CommandIterator {
public:
    // A forward iterator whose operator* returns a Command by value, so for pre-C++20 algorithms it is an
    // input iterator (like the iterators of std::views::iota). The names are those std::iterator_traits uses.
    // NOLINTBEGIN(readability-identifier-naming)
    /// What kind of iterator the C++20 ranges library sees.
    using iterator_concept = std::forward_iterator_tag;
    /// What kind of iterator pre-C++20 algorithms see.
    using iterator_category = std::input_iterator_tag;
    /// The type an iterator gives.
    using value_type = Command;
    /// The type of the distance between two iterators.
    using difference_type = std::ptrdiff_t;
    /// What dereferencing gives: a Command by value.
    using reference = Command;
    /// Unused: an iterator gives no pointers.
    using pointer = void;
    // NOLINTEND(readability-identifier-naming)

    CommandIterator() = default;
    /// An iterator at the record that starts at `record`.
    explicit CommandIterator(const std::byte* record) noexcept
        : m_record(record) {}

    /// The record the iterator is at.
    [[nodiscard]] Command operator*() const noexcept { return Command(m_record); }

    /// Moves to the next record.
    CommandIterator& operator++() noexcept {
        m_record += Command(m_record).size();
        return *this;
    }
    /// Moves to the next record and returns the iterator as it was.
    CommandIterator operator++(int) noexcept {
        CommandIterator previous = *this;
        ++*this;
        return previous;
    }

    /// Whether both iterators are at the same record.
    friend bool operator==(CommandIterator, CommandIterator) noexcept = default;

private:
    const std::byte* m_record = nullptr;
};

/// The records of a command stream, in recording order.
class CommandRange {
public:
    CommandRange() = default;
    /// The records in `bytes`, which must hold whole records.
    explicit CommandRange(std::span<const std::byte> bytes) noexcept
        : m_bytes(bytes) {}

    /// The first record.
    [[nodiscard]] CommandIterator begin() const noexcept { return CommandIterator(m_bytes.data()); }
    /// One past the last record.
    [[nodiscard]] CommandIterator end() const noexcept {
        return CommandIterator(m_bytes.data() + m_bytes.size());
    }

private:
    std::span<const std::byte> m_bytes;
};

} // namespace teserra::rhi::backend
