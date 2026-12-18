#include <teserra/rhi_null/null_device.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/rhi/backend/validation.hpp>
#include <teserra/rhi/format.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace teserra::rhi::null {

using namespace teserra::rhi::backend;

namespace {

Result<std::unique_ptr<Device>> createNullDevice(const DeviceDesc& desc, platform::Window* window) {
    return std::make_unique<NullDevice>(desc, window);
}

// The pointer behind a pool entry, or nullptr.
template <typename Pool, typename Handle>
auto* find(const Pool& pool, Handle handle) noexcept {
    const auto* object = pool.tryGet(handle);
    return object != nullptr ? &(*object)->desc : nullptr;
}

// The device's objects for validateCommands().
class NullLookup final : public ResourceLookup {
public:
    explicit NullLookup(const NullDevice& device)
        : m_device(device) {}

    [[nodiscard]] std::optional<BufferDesc> buffer(BufferHandle handle) const override {
        return copy(m_device.buffer(handle));
    }
    [[nodiscard]] std::optional<TextureDesc> texture(TextureHandle handle) const override {
        return copy(m_device.texture(handle));
    }
    [[nodiscard]] std::optional<SamplerDesc> sampler(SamplerHandle handle) const override {
        return copy(m_device.sampler(handle));
    }
    [[nodiscard]] std::optional<ShaderModuleInfo> shaderModule(ShaderModuleHandle handle) const override {
        const ShaderModuleDesc* desc = m_device.shaderModule(handle);
        if (desc == nullptr) {
            return std::nullopt;
        }
        return ShaderModuleInfo{.stage = desc->stage,
                                .reflection = m_device.shaderReflection(handle),
                                .debugName = desc->debugName};
    }
    [[nodiscard]] std::optional<BindGroupLayoutDesc>
    bindGroupLayout(BindGroupLayoutHandle handle) const override {
        return copy(m_device.bindGroupLayout(handle));
    }
    [[nodiscard]] std::optional<PipelineLayoutInfo>
    pipelineLayout(PipelineLayoutHandle handle) const override {
        return info(m_device.storedPipelineLayout(handle));
    }
    [[nodiscard]] std::optional<BindGroupInfo> bindGroup(BindGroupHandle handle) const override {
        return info(m_device.storedBindGroup(handle));
    }
    [[nodiscard]] std::optional<GraphicsPipelineDesc>
    graphicsPipeline(GraphicsPipelineHandle handle) const override {
        return copy(m_device.graphicsPipeline(handle));
    }
    [[nodiscard]] std::optional<PipelineLayoutInfo>
    graphicsPipelineLayout(GraphicsPipelineHandle handle) const override {
        return info(m_device.storedGraphicsPipelineLayout(handle));
    }
    [[nodiscard]] std::optional<ComputePipelineDesc>
    computePipeline(ComputePipelineHandle handle) const override {
        return copy(m_device.computePipeline(handle));
    }
    [[nodiscard]] std::optional<PipelineLayoutInfo>
    computePipelineLayout(ComputePipelineHandle handle) const override {
        return info(m_device.storedComputePipelineLayout(handle));
    }

private:
    template <typename Desc>
    static std::optional<Desc> copy(const Desc* desc) {
        return desc != nullptr ? std::optional<Desc>(*desc) : std::nullopt;
    }
    template <typename Stored>
    static auto info(const Stored* stored) -> std::optional<decltype(stored->info())> {
        return stored != nullptr ? std::optional(stored->info()) : std::nullopt;
    }

    const NullDevice& m_device;
};

} // namespace

BackendFactory backendFactory() noexcept {
    return {.backend = Backend::Null, .create = &createNullDevice};
}

std::unique_ptr<NullDevice> createHeadlessDevice(const DeviceDesc& desc) {
    return std::make_unique<NullDevice>(desc, nullptr);
}

// ---------------------------------------------------------------------------------------------------------
// Swapchain

