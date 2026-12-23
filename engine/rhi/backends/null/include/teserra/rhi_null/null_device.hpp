#pragma once

// The null backend (docs/architecture/rhi.md#null-backend): a Device without a GPU, for tests and headless
// runs. It keeps resources in handle pools, validates descriptors and submitted command lists, and keeps the
// lists of the last frame for tests to inspect. Nothing is drawn.
//
//   auto device = rhi::null::createHeadlessDevice();
//   device->beginFrame();
//   rhi::CommandList& commands = device->acquireCommandList();
//   ...
//   device->submit(commands);
//   device->endFrame();
//   CHECK(rhi::describeCommands(*device->submitted()[0]) == "...");

#include <teserra/core/handle_pool.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/backend/gpu_timing_store.hpp>
#include <teserra/rhi/backend/validation.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/limits.hpp>
#include <teserra/rhi/shader_blob.hpp>

#include <array>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace teserra::rhi::null {

class NullDevice;

/// The null backend, for createDevice(). With a window, the device has a swapchain of the window's
/// framebuffer size; without one, it has none. Creation never fails.
[[nodiscard]] BackendFactory backendFactory() noexcept;

/// A null device without a window, for tests: `desc.backend` is ignored.
[[nodiscard]] std::unique_ptr<NullDevice> createHeadlessDevice(const DeviceDesc& desc = {});

/// The swapchain of a null device: one image, a texture of the device with RenderTarget usage.
class NullSwapchain final : public Swapchain {
public:
    /// A swapchain of `device` with an image of `framebufferSize`.
    NullSwapchain(NullDevice& device, const SwapchainDesc& desc, UVec2 framebufferSize);
    ~NullSwapchain() override;

    NullSwapchain(const NullSwapchain&) = delete;
    NullSwapchain& operator=(const NullSwapchain&) = delete;
    NullSwapchain(NullSwapchain&&) = delete;
    NullSwapchain& operator=(NullSwapchain&&) = delete;

    /// Swapchain interface: one image of the window's size; present() only counts.
    [[nodiscard]] TextureHandle acquireNextImage() override { return m_image; }
    void present() override;
    /// A new size gets a new image handle; 0x0 (minimized) gets none until the next resize.
    void resize(UVec2 framebufferSize) override;
    [[nodiscard]] UVec2 size() const noexcept override { return m_size; }
    [[nodiscard]] Format format() const noexcept override { return m_format; }
    /// Remembers the mode, so tests can read it.
    void setPresentMode(PresentMode mode) override { m_presentMode = mode; }
    [[nodiscard]] PresentMode presentMode() const noexcept override { return m_presentMode; }

    /// Calls of present() so far.
    [[nodiscard]] u64 presentCount() const noexcept { return m_presentCount; }

private:
    void createImage();
    void releaseImage();

    NullDevice& m_device;
    Format m_format;
    UVec2 m_size;
    TextureHandle m_image;
    u64 m_presentCount = 0;
    PresentMode m_presentMode = PresentMode::Fifo;
};

/// A Device without a GPU (see createHeadlessDevice()); the members below Device's let tests inspect it.
class NullDevice final : public Device {
public:
    /// `window` may be null for a headless device.
    NullDevice(const DeviceDesc& desc, platform::Window* window);
    ~NullDevice() override;

    NullDevice(const NullDevice&) = delete;
    NullDevice& operator=(const NullDevice&) = delete;
    NullDevice(NullDevice&&) = delete;
    NullDevice& operator=(NullDevice&&) = delete;

    /// Device interface; see <teserra/rhi/device.hpp>.
    [[nodiscard]] Backend backend() const noexcept override { return Backend::Null; }
    /// The guaranteed minimums of DeviceLimits.
    [[nodiscard]] const DeviceLimits& limits() const noexcept override { return m_limits; }
    /// "Null device" by "Teserra", without a driver.
    [[nodiscard]] const DeviceInfo& info() const noexcept override { return m_info; }

