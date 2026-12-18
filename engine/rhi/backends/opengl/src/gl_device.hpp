#pragma once

// The OpenGL 4.5 Device (docs/architecture/rhi.md#opengl-backend-mapping). GL functions are called through
// the device's own glad function table (MX mode, ADR-0009), on the thread that created the device, with the
// window's context current.

#include <teserra/core/handle_pool.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/backend/gpu_timing_store.hpp>
#include <teserra/rhi/backend/validation.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/limits.hpp>
#include <teserra/rhi/shader_blob.hpp>

#include "gl_gpu_profiler.hpp"
#include "gl_pipeline_state.hpp"
#include <glad/gl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace teserra::platform {
class OpenGlContext;
class Window;
} // namespace teserra::platform

namespace teserra::rhi::opengl {

class GlSwapchain;

/// A buffer of the device.
struct GlBuffer {
    GLuint name = 0;
    u64 size = 0;
    BufferUsage usage = BufferUsage::None;
    MemoryLocation memory = MemoryLocation::GpuOnly;
    /// The persistent mapping of an Upload or Readback buffer; null for GpuOnly.
    std::byte* mapped = nullptr;
    std::string debugName;

    /// The descriptor the buffer was created with, for validation; its name is valid until the device creates
    /// or destroys objects.
    [[nodiscard]] BufferDesc desc() const noexcept {
        return {.sizeInBytes = size, .usage = usage, .memory = memory, .debugName = debugName};
    }
};

/// A compiled shader stage; pipelines link programs from these (#34).
struct GlShaderModule {
    GLuint shader = 0;
    ShaderStage stage = ShaderStage::Vertex;
    // Of the .tshader blob, for validation.
    ShaderReflection reflection;
    std::string debugName;
};

/// A graphics pipeline: a program shared by the pipelines with the same shaders, its own vertex array, and
/// the state that binding it sets.
struct GlPipeline {
    GLuint program = 0;
    /// Whether the program has the SPIRV_Cross_BaseInstance uniform (see GlDevice::applyBaseInstance()).
    bool emulatesBaseInstance = false;
    GLuint vertexArray = 0;
    GlPipelineState state{};
    GLenum primitiveMode = GL_TRIANGLES;
    /// The vertex buffer slots; draws bind buffers with their strides.
    std::array<VertexBufferLayout, kMaxVertexBuffers> vertexBuffers{};
    u32 vertexBufferCount = 0;
    /// The descriptor without its views (vertex layouts, attributes, name), for validation; see desc().
    GraphicsPipelineDesc stored{};
    // The layout the pipeline was created with: its groups for validation, its push-constant range for draws.
    backend::StoredPipelineLayout layout;
    std::string debugName;

    /// The descriptor the pipeline was created with, with its vertex buffer layouts but not its attributes.
    /// Its views are valid until the device creates or destroys objects.
    [[nodiscard]] GraphicsPipelineDesc desc() const noexcept {
        GraphicsPipelineDesc result = stored;
        result.vertexBuffers = std::span(vertexBuffers.data(), vertexBufferCount);
        result.debugName = debugName;
        return result;
    }
};

/// A compute pipeline: its own program, and the layout that binding it applies (ADR-0043).
struct GlComputePipeline {
    GLuint program = 0;
    ShaderModuleHandle shader{};
    /// Whether its layout has a read-write storage buffer, so dispatches with it need a memory barrier.
    bool writesStorage = false;
    // The layout the pipeline was created with: its groups for validation, its push-constant range for
    // dispatches.
    backend::StoredPipelineLayout layout;
    PipelineLayoutHandle layoutHandle{};
    std::string debugName;

    /// The descriptor the pipeline was created with; its name is valid until the device creates or destroys
    /// objects.
    [[nodiscard]] ComputePipelineDesc desc() const noexcept {
        return {.shader = shader, .layout = layoutHandle, .debugName = debugName};
    }
};

/// A texture of the device.
struct GlTexture {
    GLuint name = 0;
    TextureDimension dimension = TextureDimension::Tex2D;
    Format format = Format::Undefined;
    UVec2 size{};
    u32 layers = 1;
    /// Resolved: never kAllMips.
    u32 mipLevels = 1;
    TextureUsage usage = TextureUsage::None;
    std::string debugName;