NullSwapchain::NullSwapchain(NullDevice& device, const SwapchainDesc& desc, UVec2 framebufferSize)
    : m_device(device), m_format(desc.format), m_size(framebufferSize), m_presentMode(desc.presentMode) {
    createImage();
}

NullSwapchain::~NullSwapchain() {
    // Only the device's destructor destroys its swapchain, and no frame runs after that: nothing to defer.
    if (!m_image.isNull()) {
        m_device.m_textures.destroy(m_image);
    }
}

void NullSwapchain::present() {
    TESERRA_ASSERT(!m_image.isNull(), "present() without an image; skip presenting while acquireNextImage() "
                                      "returns a null handle");
    if (!m_image.isNull()) {
        ++m_presentCount;
    }
}

void NullSwapchain::resize(UVec2 framebufferSize) {
    if (framebufferSize == m_size) {
        return;
    }
    releaseImage();
    m_size = framebufferSize;
    createImage();
}

void NullSwapchain::createImage() {
    if (m_size.x != 0 && m_size.y != 0) {
        m_image = m_device.createSwapchainImage(m_format, m_size);
    }
}

void NullSwapchain::releaseImage() {
    if (!m_image.isNull()) {
        m_device.destroy(m_image);
        m_image = {};
    }
}

// ---------------------------------------------------------------------------------------------------------
// Device

NullDevice::NullDevice(const DeviceDesc& desc, platform::Window* window)
    : m_validate(desc.enableValidation) {
    if (window != nullptr) {
        m_swapchain = std::make_unique<NullSwapchain>(*this, desc.swapchain, window->framebufferSize());
    }
}

NullDevice::~NullDevice() {
    m_swapchain.reset(); // its image is a texture of this device
}

template <typename Desc>
NullDevice::Object<Desc> NullDevice::store(const Desc& desc) {
    auto object = std::make_unique<Stored<Desc>>();
    object->desc = desc;
    object->debugName = desc.debugName;
    object->desc.debugName = object->debugName;
    if constexpr (std::is_same_v<Desc, ShaderModuleDesc>) {
        object->blob.assign(desc.blob.begin(), desc.blob.end());
        object->entryPoint = desc.entryPoint;
        object->desc.blob = object->blob;
        object->desc.entryPoint = object->entryPoint;
    } else if constexpr (std::is_same_v<Desc, BufferDesc>) {
        object->data.resize(desc.sizeInBytes);
    } else if constexpr (std::is_same_v<Desc, TextureDesc>) {
        object->mips.resize(mipLevelCount(desc));
    } else if constexpr (std::is_same_v<Desc, GraphicsPipelineDesc>) {
        object->vertexBuffers.assign(desc.vertexBuffers.begin(), desc.vertexBuffers.end());
        object->vertexAttributes.assign(desc.vertexAttributes.begin(), desc.vertexAttributes.end());
        object->desc.vertexBuffers = object->vertexBuffers;
        object->desc.vertexAttributes = object->vertexAttributes;
    }
    return object;
}

Result<BufferHandle> NullDevice::createBuffer(const BufferDesc& desc) {
    if (m_validate) {
        validateBufferDesc(desc);
    }
    return m_buffers.create(store(desc));
}

Result<TextureHandle> NullDevice::createTexture(const TextureDesc& desc) {
    if (m_validate) {
        validateTextureDesc(desc, m_limits);
    }
    return m_textures.create(store(desc));
}

Result<SamplerHandle> NullDevice::createSampler(const SamplerDesc& desc) {
    if (m_validate) {
        validateSamplerDesc(desc);
    }
    return m_samplers.create(store(desc));
}

Result<ShaderModuleHandle> NullDevice::createShaderModule(const ShaderModuleDesc& desc) {
    if (m_validate) {
        validateShaderModuleDesc(desc);
    }
    Result<ShaderBlobContents> contents = readShaderModuleBlob(desc);
    if (!contents) {
        return Unexpected(std::move(contents).error());
    }
    Object<ShaderModuleDesc> object = store(desc);
    object->reflection = std::move(contents->reflection);
    return m_shaderModules.create(std::move(object));
}

