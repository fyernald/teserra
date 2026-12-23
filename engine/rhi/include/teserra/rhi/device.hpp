#pragma once

// The device: factory and owner of every GPU object, command submission and frame pacing
// (docs/architecture/rhi.md#objects). Devices are created through createDevice() with the backends the
// build includes; engine code only sees this interface.

#include <teserra/core/config.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/binding.hpp>
#include <teserra/rhi/buffer.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/gpu_timing.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/limits.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/sampler.hpp>
#include <teserra/rhi/shader.hpp>
#include <teserra/rhi/swapchain.hpp>
#include <teserra/rhi/texture.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace teserra::platform {
class Window;
}

namespace teserra::rhi {

/// Graphics API behind a Device.
enum class Backend : u8 {
    OpenGL, ///< OpenGL 4.5 core (ADR-0004).
    Vulkan, ///< Vulkan 1.3 (future).
    Null,   ///< No GPU: records and validates, for headless tests.
};

/// Name of a backend, e.g. "OpenGL".
[[nodiscard]] std::string_view backendName(Backend backend) noexcept;

/// What a device is, for logs, the Profiler window and crash reports. A fact the driver does not tell is an
/// empty string.
struct DeviceInfo {
    /// The GPU, e.g. "NVIDIA GeForce RTX 3080/PCIe/SSE2".
    std::string name;
    /// Who makes it, e.g. "NVIDIA Corporation".
    std::string vendor;
    /// The driver and API version, e.g. "OpenGL 4.6.0 NVIDIA 617.42".
    std::string driver;
};

/// Creation parameters of a device.
struct DeviceDesc {
    /// The backend to create the device with.
    Backend backend = Backend::OpenGL;
    /// RHI-level checks of descriptors and command lists before they reach the backend.
    bool enableValidation = TESERRA_DEBUG_BUILD != 0;
    /// The backend's own debug facilities: driver debug output, validation layers.
    bool enableBackendDebug = TESERRA_DEBUG_BUILD != 0;
    /// Used when the device is created for a window.
    SwapchainDesc swapchain{};
};

/// Factory and owner of GPU objects. Objects are referred to by handles; destroy() makes a handle stale
/// at once, while the backend keeps the GPU object until no frame in flight uses it. Created, used and
/// destroyed on the main thread. Virtual calls happen per object and per submission, never per draw:
/// draws are recorded into a CommandList.
class Device {
public:
    Device() = default;
    virtual ~Device() = default;

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    Device(Device&&) = delete;
    Device& operator=(Device&&) = delete;

    /// Which backend implements this device.
    [[nodiscard]] virtual Backend backend() const noexcept = 0;
    /// What the device supports: sizes, alignments and counts.
    [[nodiscard]] virtual const DeviceLimits& limits() const noexcept = 0;
    /// The GPU and its driver, fixed when the device is created.
    [[nodiscard]] virtual const DeviceInfo& info() const noexcept = 0;

    /// Create objects from their descriptors; a failure (validation, driver) is an Error, never an exception.
    [[nodiscard]] virtual Result<BufferHandle> createBuffer(const BufferDesc& desc) = 0;
    /// Creates a texture.
    [[nodiscard]] virtual Result<TextureHandle> createTexture(const TextureDesc& desc) = 0;
    /// Creates a sampler.
    [[nodiscard]] virtual Result<SamplerHandle> createSampler(const SamplerDesc& desc) = 0;
    /// Fails with ErrorCode::CompilationFailed if the backend cannot compile the shader.
    [[nodiscard]] virtual Result<ShaderModuleHandle> createShaderModule(const ShaderModuleDesc& desc) = 0;
    /// Creates a bind group layout.
    [[nodiscard]] virtual Result<BindGroupLayoutHandle>
    createBindGroupLayout(const BindGroupLayoutDesc& desc) = 0;
    /// Creates a pipeline layout.
    [[nodiscard]] virtual Result<PipelineLayoutHandle>
    createPipelineLayout(const PipelineLayoutDesc& desc) = 0;
    /// The resources are not kept alive by the group: destroying one while a group that uses it may still be
    /// bound is a bug that validation reports.
    [[nodiscard]] virtual Result<BindGroupHandle> createBindGroup(const BindGroupDesc& desc) = 0;
    /// Creates a graphics pipeline.
    [[nodiscard]] virtual Result<GraphicsPipelineHandle>
    createGraphicsPipeline(const GraphicsPipelineDesc& desc) = 0;
    /// Fails with ErrorCode::CompilationFailed if the backend cannot link the compute shader.
    [[nodiscard]] virtual Result<ComputePipelineHandle>
    createComputePipeline(const ComputePipelineDesc& desc) = 0;

    /// Destroys the object behind a handle; null handles are ignored. Using a destroyed handle is a bug
    /// that validation reports.
    virtual void destroy(BufferHandle handle) = 0;
    /// Destroys a texture, as destroy(BufferHandle) does.
    virtual void destroy(TextureHandle handle) = 0;
    /// Destroys a sampler, as destroy(BufferHandle) does.
    virtual void destroy(SamplerHandle handle) = 0;
    /// Destroys a shader module, as destroy(BufferHandle) does.
    virtual void destroy(ShaderModuleHandle handle) = 0;
    /// Destroys a bind group layout, as destroy(BufferHandle) does.
    virtual void destroy(BindGroupLayoutHandle handle) = 0;
    /// Destroys a pipeline layout, as destroy(BufferHandle) does.
    virtual void destroy(PipelineLayoutHandle handle) = 0;
    /// Destroys a bind group, as destroy(BufferHandle) does.
    virtual void destroy(BindGroupHandle handle) = 0;
    /// Destroys a graphics pipeline, as destroy(BufferHandle) does.
    virtual void destroy(GraphicsPipelineHandle handle) = 0;
    /// Destroys a compute pipeline, as the other overloads do.
    virtual void destroy(ComputePipelineHandle handle) = 0;