    /// The descriptor the texture was created with (kAllMips resolved), for validation; its name is valid
    /// until the device creates or destroys objects.
    [[nodiscard]] TextureDesc desc() const noexcept {
        return {.dimension = dimension,
                .format = format,
                .width = size.x,
                .height = size.y,
                .depthOrLayers = layers,
                .mipLevels = mipLevels,
                .usage = usage,
                .debugName = debugName};
    }
};

/// A sampler object of the device.
struct GlSampler {
    GLuint name = 0;
    /// The descriptor without its name; see desc().
    SamplerDesc stored{};
    std::string debugName;

    /// The descriptor the sampler was created with, for validation; its name is valid until the device
    /// creates or destroys objects.
    [[nodiscard]] SamplerDesc desc() const noexcept {
        SamplerDesc result = stored;
        result.debugName = debugName;
        return result;
    }
};

/// The attachments a framebuffer object is made of; framebuffers are cached by it.
struct FramebufferKey {
    struct Attachment {
        TextureHandle texture{};
        u32 mipLevel = 0;
        u32 arrayLayer = 0;

        friend bool operator==(const Attachment&, const Attachment&) = default;
    };

    std::array<Attachment, kMaxColorAttachments> color{};
    /// Null texture for no depth-stencil attachment.
    Attachment depthStencil{};

    [[nodiscard]] bool uses(TextureHandle texture) const noexcept {
        return depthStencil.texture == texture ||
               std::ranges::any_of(
                   color, [&](const Attachment& attachment) { return attachment.texture == texture; });
    }

    friend bool operator==(const FramebufferKey&, const FramebufferKey&) = default;
};

class GlDevice final : public Device {
public:
    /// The BackendFactory::create of the OpenGL backend.
    [[nodiscard]] static Result<std::unique_ptr<Device>> create(const DeviceDesc& desc,
                                                                platform::Window* window);

    explicit GlDevice(platform::OpenGlContext& context);
    /// Deletes the device's GL objects; the window's context must still exist.
    ~GlDevice() override;

    GlDevice(const GlDevice&) = delete;
    GlDevice& operator=(const GlDevice&) = delete;
    GlDevice(GlDevice&&) = delete;
    GlDevice& operator=(GlDevice&&) = delete;

    [[nodiscard]] Backend backend() const noexcept override { return Backend::OpenGL; }
    [[nodiscard]] const DeviceLimits& limits() const noexcept override { return m_limits; }
    [[nodiscard]] const DeviceInfo& info() const noexcept override { return m_info; }

    [[nodiscard]] Result<BufferHandle> createBuffer(const BufferDesc& desc) override;
    [[nodiscard]] Result<TextureHandle> createTexture(const TextureDesc& desc) override;
    [[nodiscard]] Result<SamplerHandle> createSampler(const SamplerDesc& desc) override;
    [[nodiscard]] Result<ShaderModuleHandle> createShaderModule(const ShaderModuleDesc& desc) override;
    /// Bind group layouts, pipeline layouts and bind groups keep their descriptors; GL has no such objects.
    /// Layouts with storage buffers are Unsupported (#190).
    [[nodiscard]] Result<BindGroupLayoutHandle>
    createBindGroupLayout(const BindGroupLayoutDesc& desc) override;
    [[nodiscard]] Result<PipelineLayoutHandle> createPipelineLayout(const PipelineLayoutDesc& desc) override;
    [[nodiscard]] Result<BindGroupHandle> createBindGroup(const BindGroupDesc& desc) override;
    [[nodiscard]] Result<GraphicsPipelineHandle>
    createGraphicsPipeline(const GraphicsPipelineDesc& desc) override;
    /// Links a program of its own from the compute shader.
    [[nodiscard]] Result<ComputePipelineHandle>
    createComputePipeline(const ComputePipelineDesc& desc) override;

    void destroy(BufferHandle handle) override;
    void destroy(TextureHandle handle) override;
    void destroy(SamplerHandle handle) override;
    void destroy(ShaderModuleHandle handle) override;
    void destroy(BindGroupLayoutHandle handle) override;
    void destroy(PipelineLayoutHandle handle) override;
    void destroy(BindGroupHandle handle) override;
    void destroy(GraphicsPipelineHandle handle) override;
    void destroy(ComputePipelineHandle handle) override;