Result<BindGroupLayoutHandle> NullDevice::createBindGroupLayout(const BindGroupLayoutDesc& desc) {
    if (m_validate) {
        validateBindGroupLayoutDesc(desc);
    }
    Object<BindGroupLayoutDesc> object = store(desc);
    object->layout = StoredBindGroupLayout::from(desc);
    object->desc.entries = object->layout.entries;
    return m_bindGroupLayouts.create(std::move(object));
}

Result<PipelineLayoutHandle> NullDevice::createPipelineLayout(const PipelineLayoutDesc& desc) {
    if (m_validate) {
        validatePipelineLayoutDesc(desc, NullLookup(*this));
    }
    Object<PipelineLayoutDesc> object = store(desc);
    std::array<const StoredBindGroupLayout*, kMaxBindGroups> layouts{};
    for (usize set = 0; set < desc.groups.size() && set < kMaxBindGroups; ++set) {
        const Object<BindGroupLayoutDesc>* layout = m_bindGroupLayouts.tryGet(desc.groups[set]);
        layouts[set] = layout != nullptr ? &(*layout)->layout : nullptr;
    }
    object->pipelineLayout = StoredPipelineLayout::from(desc, layouts);
    object->groupLayouts.assign(desc.groups.begin(), desc.groups.end());
    object->desc.groups = object->groupLayouts;
    return m_pipelineLayouts.create(std::move(object));
}

Result<BindGroupHandle> NullDevice::createBindGroup(const BindGroupDesc& desc) {
    if (m_validate) {
        validateBindGroupDesc(desc, NullLookup(*this), m_limits);
    }
    Object<BindGroupDesc> object = store(desc);
    const Object<BindGroupLayoutDesc>* layout = m_bindGroupLayouts.tryGet(desc.layout);
    object->group = StoredBindGroup::from(desc, layout != nullptr ? &(*layout)->layout : nullptr);
    object->desc.entries = object->group.entries;
    return m_bindGroups.create(std::move(object));
}

Result<GraphicsPipelineHandle> NullDevice::createGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    if (m_validate) {
        validateGraphicsPipelineDesc(desc);
        TESERRA_ASSERT(m_shaderModules.contains(desc.vertexShader),
                       "Graphics pipeline '{}': vertex shader {} is not alive", desc.debugName,
                       desc.vertexShader);
        TESERRA_ASSERT(desc.fragmentShader.isNull() || m_shaderModules.contains(desc.fragmentShader),
                       "Graphics pipeline '{}': fragment shader {} is not alive", desc.debugName,
                       desc.fragmentShader);
        validateGraphicsPipelineResources(desc, NullLookup(*this));
    }
    Object<GraphicsPipelineDesc> object = store(desc);
    object->pipelineLayout = pipelineLayoutOf(desc);
    return m_pipelines.create(std::move(object));
}

Result<ComputePipelineHandle> NullDevice::createComputePipeline(const ComputePipelineDesc& desc) {
    if (m_validate) {
        validateComputePipelineDesc(desc, NullLookup(*this));
    }
    Object<ComputePipelineDesc> object = store(desc);
    object->pipelineLayout = pipelineLayoutOf(desc);
    return m_computePipelines.create(std::move(object));
}

template <typename Desc>
StoredPipelineLayout NullDevice::pipelineLayoutOf(const Desc& desc) const {
    StoredPipelineLayout stored;
    if (const StoredPipelineLayout* layout = storedPipelineLayout(desc.layout)) {
        stored = *layout;
    }
    if (m_validate) {
        stored.uniformBlocks = uniformBlocksOf(desc, NullLookup(*this));
        stored.pushConstantsRead = pushConstantsReadBy(desc, NullLookup(*this));
    }
    return stored;
}

TextureHandle NullDevice::createSwapchainImage(Format format, UVec2 size) {
    return m_textures.create(store(TextureDesc{
        .format = format,
        .width = size.x,
        .height = size.y,
        .usage = TextureUsage::RenderTarget | TextureUsage::CopySrc,
        .debugName = "Swapchain image",
    }));
}