    [[nodiscard]] Result<BufferHandle> createBuffer(const BufferDesc& desc) override;
    /// Creates a texture; the texels written to it are kept in CPU memory (textureData()).
    [[nodiscard]] Result<TextureHandle> createTexture(const TextureDesc& desc) override;
    /// Creates a sampler.
    [[nodiscard]] Result<SamplerHandle> createSampler(const SamplerDesc& desc) override;
    /// Reads the .tshader blob like every backend (readShaderModuleBlob) and keeps its reflection for
    /// validation.
    [[nodiscard]] Result<ShaderModuleHandle> createShaderModule(const ShaderModuleDesc& desc) override;
    /// Creates a bind group layout, keeping a copy of its entries sorted by binding.
    [[nodiscard]] Result<BindGroupLayoutHandle>
    createBindGroupLayout(const BindGroupLayoutDesc& desc) override;
    /// Creates a pipeline layout, keeping a copy of the entries of its groups.
    [[nodiscard]] Result<PipelineLayoutHandle> createPipelineLayout(const PipelineLayoutDesc& desc) override;
    [[nodiscard]] Result<BindGroupHandle> createBindGroup(const BindGroupDesc& desc) override;
    /// Asserts that the shaders are alive.
    [[nodiscard]] Result<GraphicsPipelineHandle>
    createGraphicsPipeline(const GraphicsPipelineDesc& desc) override;
    /// Dispatches are validated and recorded, but no shader runs.
    [[nodiscard]] Result<ComputePipelineHandle>
    createComputePipeline(const ComputePipelineDesc& desc) override;

    /// Makes the handle stale at once, but keeps the object until the frames that may use it have completed
    /// on the fake GPU (see beginFrame()), as a Vulkan backend must: pendingDestructionCount() counts them.
    /// Null handles are ignored; stale ones assert.
    void destroy(BufferHandle handle) override;
    /// Destroys a texture, as destroy(BufferHandle) does.
    void destroy(TextureHandle handle) override;
    /// Destroys a sampler, as destroy(BufferHandle) does.
    void destroy(SamplerHandle handle) override;
    /// Destroys a shader module, as destroy(BufferHandle) does.
    void destroy(ShaderModuleHandle handle) override;
    /// Destroys a bind group layout, as destroy(BufferHandle) does.
    void destroy(BindGroupLayoutHandle handle) override;
    /// Destroys a pipeline layout, as destroy(BufferHandle) does.
    void destroy(PipelineLayoutHandle handle) override;
    /// Destroys a bind group, as destroy(BufferHandle) does.
    void destroy(BindGroupHandle handle) override;
    /// Destroys a graphics pipeline, as destroy(BufferHandle) does.
    void destroy(GraphicsPipelineHandle handle) override;
    /// Destroys a compute pipeline, as the other overloads do.
    void destroy(ComputePipelineHandle handle) override;

    /// Copies into the buffer's CPU memory (bufferData()).
    void writeBuffer(BufferHandle buffer, u64 offset, std::span<const std::byte> data) override;
    /// Copies into the texture's CPU memory (textureData()).
    void writeTexture(TextureHandle texture, const TextureRegion& region, std::span<const std::byte> data,
                      u32 bytesPerRow = 0) override;
    /// Validates only: the mip levels are not computed.
    void generateMipmaps(TextureHandle texture) override;
    /// The buffer's CPU memory. Copy commands are validated but not executed, so the GPU never writes it.
    [[nodiscard]] std::span<std::byte> map(BufferHandle buffer) override;

    /// Starts a frame and forgets the lists submitted in the previous one (submitted()). The fake GPU
    /// completes a frame when the frame that reuses its slot begins, kMaxFramesInFlight frames later, which
    /// is when a real device waits for its fence; objects destroyed during or before it are released then.
    void beginFrame() override;
    void endFrame() override;
    [[nodiscard]] u32 frameSlot() const noexcept override {
        return static_cast<u32>(m_frame % kMaxFramesInFlight);
    }

    [[nodiscard]] CommandList& acquireCommandList() override;
    /// Finishes the list, validates it against the device's objects with validateCommands() when
    /// DeviceDesc::enableValidation is set, and keeps it.
    void submit(CommandList& commands) override;

    [[nodiscard]] Swapchain* swapchain() noexcept override { return m_swapchain.get(); }

    /// Completes every ended frame on the fake GPU. Outside a frame, that releases every destroyed object.
    void waitIdle() override;