    void writeBuffer(BufferHandle buffer, u64 offset, std::span<const std::byte> data) override;
    void writeTexture(TextureHandle texture, const TextureRegion& region, std::span<const std::byte> data,
                      u32 bytesPerRow = 0) override;
    void generateMipmaps(TextureHandle texture) override;
    [[nodiscard]] std::span<std::byte> map(BufferHandle buffer) override;

    /// Waits on the fence of the frame that last used the slot (glClientWaitSync) before reusing its command
    /// lists.
    void beginFrame() override;
    /// Places the slot's fence (glFenceSync) after the frame's commands.
    void endFrame() override;
    [[nodiscard]] u32 frameSlot() const noexcept override {
        return static_cast<u32>(m_frame % kMaxFramesInFlight);
    }

    [[nodiscard]] CommandList& acquireCommandList() override;
    void submit(CommandList& commands) override;

    [[nodiscard]] Swapchain* swapchain() noexcept override;

    /// glFinish(); the fences of every slot are signaled then and are deleted.
    void waitIdle() override;

    [[nodiscard]] u64 frameNumber() const noexcept override { return m_frame; }
    /// Debug groups timed with GL_TIMESTAMP queries (glQueryCounter), read when the frame's slot is reused.
    [[nodiscard]] bool isGpuTimingSupported() const noexcept override;
    void setGpuTiming(bool enabled) override { m_gpuTiming = enabled; }
    [[nodiscard]] bool isGpuTiming() const noexcept override { return m_gpuTiming; }
    void readGpuTimings(GpuTimingVisitor visit, void* context) override { m_gpuResults.read(visit, context); }

    // For the swapchain and tests within the backend.

    [[nodiscard]] const GladGLContext& gl() const noexcept { return m_gl; }
    /// Creates a 2D texture with one mip level, named `debugName` for graphics debuggers and validation.
    [[nodiscard]] TextureHandle createTexture2D(Format format, UVec2 size, TextureUsage usage,
                                                std::string_view debugName);
    /// Deletes a texture and the framebuffers that use it.
    void releaseTexture(TextureHandle handle);
    /// The texture behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const GlTexture* texture(TextureHandle handle) const noexcept {
        return m_textures.tryGet(handle);
    }
    /// The sampler behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const GlSampler* sampler(SamplerHandle handle) const noexcept {
        return m_samplers.tryGet(handle);
    }
    /// The shader module behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const GlShaderModule* shaderModule(ShaderModuleHandle handle) const noexcept {
        return m_shaderModules.tryGet(handle);
    }
    /// The pipeline behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const GlPipeline* pipeline(GraphicsPipelineHandle handle) const noexcept {
        return m_pipelines.tryGet(handle);
    }
    /// The compute pipeline behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const GlComputePipeline* computePipeline(ComputePipelineHandle handle) const noexcept {
        return m_computePipelines.tryGet(handle);
    }
    /// The buffer behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const GlBuffer* buffer(BufferHandle handle) const noexcept {
        return m_buffers.tryGet(handle);
    }
    /// The bind group layout behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const backend::StoredBindGroupLayout*
    bindGroupLayout(BindGroupLayoutHandle handle) const noexcept {
        return m_bindGroupLayouts.tryGet(handle);
    }
    /// The pipeline layout behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const backend::StoredPipelineLayout*
    pipelineLayout(PipelineLayoutHandle handle) const noexcept {
        return m_pipelineLayouts.tryGet(handle);
    }
    /// The bind group behind `handle`, or nullptr if the handle is not live.
    [[nodiscard]] const backend::StoredBindGroup* bindGroup(BindGroupHandle handle) const noexcept {
        return m_bindGroups.tryGet(handle);
    }
    /// The framebuffer object with `texture` as its only color attachment.
    [[nodiscard]] GLuint colorFramebuffer(TextureHandle texture);