template <typename Desc, typename Tag>
void NullDevice::retire(HandlePool<Object<Desc>, Tag>& pool, Handle<Tag> handle) {
    if (handle.isNull()) {
        return;
    }
    // The current frame may still use the object, or between frames the last one ended; an object no frame
    // used is released at once.
    const bool used = m_inFrame || m_frame > 0;
    if (Object<Desc>* object = pool.tryGet(handle); object != nullptr && used) {
        m_retired.push_back({.lastFrame = m_inFrame ? m_frame : m_frame - 1, .object = std::move(*object)});
    }
    pool.destroy(handle); // asserts on stale handles
}

void NullDevice::releaseCompleted() {
    std::erase_if(m_retired, [&](const Retired& retired) { return retired.lastFrame < m_completedFrames; });
}

void NullDevice::destroy(BufferHandle handle) {
    retire(m_buffers, handle);
}

void NullDevice::destroy(TextureHandle handle) {
    retire(m_textures, handle);
}

void NullDevice::destroy(SamplerHandle handle) {
    retire(m_samplers, handle);
}

void NullDevice::destroy(ShaderModuleHandle handle) {
    retire(m_shaderModules, handle);
}

void NullDevice::destroy(BindGroupLayoutHandle handle) {
    retire(m_bindGroupLayouts, handle);
}

void NullDevice::destroy(PipelineLayoutHandle handle) {
    retire(m_pipelineLayouts, handle);
}

void NullDevice::destroy(BindGroupHandle handle) {
    retire(m_bindGroups, handle);
}

void NullDevice::destroy(GraphicsPipelineHandle handle) {
    retire(m_pipelines, handle);
}

void NullDevice::destroy(ComputePipelineHandle handle) {
    retire(m_computePipelines, handle);
}

void NullDevice::writeBuffer(BufferHandle buffer, u64 offset, std::span<const std::byte> data) {
    Object<BufferDesc>* object = m_buffers.tryGet(buffer);
    TESERRA_ASSERT(object != nullptr, "writeBuffer to buffer {}, which is not alive", buffer);
    if (object == nullptr) {
        return;
    }
    if (m_validate) {
        validateWriteBuffer((*object)->desc, offset, data.size());
    }
    if (!data.empty() && offset <= (*object)->data.size() && data.size() <= (*object)->data.size() - offset) {
        std::ranges::copy(data, (*object)->data.begin() + static_cast<std::ptrdiff_t>(offset));
    }
}

void NullDevice::writeTexture(TextureHandle texture, const TextureRegion& region,
                              std::span<const std::byte> data, u32 bytesPerRow) {
    Object<TextureDesc>* object = m_textures.tryGet(texture);
    TESERRA_ASSERT(object != nullptr, "writeTexture to texture {}, which is not alive", texture);
    if (object == nullptr) {
        return;
    }
    const TextureDesc& desc = (*object)->desc;
    if (m_validate) {
        validateWriteTexture(desc, region, data.size(), bytesPerRow);
    }
    // Without validation, a region the texture cannot hold is dropped rather than written out of bounds.
    const u64 mipWidth = std::max(desc.width >> std::min(region.mipLevel, 31U), 1U);
    const u64 mipHeight = std::max(desc.height >> std::min(region.mipLevel, 31U), 1U);
    const u64 texelSize = formatInfo(desc.format).bytesPerTexel;
    const u64 rowBytes = region.width * texelSize;
    const u64 pitch = bytesPerRow != 0 ? bytesPerRow : rowBytes;
    if (region.mipLevel >= (*object)->mips.size() || u64{region.x} + region.width > mipWidth ||
        u64{region.y} + region.height > mipHeight ||
        u64{region.arrayLayer} + region.layerCount > desc.depthOrLayers || pitch < rowBytes ||
        data.size() < textureDataSize(desc.format, region, bytesPerRow)) {
        return;
    }

    std::vector<std::byte>& mip = (*object)->mips[region.mipLevel];
    mip.resize(mipWidth * mipHeight * desc.depthOrLayers * texelSize);
    const u64 rowsPerLayer = mipHeight;
    for (u64 layer = 0; layer < region.layerCount; ++layer) {
        for (u64 row = 0; row < region.height; ++row) {
            const u64 source = ((layer * region.height) + row) * pitch;
            const u64 destination =
                ((((region.arrayLayer + layer) * rowsPerLayer) + region.y + row) * mipWidth + region.x) *
                texelSize;
            std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(source), rowBytes,
                        mip.begin() + static_cast<std::ptrdiff_t>(destination));
        }
    }
}