    /// Copies `data` into `buffer` from byte `offset` on. The bytes are copied before the call returns, so
    /// the caller may reuse its memory at once. On the GPU, the write comes after the command lists submitted
    /// before the call and before those submitted after it. The buffer needs BufferUsage::CopyDst and
    /// MemoryLocation::GpuOnly; Upload buffers are written through map(). Empty data does nothing.
    virtual void writeBuffer(BufferHandle buffer, u64 offset, std::span<const std::byte> data) = 0;
    /// Copies texels from `data` into `region` of `texture`. `data` holds the region's rows top row first
    /// (docs/architecture/rhi.md#conventions), each `bytesPerRow` bytes after the previous one (0 means
    /// tightly packed), and its layers one after another. The bytes are copied before the call returns and
    /// are ordered on the GPU like writeBuffer(). The texture needs TextureUsage::CopyDst and a color format;
    /// depth textures cannot be uploaded in v1.
    virtual void writeTexture(TextureHandle texture, const TextureRegion& region,
                              std::span<const std::byte> data, u32 bytesPerRow = 0) = 0;
    /// Fills mip levels 1 and up of every layer of `texture` from level 0, ordered like writeTexture(). sRGB
    /// textures are filtered in linear space. The texture needs more than one mip level,
    /// TextureUsage::CopyDst and a format that is filterable and renderable (FormatCapabilities).
    virtual void generateMipmaps(TextureHandle texture) = 0;
    /// The memory of an Upload or Readback buffer. It stays mapped while the buffer lives, so every call
    /// returns the same span of BufferDesc::sizeInBytes bytes. The CPU must not overwrite what submitted work
    /// may still read. A Readback buffer holds the GPU's writes once that work has completed: after
    /// waitIdle(), or once its frame slot is reused.
    [[nodiscard]] virtual std::span<std::byte> map(BufferHandle buffer) = 0;

    /// Starts a frame: waits until the frame slot being reused is no longer in flight, then releases what
    /// it held (command lists, destroyed objects).
    virtual void beginFrame() = 0;
    /// Ends the frame started by beginFrame().
    virtual void endFrame() = 0;
    /// The slot of the current frame (or, between frames, of the next one): frame N uses slot
    /// N % kMaxFramesInFlight. Per-frame resources, such as the regions of a ring buffer, come one per slot;
    /// after beginFrame(), the GPU no longer reads what the slot's previous frame left in them.
    [[nodiscard]] virtual u32 frameSlot() const noexcept = 0;

    /// An empty command list owned by the current frame, valid until the frame slot is reused.
    [[nodiscard]] virtual CommandList& acquireCommandList() = 0;
    /// Hands recorded commands to the GPU, in submission order.
    virtual void submit(CommandList& commands) = 0;

    /// The swapchain of the device's window; null for a headless device.
    [[nodiscard]] virtual Swapchain* swapchain() noexcept = 0;

    /// Waits until the GPU has finished all submitted work: for shutdown, resizing and tests. Outside a
    /// frame, it also releases every destroyed object.
    virtual void waitIdle() = 0;

    /// Frames ended since the device was created: the frame being recorded is frameNumber().
    [[nodiscard]] virtual u64 frameNumber() const noexcept { return 0; }

    /// Whether the backend can time debug groups on the GPU (<teserra/rhi/gpu_timing.hpp>). Backends without
    /// it keep these defaults.
    [[nodiscard]] virtual bool isGpuTimingSupported() const noexcept { return false; }
    /// Times every debug group of the command lists submitted from the next frame on (off by default). Each
    /// frame times at most kMaxGpuTimingsPerFrame groups.
    virtual void setGpuTiming(bool /*enabled*/) {}
    /// Whether GPU timing is on.
    [[nodiscard]] virtual bool isGpuTiming() const noexcept { return false; }
    /// Calls `visit(context, timing)` for every timed group whose results arrived since the last call (frames
    /// the GPU has finished), oldest frame first. Results not read are dropped when newer ones replace them.
    virtual void readGpuTimings(GpuTimingVisitor /*visit*/, void* /*context*/) {}

    /// readGpuTimings() with any callable taking `const GpuTiming&`.
    template <typename Visit>
    void forEachGpuTiming(Visit&& visit) {
        readGpuTimings(
            [](void* context, const GpuTiming& timing) {
                (*static_cast<std::remove_reference_t<Visit>*>(context))(timing);
            },
            &visit);
    }

    /// The groups one frame times, at most.
    static constexpr usize kMaxGpuTimingsPerFrame = 128;
};

/// A backend's device constructor. `window` is null for a headless device; a backend that needs a window
/// fails with ErrorCode::Unsupported then.
using CreateDeviceFunction = Result<std::unique_ptr<Device>> (*)(const DeviceDesc& desc,
                                                                 platform::Window* window);

/// How a backend is offered to createDevice(). Each backend library exports one (for example
/// rhi::null::backendFactory()); the engine passes those the build includes.
struct BackendFactory {
    /// The backend this factory creates devices of.
    Backend backend = Backend::Null;
    /// The function that creates a device of the backend.
    CreateDeviceFunction create = nullptr;
};

/// Creates a device with the factory for `desc.backend` among `backends`, for `window` (null for a
/// headless device). Fails with ErrorCode::Unsupported if no factory is given for that backend, i.e. it is
/// not compiled in. Each backend may appear at most once in `backends`.
[[nodiscard]] Result<std::unique_ptr<Device>> createDevice(const DeviceDesc& desc, platform::Window* window,
                                                           std::span<const BackendFactory> backends);

} // namespace teserra::rhi