private:
    struct CachedFramebuffer {
        FramebufferKey key;
        GLuint name = 0;
    };
    // A linked program and the number of pipelines that use it.
    struct CachedProgram {
        ShaderModuleHandle vertexShader{};
        ShaderModuleHandle fragmentShader{};
        GLuint program = 0;
        u32 users = 0;
        // The location of SPIRV-Cross's `SPIRV_Cross_BaseInstance` uniform, which stands in for
        // gl_BaseInstanceARB without GL_ARB_shader_draw_parameters (#185); -1 where the program has none.
        GLint baseInstanceLocation = -1;
        // The value it was last set to; a program's uniforms start at 0.
        u32 baseInstance = 0;
    };

    // Loads GL, checks the version and limits, and sets up debug output, conventions and the swapchain.
    [[nodiscard]] Result<void> initialize(const DeviceDesc& desc, platform::Window& window);
    [[nodiscard]] Result<void> queryLimits();
    [[nodiscard]] i32 getInteger(GLenum name) const;
    void requireContextThread() const;
    // Waits until the GPU has finished the frame that placed the slot's fence, then deletes the fence.
    void waitForFrameSlot(u32 slot);

    [[nodiscard]] GLuint framebuffer(const FramebufferKey& key);
    // The program of a shader pair, linked on first use; the caller becomes one of its users.
    [[nodiscard]] Result<GLuint> acquireProgram(const GraphicsPipelineDesc& desc,
                                                const GlShaderModule& vertex, const GlShaderModule* fragment);
    // Links `shaders` into a program labeled `label`; `pipeline` names the kind and the pipeline for errors,
    // e.g. "Graphics pipeline 'Sprites'".
    [[nodiscard]] Result<GLuint> linkProgram(std::span<const GlShaderModule* const> shaders,
                                             std::string_view pipeline, std::string_view label);
    void releaseProgram(GLuint program);
    // Before a draw: gives the bound pipeline's program the draw's first instance where it emulates
    // gl_BaseInstanceARB with a uniform.
    void applyBaseInstance(u32 firstInstance);
    // Before a draw or dispatch: uploads the push constants to the next slot of the ring buffer and binds it
    // at kPushConstantBinding, if they changed or the bound pipeline reads another size.
    void flushPushConstants();
    // Replays the commands of a list (docs/architecture/rhi.md#opengl-backend-mapping).
    void replay(const CommandList& commands);
    void copyBuffer(const BufferCopy& copy);
    void copyBufferToTexture(const BufferTextureCopy& copy);
    void copyTextureToBuffer(const BufferTextureCopy& copy);
    // Creates the GL texture of a validated descriptor whose mip count is resolved.
    [[nodiscard]] Result<TextureHandle> allocateTexture(const TextureDesc& desc);
    // Uploads texels from client memory (`pixels`) or, with a pixel unpack buffer bound, from that buffer at
    // the offset `pixels` holds.
    void uploadTexels(const GlTexture& texture, const TextureRegion& region, u32 bytesPerRow,
                      const void* pixels);
    // Attaches `attachment` of `key` to the framebuffer `name` at `point`; a layer of an array texture alone.
    void attach(GLuint name, GLenum point, const FramebufferKey::Attachment& attachment);
    void bindPipeline(GraphicsPipelineHandle handle);
    void bindPipeline(ComputePipelineHandle handle);
    // Binds the group's buffers, and its textures with their samplers, at flatBinding(set, binding), with
    // the dynamic offsets applied.
    void applyBindGroup(u32 set, BindGroupHandle handle, std::span<const u32> dynamicOffsets);
    void bindVertexBuffers(u32 firstSlot, std::span<const VertexBufferBinding> bindings);
    void bindIndexBuffer(const backend::BindIndexBufferCommand& bind);
    // Applies the pass's buffer bindings to the bound pipeline's vertex array if they or the vertex array
    // changed since the last draw. False if there is no pipeline to draw with.
    [[nodiscard]] bool flushVertexInput();
    void draw(const DrawArgs& args);
    void drawIndexed(const DrawIndexedArgs& args);
    // Indirect draws read their arguments from a buffer bound at GL_DRAW_INDIRECT_BUFFER.
    void drawIndirect(const IndirectArgs& args, bool indexed);
    // Before an indirect draw or dispatch: binds the argument buffer at `target`. False if it is not alive.
    [[nodiscard]] bool bindIndirectBuffer(GLenum target, BufferHandle handle);
    // A dispatch with the bound compute pipeline, then the barrier its storage writes need.
    void dispatch(const DispatchArgs& args);
    void dispatchIndirect(const IndirectArgs& args);
    void afterDispatch();
    void beginRenderPass(const RenderPassDesc& pass);
    void endRenderPass();

    platform::OpenGlContext& m_context;
    GladGLContext m_gl{};
    // Tracy GPU zones per debug group; empty calls without TESERRA_ENABLE_PROFILING. After m_gl, so it is
    // destroyed first.
    std::unique_ptr<GpuProfiler> m_gpuProfiler;
    // GPU timings (#371): per frame slot, the groups timed in the frame that used it and two queries per
    // group (begin at 2i, end at 2i + 1), created on first use; finished results until readGpuTimings().
    struct TimedFrame {
        backend::GpuTimingFrame groups;
        std::vector<GLuint> queries;
        bool timed = false;
    };
    bool m_gpuTiming = false;
    std::array<TimedFrame, kMaxFramesInFlight> m_timedFrames;
    backend::GpuTimingResults m_gpuResults;
    // Reads the slot's finished timings into m_gpuResults and prepares it for the frame starting now.
    void collectGpuTimings(u32 slot);
    void beginTimedGroup(std::string_view label);
    void endTimedGroup();
    DeviceLimits m_limits{};
    DeviceInfo m_info{};
    // The driver's storage buffer binding points and the storage blocks a vertex shader may read. GL 4.5
    // guarantees only 8 and 0, so layouts that need more are refused instead of the device.
    u32 m_storageBufferBindings = 0;
    u32 m_vertexStorageBlocks = 0;
    bool m_validate = false;
    std::thread::id m_thread;

    HandlePool<GlBuffer, BufferTag> m_buffers;
    HandlePool<GlShaderModule, ShaderModuleTag> m_shaderModules;
    HandlePool<backend::StoredBindGroupLayout, BindGroupLayoutTag> m_bindGroupLayouts;
    HandlePool<backend::StoredPipelineLayout, PipelineLayoutTag> m_pipelineLayouts;
    HandlePool<backend::StoredBindGroup, BindGroupTag> m_bindGroups;
    HandlePool<GlPipeline, GraphicsPipelineTag> m_pipelines;
    HandlePool<GlComputePipeline, ComputePipelineTag> m_computePipelines;
    std::vector<CachedProgram> m_programs;
    GlStateCache m_stateCache{m_gl};
    HandlePool<GlTexture, TextureTag> m_textures;
    HandlePool<GlSampler, SamplerTag> m_samplers;
    std::vector<CachedFramebuffer> m_framebuffers;
    std::unique_ptr<GlSwapchain> m_swapchain;

    // Replay state: the open render pass's framebuffer and its attachments that are discarded at its end.
    GLuint m_passFramebuffer = 0;
    // Room for every color attachment, depth and stencil.
    std::array<GLenum, kMaxColorAttachments + 2> m_passDiscards{};
    u32 m_passDiscardCount = 0;
    // The pass's bindings. Vertex and index buffers are vertex array state in GL, and each pipeline has its
    // own vertex array, so they are applied to the bound pipeline's vertex array at the next draw.
    struct BoundBuffer {
        GLuint name = 0;
        u64 offset = 0;
    };
    const GlPipeline* m_passPipeline = nullptr;
    const GlComputePipeline* m_passComputePipeline = nullptr;
    // The layout of the pipeline bound last, graphics or compute, for push constants.
    const backend::StoredPipelineLayout* m_passLayout = nullptr;
    std::array<BoundBuffer, kMaxVertexBuffers> m_passVertexBuffers{};
    BoundBuffer m_passIndexBuffer{};
    IndexType m_passIndexType = IndexType::Uint16;
    bool m_vertexInputDirty = true;
    GLuint m_flushedVertexArray = 0;
    // Push constants (docs/architecture/rhi.md#opengl-backend-mapping): the values the commands wrote, and
    // the uniform buffer whose slots they are uploaded to, one aligned slot per change, wrapping around.
    std::array<std::byte, kMaxPushConstantSize> m_pushConstants{};
    bool m_pushConstantsDirty = false;
    GLuint m_pushConstantBuffer = 0;
    u64 m_pushConstantCursor = 0;
    u64 m_pushConstantBoundSize = 0; // of the range bound at kPushConstantBinding; 0 before the first

    u64 m_frame = 0;
    bool m_inFrame = false;
    // The fence of each slot's last frame; null once waited for, or before the slot's first frame.
    std::array<GLsync, kMaxFramesInFlight> m_fences{};
    // Command lists of each frame slot; a deque keeps handed-out references valid when it grows.
    std::array<std::deque<CommandList>, kMaxFramesInFlight> m_commandLists;
    usize m_commandListsInUse = 0; // of the current frame slot
};

} // namespace teserra::rhi::opengl