void NullDevice::generateMipmaps(TextureHandle texture) {
    const Object<TextureDesc>* object = m_textures.tryGet(texture);
    TESERRA_ASSERT(object != nullptr, "generateMipmaps of texture {}, which is not alive", texture);
    if (object != nullptr && m_validate) {
        validateGenerateMipmaps((*object)->desc);
    }
}

std::span<std::byte> NullDevice::map(BufferHandle buffer) {
    Object<BufferDesc>* object = m_buffers.tryGet(buffer);
    TESERRA_ASSERT(object != nullptr, "map() of buffer {}, which is not alive", buffer);
    if (object == nullptr) {
        return {};
    }
    if (m_validate) {
        validateMapBuffer((*object)->desc);
    }
    return (*object)->data;
}

void NullDevice::beginFrame() {
    TESERRA_ASSERT(!m_inFrame, "beginFrame() twice without endFrame()");
    // Reusing the slot waits for the frame that last used it: that frame and every earlier one are complete.
    if (m_frame >= kMaxFramesInFlight) {
        m_completedFrames = std::max(m_completedFrames, m_frame - kMaxFramesInFlight + 1);
    }
    releaseCompleted();
    for (CommandList& list : m_commandLists[frameSlot()]) {
        list.reset();
    }
    m_commandListsInUse = 0;
    m_submitted.clear();
    // The slot's previous frame is complete: its timings are results now.
    TimedFrame& timed = m_timedFrames[frameSlot()];
    if (timed.timed) {
        for (const backend::GpuTimingFrame::Group& group : timed.groups.groups()) {
            if (group.closed) {
                m_gpuResults.add(timed.groups.name(group), group.begin, group.end, group.depth,
                                 timed.groups.frame());
            }
        }
    }
    timed.timed = m_gpuTiming;
    timed.groups.reset(m_frame, 0);
    m_inFrame = true;
}

void NullDevice::endFrame() {
    TESERRA_ASSERT(m_inFrame, "endFrame() without beginFrame()");
    m_inFrame = false;
    ++m_frame;
}

void NullDevice::waitIdle() {
    // The GPU finishes everything submitted. Inside a frame, the current frame's later commands may still
    // use what it destroyed, so only the ended frames count as complete.
    m_completedFrames = m_frame;
    releaseCompleted();
}

CommandList& NullDevice::acquireCommandList() {
    TESERRA_ASSERT(m_inFrame, "acquireCommandList() outside beginFrame() / endFrame()");
    std::deque<CommandList>& lists = m_commandLists[frameSlot()];
    if (m_commandListsInUse == lists.size()) {
        lists.emplace_back();
    }
    return lists[m_commandListsInUse++];
}

void NullDevice::submit(CommandList& commands) {
    commands.finish();
    if (m_validate) {
        validateCommands(commands, NullLookup(*this), m_limits);
    }
    m_submitted.push_back(&commands);
    TimedFrame& timed = m_timedFrames[frameSlot()];
    if (m_inFrame && timed.timed) {
        for (const Command command : commands.commands()) {
            const auto now = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                  std::chrono::steady_clock::now().time_since_epoch())
                                                  .count());
            if (command.type() == CommandType::PushDebugGroup) {
                static_cast<void>(timed.groups.begin(command.debugLabel(), now));
            } else if (command.type() == CommandType::PopDebugGroup) {
                timed.groups.end(now);
            }
        }
    }
}