    [[nodiscard]] u64 frameNumber() const noexcept override { return m_frame; }
    /// GPU timings on the null device: the CPU's time when each debug group is submitted, so durations are
    /// near zero; the results arrive when the frame's slot is reused, as with a real GPU.
    [[nodiscard]] bool isGpuTimingSupported() const noexcept override { return true; }
    void setGpuTiming(bool enabled) override { m_gpuTiming = enabled; }
    /// Whether GPU timing is on.
    [[nodiscard]] bool isGpuTiming() const noexcept override { return m_gpuTiming; }
    void readGpuTimings(GpuTimingVisitor visit, void* context) override { m_gpuResults.read(visit, context); }

    // Inspection, for tests.

    /// The lists submitted since the last beginFrame(), in order. They stay valid until their frame slot is
    /// reused, kMaxFramesInFlight frames later.
    [[nodiscard]] std::span<const CommandList* const> submitted() const noexcept { return m_submitted; }
    /// Frames ended so far.
    [[nodiscard]] u64 frameCount() const noexcept { return m_frame; }
    /// Frames the fake GPU has completed: frames 0 to completedFrameCount() - 1.
    [[nodiscard]] u64 completedFrameCount() const noexcept { return m_completedFrames; }
    /// Destroyed objects whose frames have not completed yet, so they are not released.
    [[nodiscard]] usize pendingDestructionCount() const noexcept { return m_retired.size(); }
    /// Live objects of every kind, swapchain images included.
    [[nodiscard]] usize liveObjectCount() const noexcept;

    /// The descriptor an object was created with, or nullptr if the handle is not alive. Its views (debug
    /// name, shader code, vertex layouts, entries) point into copies the device owns, valid while the object
    /// lives. The entries of bind group layouts and bind groups are sorted by binding.
    [[nodiscard]] const BufferDesc* buffer(BufferHandle handle) const noexcept;
    /// The description of a live texture, or nullptr.
    [[nodiscard]] const TextureDesc* texture(TextureHandle handle) const noexcept;
    /// The description of a live sampler, or nullptr.
    [[nodiscard]] const SamplerDesc* sampler(SamplerHandle handle) const noexcept;
    /// The description of a live shader module, or nullptr.
    [[nodiscard]] const ShaderModuleDesc* shaderModule(ShaderModuleHandle handle) const noexcept;
    /// The description of a live bind group layout, or nullptr.
    [[nodiscard]] const BindGroupLayoutDesc* bindGroupLayout(BindGroupLayoutHandle handle) const noexcept;
    /// The description of a live pipeline layout, or nullptr.
    [[nodiscard]] const PipelineLayoutDesc* pipelineLayout(PipelineLayoutHandle handle) const noexcept;
    /// The description of a live bind group, or nullptr.
    [[nodiscard]] const BindGroupDesc* bindGroup(BindGroupHandle handle) const noexcept;
    /// The description of a live graphics pipeline, or nullptr.
    [[nodiscard]] const GraphicsPipelineDesc* graphicsPipeline(GraphicsPipelineHandle handle) const noexcept;
    /// The description of a live compute pipeline, as the lookups above; nullptr if the handle is not alive.
    [[nodiscard]] const ComputePipelineDesc* computePipeline(ComputePipelineHandle handle) const noexcept;
    /// The reflection of a shader module's .tshader blob; nullptr if the handle is not alive.
    [[nodiscard]] const ShaderReflection* shaderReflection(ShaderModuleHandle handle) const noexcept;
    /// What validation keeps of a pipeline layout, a bind group, or the layout of a pipeline; nullptr if the
    /// handle is not alive.
    [[nodiscard]] const backend::StoredPipelineLayout*
    storedPipelineLayout(PipelineLayoutHandle handle) const noexcept;
    /// What validation keeps of a bind group; nullptr if the handle is not alive.
    [[nodiscard]] const backend::StoredBindGroup* storedBindGroup(BindGroupHandle handle) const noexcept;
    /// What validation keeps of the layout of a graphics pipeline; nullptr if the handle is not alive.
    [[nodiscard]] const backend::StoredPipelineLayout*
    storedGraphicsPipelineLayout(GraphicsPipelineHandle handle) const noexcept;
    /// What validation keeps of the layout of a compute pipeline; nullptr if the handle is not alive.
    [[nodiscard]] const backend::StoredPipelineLayout*
    storedComputePipelineLayout(ComputePipelineHandle handle) const noexcept;
    /// The memory of a buffer, zero-initialized at creation and written by writeBuffer() and through map();
    /// empty if the handle is not alive.
    [[nodiscard]] std::span<const std::byte> bufferData(BufferHandle handle) const noexcept;
    /// The texels of one mip level of a texture as writeTexture() left them: its layers one after another,
    /// each tightly packed rows, top row first. Empty until the level is first written (texels not written
    /// since are zero), and if the handle is not alive or the level does not exist.
    [[nodiscard]] std::span<const std::byte> textureData(TextureHandle handle,
                                                         u32 mipLevel = 0) const noexcept;

private:
    friend class NullSwapchain;