usize NullDevice::liveObjectCount() const noexcept {
    usize count = 0;
    const auto add = [&](auto /*handle*/, const auto& /*object*/) { ++count; };
    m_buffers.forEach(add);
    m_textures.forEach(add);
    m_samplers.forEach(add);
    m_shaderModules.forEach(add);
    m_bindGroupLayouts.forEach(add);
    m_pipelineLayouts.forEach(add);
    m_bindGroups.forEach(add);
    m_pipelines.forEach(add);
    m_computePipelines.forEach(add);
    return count;
}

const BufferDesc* NullDevice::buffer(BufferHandle handle) const noexcept {
    return find(m_buffers, handle);
}

const TextureDesc* NullDevice::texture(TextureHandle handle) const noexcept {
    return find(m_textures, handle);
}

const SamplerDesc* NullDevice::sampler(SamplerHandle handle) const noexcept {
    return find(m_samplers, handle);
}

const ShaderModuleDesc* NullDevice::shaderModule(ShaderModuleHandle handle) const noexcept {
    return find(m_shaderModules, handle);
}

const BindGroupLayoutDesc* NullDevice::bindGroupLayout(BindGroupLayoutHandle handle) const noexcept {
    return find(m_bindGroupLayouts, handle);
}

const PipelineLayoutDesc* NullDevice::pipelineLayout(PipelineLayoutHandle handle) const noexcept {
    return find(m_pipelineLayouts, handle);
}

const BindGroupDesc* NullDevice::bindGroup(BindGroupHandle handle) const noexcept {
    return find(m_bindGroups, handle);
}

const GraphicsPipelineDesc* NullDevice::graphicsPipeline(GraphicsPipelineHandle handle) const noexcept {
    return find(m_pipelines, handle);
}

const ComputePipelineDesc* NullDevice::computePipeline(ComputePipelineHandle handle) const noexcept {
    return find(m_computePipelines, handle);
}

const ShaderReflection* NullDevice::shaderReflection(ShaderModuleHandle handle) const noexcept {
    const Object<ShaderModuleDesc>* object = m_shaderModules.tryGet(handle);
    return object != nullptr ? &(*object)->reflection : nullptr;
}

const StoredPipelineLayout* NullDevice::storedPipelineLayout(PipelineLayoutHandle handle) const noexcept {
    const Object<PipelineLayoutDesc>* object = m_pipelineLayouts.tryGet(handle);
    return object != nullptr ? &(*object)->pipelineLayout : nullptr;
}

const StoredBindGroup* NullDevice::storedBindGroup(BindGroupHandle handle) const noexcept {
    const Object<BindGroupDesc>* object = m_bindGroups.tryGet(handle);
    return object != nullptr ? &(*object)->group : nullptr;
}

const StoredPipelineLayout*
NullDevice::storedGraphicsPipelineLayout(GraphicsPipelineHandle handle) const noexcept {
    const Object<GraphicsPipelineDesc>* object = m_pipelines.tryGet(handle);
    return object != nullptr ? &(*object)->pipelineLayout : nullptr;
}

const StoredPipelineLayout*
NullDevice::storedComputePipelineLayout(ComputePipelineHandle handle) const noexcept {
    const Object<ComputePipelineDesc>* object = m_computePipelines.tryGet(handle);
    return object != nullptr ? &(*object)->pipelineLayout : nullptr;
}

std::span<const std::byte> NullDevice::bufferData(BufferHandle handle) const noexcept {
    const Object<BufferDesc>* object = m_buffers.tryGet(handle);
    return object != nullptr ? std::span<const std::byte>((*object)->data) : std::span<const std::byte>();
}

std::span<const std::byte> NullDevice::textureData(TextureHandle handle, u32 mipLevel) const noexcept {
    const Object<TextureDesc>* object = m_textures.tryGet(handle);
    if (object == nullptr || mipLevel >= (*object)->mips.size()) {
        return {};
    }
    return (*object)->mips[mipLevel];
}

} // namespace teserra::rhi::null