    // Each object owns the data its descriptor's views point to; behind a unique_ptr so that it does not
    // move when a pool grows.
    template <typename Desc>
    struct Stored {
        Desc desc;
        std::string debugName;
        std::string entryPoint;
        std::vector<std::byte> blob;
        std::vector<std::byte> data; // a buffer's memory
        // A texture's memory per mip level, allocated by the first write to the level.
        std::vector<std::vector<std::byte>> mips;
        std::vector<VertexBufferLayout> vertexBuffers;
        std::vector<VertexAttribute> vertexAttributes;
        ShaderReflection reflection;                     // a shader module's, from its .tshader blob
        backend::StoredBindGroupLayout layout;           // a bind group layout's entries
        std::vector<BindGroupLayoutHandle> groupLayouts; // a pipeline layout's handles
        backend::StoredPipelineLayout pipelineLayout; // a pipeline layout's groups, or a pipeline's layout's
        backend::StoredBindGroup group;               // a bind group's entries and its layout's
    };
    template <typename Desc>
    using Object = std::unique_ptr<Stored<Desc>>;

    template <typename Desc>
    [[nodiscard]] static Object<Desc> store(const Desc& desc);

    [[nodiscard]] TextureHandle createSwapchainImage(Format format, UVec2 size);
    // A pipeline's copy of its layout, with what validation needs of its shaders.
    template <typename Desc>
    [[nodiscard]] backend::StoredPipelineLayout pipelineLayoutOf(const Desc& desc) const;
    // Destroys `handle` in `pool` and keeps its object until the frames that may use it have completed.
    template <typename Desc, typename Tag>
    void retire(HandlePool<Object<Desc>, Tag>& pool, Handle<Tag> handle);
    // Releases the retired objects whose last frame has completed.
    void releaseCompleted();

    DeviceLimits m_limits{};
    DeviceInfo m_info{.name = "Null device", .vendor = "Teserra", .driver = {}};
    bool m_validate;
    HandlePool<Object<BufferDesc>, BufferTag> m_buffers;
    HandlePool<Object<TextureDesc>, TextureTag> m_textures;
    HandlePool<Object<SamplerDesc>, SamplerTag> m_samplers;
    HandlePool<Object<ShaderModuleDesc>, ShaderModuleTag> m_shaderModules;
    HandlePool<Object<BindGroupLayoutDesc>, BindGroupLayoutTag> m_bindGroupLayouts;
    HandlePool<Object<PipelineLayoutDesc>, PipelineLayoutTag> m_pipelineLayouts;
    HandlePool<Object<BindGroupDesc>, BindGroupTag> m_bindGroups;
    HandlePool<Object<GraphicsPipelineDesc>, GraphicsPipelineTag> m_pipelines;
    HandlePool<Object<ComputePipelineDesc>, ComputePipelineTag> m_computePipelines;
    std::unique_ptr<NullSwapchain> m_swapchain;

    u64 m_frame = 0;
    bool m_inFrame = false;
    bool m_gpuTiming = false;
    // Per frame slot, the groups timed in the frame that used it (when `timed`), and the finished results.
    struct TimedFrame {
        backend::GpuTimingFrame groups;
        bool timed = false;
    };
    std::array<TimedFrame, kMaxFramesInFlight> m_timedFrames;
    backend::GpuTimingResults m_gpuResults;
    u64 m_completedFrames = 0;
    // A destroyed object and the last frame that may use it; type-erased, so one queue holds every kind.
    struct Retired {
        u64 lastFrame = 0;
        std::shared_ptr<void> object;
    };
    std::vector<Retired> m_retired;
    // Command lists of each frame slot; a deque keeps handed-out references valid when it grows.
    std::array<std::deque<CommandList>, kMaxFramesInFlight> m_commandLists;
    usize m_commandListsInUse = 0; // of the current frame slot
    std::vector<const CommandList*> m_submitted;
};

} // namespace teserra::rhi::null
