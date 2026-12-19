#include "gl_device.hpp"

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/platform/opengl_context.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/rhi/backend/validation.hpp>
#include <teserra/rhi/shader_blob.hpp>

#include "gl_debug.hpp"
#include "gl_format.hpp"
#include "gl_swapchain.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

// <windows.h>, if a header above includes it, defines MemoryBarrier as a macro, which would rename the glad
// member that replay calls.
#ifdef MemoryBarrier
#undef MemoryBarrier
#endif

namespace teserra::rhi::opengl {

using namespace teserra::rhi::backend;

namespace {

// Bytes of the push-constant ring buffer: 256 changes of the largest range at the largest offset alignment.
constexpr u64 kPushConstantRingSize = u64{64} * 1024;

GLADapiproc loadFunction(void* context, const char* name) {
    return static_cast<platform::OpenGlContext*>(context)->getProcAddress(name);
}

// The device's objects for validateCommands().
class GlLookup final : public ResourceLookup {
public:
    explicit GlLookup(const GlDevice& device)
        : m_device(device) {}

    [[nodiscard]] std::optional<BufferDesc> buffer(BufferHandle handle) const override {
        const GlBuffer* buffer = m_device.buffer(handle);
        return buffer != nullptr ? std::optional(buffer->desc()) : std::nullopt;
    }
    [[nodiscard]] std::optional<TextureDesc> texture(TextureHandle handle) const override {
        const GlTexture* texture = m_device.texture(handle);
        return texture != nullptr ? std::optional(texture->desc()) : std::nullopt;
    }
    [[nodiscard]] std::optional<SamplerDesc> sampler(SamplerHandle handle) const override {
        const GlSampler* sampler = m_device.sampler(handle);
        return sampler != nullptr ? std::optional(sampler->desc()) : std::nullopt;
    }
    [[nodiscard]] std::optional<ShaderModuleInfo> shaderModule(ShaderModuleHandle handle) const override {
        const GlShaderModule* shader = m_device.shaderModule(handle);
        if (shader == nullptr) {
            return std::nullopt;
        }
        return ShaderModuleInfo{
            .stage = shader->stage, .reflection = &shader->reflection, .debugName = shader->debugName};
    }
    [[nodiscard]] std::optional<BindGroupLayoutDesc>
    bindGroupLayout(BindGroupLayoutHandle handle) const override {
        const StoredBindGroupLayout* layout = m_device.bindGroupLayout(handle);
        return layout != nullptr ? std::optional(layout->desc()) : std::nullopt;
    }
    [[nodiscard]] std::optional<PipelineLayoutInfo>
    pipelineLayout(PipelineLayoutHandle handle) const override {
        const StoredPipelineLayout* layout = m_device.pipelineLayout(handle);
        return layout != nullptr ? std::optional(layout->info()) : std::nullopt;
    }
    [[nodiscard]] std::optional<BindGroupInfo> bindGroup(BindGroupHandle handle) const override {
        const StoredBindGroup* group = m_device.bindGroup(handle);
        return group != nullptr ? std::optional(group->info()) : std::nullopt;
    }
    [[nodiscard]] std::optional<GraphicsPipelineDesc>
    graphicsPipeline(GraphicsPipelineHandle handle) const override {
        const GlPipeline* pipeline = m_device.pipeline(handle);
        return pipeline != nullptr ? std::optional(pipeline->desc()) : std::nullopt;
    }
    [[nodiscard]] std::optional<PipelineLayoutInfo>
    graphicsPipelineLayout(GraphicsPipelineHandle handle) const override {
        const GlPipeline* pipeline = m_device.pipeline(handle);
        return pipeline != nullptr ? std::optional(pipeline->layout.info()) : std::nullopt;
    }
    [[nodiscard]] std::optional<ComputePipelineDesc>
    computePipeline(ComputePipelineHandle handle) const override {
        const GlComputePipeline* pipeline = m_device.computePipeline(handle);
        return pipeline != nullptr ? std::optional(pipeline->desc()) : std::nullopt;
    }
    [[nodiscard]] std::optional<PipelineLayoutInfo>
    computePipelineLayout(ComputePipelineHandle handle) const override {
        const GlComputePipeline* pipeline = m_device.computePipeline(handle);
        return pipeline != nullptr ? std::optional(pipeline->layout.info()) : std::nullopt;
    }

private:
    const GlDevice& m_device;
};

// The info log of a shader or program, without trailing line breaks.
std::string infoLog(GLuint object, PFNGLGETSHADERIVPROC getParameter, PFNGLGETSHADERINFOLOGPROC getLog) {
    GLint length = 0;
    getParameter(object, GL_INFO_LOG_LENGTH, &length);
    std::string log(static_cast<usize>(std::max(length, 1)), '\0');
    GLsizei written = 0;
    getLog(object, static_cast<GLsizei>(log.size()), &written, log.data());
    log.resize(static_cast<usize>(written));
    while (!log.empty() && (log.back() == '\n' || log.back() == '\r')) {
        log.pop_back();
    }
    return log;
}

std::string_view stageName(ShaderStage stage) noexcept {
    switch (stage) {
        case ShaderStage::Vertex:
            return "vertex";
        case ShaderStage::Fragment:
            return "fragment";
        case ShaderStage::Compute:
            return "compute";
        default:
            return "multi-stage";
    }
}

// The GL shader type of a single stage.
GLenum glShaderType(ShaderStage stage) noexcept {
    switch (stage) {
        case ShaderStage::Fragment:
            return GL_FRAGMENT_SHADER;
        case ShaderStage::Compute:
            return GL_COMPUTE_SHADER;
        default:
            return GL_VERTEX_SHADER;
    }
}

// Every kind of read that may follow a dispatch's storage writes: glMemoryBarrier orders the writes before
// the reads that its bits name (docs/architecture/rhi.md#synchronization).
constexpr GLbitfield kStorageWriteBarrier =
    GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT | GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT |
    GL_ELEMENT_ARRAY_BARRIER_BIT | GL_UNIFORM_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT |
    GL_PIXEL_BUFFER_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT | GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT;

// GL_TEXTURE_MIN_FILTER, which holds the filtering between mip levels too.
GLenum glMinFilter(Filter filter, MipmapMode mipmapMode) noexcept {
    if (filter == Filter::Nearest) {
        return mipmapMode == MipmapMode::Nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_LINEAR;
    }
    return mipmapMode == MipmapMode::Nearest ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR;
}

GLenum glFilter(Filter filter) noexcept {
    return filter == Filter::Nearest ? GL_NEAREST : GL_LINEAR;
}

GLenum glAddressMode(AddressMode mode) noexcept {
    switch (mode) {
        case AddressMode::Repeat:
            return GL_REPEAT;
        case AddressMode::MirroredRepeat:
            return GL_MIRRORED_REPEAT;
        case AddressMode::ClampToEdge:
            return GL_CLAMP_TO_EDGE;
    }
    return GL_CLAMP_TO_EDGE;
}

std::string_view glString(const GladGLContext& gl, GLenum name) {
    const GLubyte* value = gl.GetString(name);
    return value != nullptr ? std::string_view(reinterpret_cast<const char*>(value))
                            : std::string_view("unknown");
}

} // namespace

Result<std::unique_ptr<Device>> GlDevice::create(const DeviceDesc& desc, platform::Window* window) {
    if (window == nullptr) {
        return fail(ErrorCode::Unsupported, Module::Rhi, "The OpenGL backend needs a window");
    }
    platform::OpenGlContext* context = window->openGlContext();
    if (context == nullptr) {
        return fail(ErrorCode::Unsupported, Module::Rhi,
                    "The OpenGL backend needs a window created with GraphicsApi::OpenGL");
    }

    auto device = std::make_unique<GlDevice>(*context);
    TESERRA_TRY(device->initialize(desc, *window));
    return device;
}

GlDevice::GlDevice(platform::OpenGlContext& context)
    : m_context(context), m_thread(std::this_thread::get_id()) {
}

GlDevice::~GlDevice() {
    if (m_gl.DeleteFramebuffers == nullptr) {
        return; // initialization failed before any object was created
    }
    requireContextThread();
    m_context.makeCurrent();
    m_swapchain.reset();
    for (const TimedFrame& timed : m_timedFrames) {
        if (!timed.queries.empty()) {
            m_gl.DeleteQueries(static_cast<GLsizei>(timed.queries.size()), timed.queries.data());
        }
    }
    for (const GLsync fence : m_fences) {
        if (fence != nullptr) {
            m_gl.DeleteSync(fence);
        }
    }
    for (const CachedFramebuffer& framebuffer : m_framebuffers) {
        m_gl.DeleteFramebuffers(1, &framebuffer.name);
    }
    m_textures.forEach(
        [&](TextureHandle /*handle*/, const GlTexture& texture) { m_gl.DeleteTextures(1, &texture.name); });
    m_samplers.forEach(
        [&](SamplerHandle /*handle*/, const GlSampler& sampler) { m_gl.DeleteSamplers(1, &sampler.name); });
    m_buffers.forEach(
        [&](BufferHandle /*handle*/, const GlBuffer& buffer) { m_gl.DeleteBuffers(1, &buffer.name); });
    if (m_pushConstantBuffer != 0) {
        m_gl.DeleteBuffers(1, &m_pushConstantBuffer);
    }
    m_pipelines.forEach([&](GraphicsPipelineHandle /*handle*/, const GlPipeline& pipeline) {
        m_gl.DeleteVertexArrays(1, &pipeline.vertexArray);
    });
    for (const CachedProgram& cached : m_programs) {
        m_gl.DeleteProgram(cached.program);
    }
    m_computePipelines.forEach([&](ComputePipelineHandle /*handle*/, const GlComputePipeline& pipeline) {
        m_gl.DeleteProgram(pipeline.program);
    });
    m_shaderModules.forEach([&](ShaderModuleHandle /*handle*/, const GlShaderModule& shaderModule) {
        m_gl.DeleteShader(shaderModule.shader);
    });
}

Result<void> GlDevice::initialize(const DeviceDesc& desc, platform::Window& window) {
    m_context.makeCurrent();
    const int version = gladLoadGLContextUserPtr(&m_gl, &loadFunction, &m_context);
    if (version == 0) {
        return fail(ErrorCode::DeviceFailure, Module::Rhi, "Could not load the OpenGL functions");
    }
    const int major = GLAD_VERSION_MAJOR(version);
    const int minor = GLAD_VERSION_MINOR(version);
    if (major < 4 || (major == 4 && minor < 5)) {
        return fail(ErrorCode::Unsupported, Module::Rhi,
                    "OpenGL 4.5 is required, but the context provides {}.{} ({})", major, minor,
                    glString(m_gl, GL_RENDERER));
    }
    TESERRA_TRY(queryLimits());
    m_validate = desc.enableValidation;

    if (desc.enableBackendDebug) {
        // Synchronous output logs a message while the call that caused it is still on the stack.
        m_gl.Enable(GL_DEBUG_OUTPUT);
        m_gl.Enable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        m_gl.DebugMessageCallback(&logDebugMessage, nullptr);
        // Drivers echo every debug group the command lists push and pop; those are markers, not messages.
        for (const GLenum type : std::array<GLenum, 2>{GL_DEBUG_TYPE_PUSH_GROUP, GL_DEBUG_TYPE_POP_GROUP}) {
            m_gl.DebugMessageControl(GL_DONT_CARE, type, GL_DONT_CARE, 0, nullptr, GL_FALSE);
        }
    }
    // The RHI's clip-space and framebuffer conventions (ADR-0024): depth [0, 1], row 0 at the top.
    m_gl.ClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
    // Shaders and clear colors work in linear values; writes to sRGB textures encode them.
    m_gl.Enable(GL_FRAMEBUFFER_SRGB);
    // From here on, the cache knows every piece of pipeline state.
    m_stateCache.reset();

    m_swapchain = std::make_unique<GlSwapchain>(*this, m_context, desc.swapchain, window.framebufferSize());
    m_gpuProfiler = std::make_unique<GpuProfiler>(m_gl);

    m_info = {.name = std::string(glString(m_gl, GL_RENDERER)),
              .vendor = std::string(glString(m_gl, GL_VENDOR)),
              .driver = "OpenGL " + std::string(glString(m_gl, GL_VERSION))};
    TESERRA_LOG_INFO(LogCategory::Rhi, "OpenGL device: {} ({}), OpenGL {}", glString(m_gl, GL_RENDERER),
                     glString(m_gl, GL_VENDOR), glString(m_gl, GL_VERSION));
    return {};
}

Result<void> GlDevice::queryLimits() {
    struct Minimum {
        GLenum name;
        std::string_view text;
        i32 minimum;
    };
    // The flat binding scheme (setIndex * 8 + binding) needs 32 of each (docs/architecture/rhi.md), push
    // constants one more uniform buffer binding, and a device never reports less than the DeviceLimits
    // defaults.
    const DeviceLimits guaranteed{};
    const std::array minimums{
        Minimum{GL_MAX_UNIFORM_BUFFER_BINDINGS, "GL_MAX_UNIFORM_BUFFER_BINDINGS",
                static_cast<i32>(kPushConstantBinding + 1)},
        Minimum{GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, "GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS", 32},
        Minimum{GL_MAX_TEXTURE_SIZE, "GL_MAX_TEXTURE_SIZE",
                static_cast<i32>(guaranteed.maxTextureDimension2D)},
        Minimum{GL_MAX_ARRAY_TEXTURE_LAYERS, "GL_MAX_ARRAY_TEXTURE_LAYERS",
                static_cast<i32>(guaranteed.maxTextureArrayLayers)},
        Minimum{GL_MAX_UNIFORM_BLOCK_SIZE, "GL_MAX_UNIFORM_BLOCK_SIZE",
                static_cast<i32>(guaranteed.maxUniformBufferRange)},
        Minimum{GL_MAX_SHADER_STORAGE_BLOCK_SIZE, "GL_MAX_SHADER_STORAGE_BLOCK_SIZE",
                static_cast<i32>(guaranteed.maxStorageBufferRange)},
        Minimum{GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, "GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS",
                static_cast<i32>(guaranteed.maxComputeInvocationsPerWorkgroup)},
    };
    for (const Minimum& minimum : minimums) {
        const i32 value = getInteger(minimum.name);
        if (value < minimum.minimum) {
            return fail(ErrorCode::Unsupported, Module::Rhi,
                        "{} is {}, but the OpenGL backend needs at least {}", minimum.text, value,
                        minimum.minimum);
        }
    }
    // Per dimension (ADR-0043); a dispatch's workgroup count is checked against the smallest.
    m_limits.maxComputeWorkgroupsPerDimension = ~0U;
    for (u32 axis = 0; axis < 3; ++axis) {
        GLint size = 0;
        GLint count = 0;
        m_gl.GetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, axis, &size);
        m_gl.GetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, axis, &count);
        if (size < static_cast<i32>(guaranteed.maxComputeWorkgroupSize[axis]) ||
            count < static_cast<i32>(guaranteed.maxComputeWorkgroupsPerDimension)) {
            return fail(ErrorCode::Unsupported, Module::Rhi,
                        "GL_MAX_COMPUTE_WORK_GROUP_SIZE and _COUNT are {} and {} on axis {}, but the OpenGL "
                        "backend needs at least {} and {}",
                        size, count, axis, guaranteed.maxComputeWorkgroupSize[axis],
                        guaranteed.maxComputeWorkgroupsPerDimension);
        }
        m_limits.maxComputeWorkgroupSize[axis] = static_cast<u32>(size);
        m_limits.maxComputeWorkgroupsPerDimension =
            std::min(m_limits.maxComputeWorkgroupsPerDimension, static_cast<u32>(count));
    }
    struct Maximum {
        GLenum name;
        std::string_view text;
        u32 maximum;
        u32* limit;
    };
    const std::array alignments{
        Maximum{GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, "GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT",
                guaranteed.uniformBufferOffsetAlignment, &m_limits.uniformBufferOffsetAlignment},
        Maximum{GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, "GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT",
                guaranteed.storageBufferOffsetAlignment, &m_limits.storageBufferOffsetAlignment},
    };
    for (const Maximum& alignment : alignments) {
        const i32 value = getInteger(alignment.name);
        if (value <= 0 || value > static_cast<i32>(alignment.maximum)) {
            return fail(ErrorCode::Unsupported, Module::Rhi,
                        "{} is {}, but the OpenGL backend needs at most {}", alignment.text, value,
                        alignment.maximum);
        }
        *alignment.limit = static_cast<u32>(value);
    }

    m_limits.maxTextureDimension2D = static_cast<u32>(getInteger(GL_MAX_TEXTURE_SIZE));
    m_limits.maxTextureArrayLayers = static_cast<u32>(getInteger(GL_MAX_ARRAY_TEXTURE_LAYERS));
    m_limits.maxUniformBufferRange = static_cast<u32>(getInteger(GL_MAX_UNIFORM_BLOCK_SIZE));
    m_limits.maxStorageBufferRange = static_cast<u32>(getInteger(GL_MAX_SHADER_STORAGE_BLOCK_SIZE));
    m_limits.maxComputeInvocationsPerWorkgroup =
        static_cast<u32>(getInteger(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS));
    m_storageBufferBindings =
        static_cast<u32>(std::max(getInteger(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS), 0));
    m_vertexStorageBlocks = static_cast<u32>(std::max(getInteger(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS), 0));
    m_limits.maxSamplerAnisotropy = 1.0F;
    if (m_gl.EXT_texture_filter_anisotropic != 0) {
        GLfloat anisotropy = 1.0F;
        m_gl.GetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &anisotropy);
        m_limits.maxSamplerAnisotropy = anisotropy >= 1.0F ? anisotropy : 1.0F;
    }
    return {};
}

i32 GlDevice::getInteger(GLenum name) const {
    GLint value = 0;
    m_gl.GetIntegerv(name, &value);
    return value;
}

// ---------------------------------------------------------------------------------------------------------
// Buffers: immutable storage, persistently mapped when the CPU accesses them.

Result<BufferHandle> GlDevice::createBuffer(const BufferDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateBufferDesc(desc);
    }
    // Coherent mappings make CPU writes visible to later GPU commands, and GPU writes visible to the CPU
    // once the commands have completed, without barriers.
    GLbitfield access = 0;
    GLbitfield storage = 0;
    switch (desc.memory) {
        case MemoryLocation::GpuOnly:
            storage = GL_DYNAMIC_STORAGE_BIT; // for writeBuffer()
            break;
        case MemoryLocation::Upload:
            access = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            storage = access;
            break;
        case MemoryLocation::Readback:
            access = GL_MAP_READ_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            storage = access | GL_CLIENT_STORAGE_BIT; // cached memory for the CPU to read
            break;
    }

    GLuint name = 0;
    m_gl.CreateBuffers(1, &name);
    m_gl.NamedBufferStorage(name, static_cast<GLsizeiptr>(desc.sizeInBytes), nullptr, storage);
    if (m_gl.GetError() == GL_OUT_OF_MEMORY) {
        m_gl.DeleteBuffers(1, &name);
        return fail(ErrorCode::OutOfMemory, Module::Rhi, "Out of GPU memory for buffer '{}' ({} bytes)",
                    desc.debugName, desc.sizeInBytes);
    }
    void* mapped = nullptr;
    if (access != 0) {
        mapped = m_gl.MapNamedBufferRange(name, 0, static_cast<GLsizeiptr>(desc.sizeInBytes), access);
        if (mapped == nullptr) {
            m_gl.DeleteBuffers(1, &name);
            return fail(ErrorCode::DeviceFailure, Module::Rhi, "Could not map buffer '{}' ({} bytes)",
                        desc.debugName, desc.sizeInBytes);
        }
    }
    if (!desc.debugName.empty()) {
        m_gl.ObjectLabel(GL_BUFFER, name, static_cast<GLsizei>(desc.debugName.size()), desc.debugName.data());
    }
    return m_buffers.create(GlBuffer{
        .name = name,
        .size = desc.sizeInBytes,
        .usage = desc.usage,
        .memory = desc.memory,
        .mapped = static_cast<std::byte*>(mapped),
        .debugName = std::string(desc.debugName),
    });
}

void GlDevice::destroy(BufferHandle handle) {
    if (handle.isNull()) {
        return;
    }
    requireContextThread();
    const GlBuffer* buffer = m_buffers.tryGet(handle);
    TESERRA_ASSERT(buffer != nullptr, "Destroying buffer {}, which is not alive", handle);
    if (buffer == nullptr) {
        return;
    }
    // Deleting also unmaps; GL keeps the storage until the submitted commands that use it have completed.
    m_gl.DeleteBuffers(1, &buffer->name);
    m_buffers.destroy(handle);
}

void GlDevice::writeBuffer(BufferHandle handle, u64 offset, std::span<const std::byte> data) {
    requireContextThread();
    const GlBuffer* buffer = m_buffers.tryGet(handle);
    TESERRA_ASSERT(buffer != nullptr, "writeBuffer to buffer {}, which is not alive", handle);
    if (buffer == nullptr) {
        return;
    }
    if (m_validate) {
        validateWriteBuffer(buffer->desc(), offset, data.size());
    }
    if (!data.empty()) {
        // GL orders it after the commands already replayed and before later ones.
        m_gl.NamedBufferSubData(buffer->name, static_cast<GLintptr>(offset),
                                static_cast<GLsizeiptr>(data.size()), data.data());
    }
}

std::span<std::byte> GlDevice::map(BufferHandle handle) {
    const GlBuffer* buffer = m_buffers.tryGet(handle);
    TESERRA_ASSERT(buffer != nullptr, "map() of buffer {}, which is not alive", handle);
    if (buffer == nullptr) {
        return {};
    }
    if (m_validate) {
        validateMapBuffer(buffer->desc());
    }
    if (buffer->mapped == nullptr) {
        return {};
    }
    return {buffer->mapped, static_cast<usize>(buffer->size)};
}

// ---------------------------------------------------------------------------------------------------------
// Shader modules: GLSL compiled per stage; pipelines link them into programs (#34).

Result<ShaderModuleHandle> GlDevice::createShaderModule(const ShaderModuleDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateShaderModuleDesc(desc);
    }
    Result<ShaderBlobContents> contents = readShaderModuleBlob(desc);
    if (!contents) {
        return Unexpected(std::move(contents).error());
    }
    // The GLSL for OpenGL in the .tshader blob; it points into desc.blob, which lives for this call.
    const std::string_view source = contents->glsl;
    if (source.empty()) {
        return fail(ErrorCode::Unsupported, Module::Rhi,
                    "Shader module '{}': the blob has no GLSL for OpenGL", desc.debugName);
    }
    if (desc.entryPoint != "main") {
        return fail(ErrorCode::Unsupported, Module::Rhi,
                    "Shader module '{}': GLSL has no entry point '{}'; it must be 'main'", desc.debugName,
                    desc.entryPoint);
    }

    const GLuint shader = m_gl.CreateShader(glShaderType(desc.stage));
    const GLchar* text = source.data();
    const auto length = static_cast<GLint>(source.size());
    m_gl.ShaderSource(shader, 1, &text, &length);
    m_gl.CompileShader(shader);
    GLint compiled = GL_FALSE;
    m_gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_FALSE) {
        const std::string log = infoLog(shader, m_gl.GetShaderiv, m_gl.GetShaderInfoLog);
        m_gl.DeleteShader(shader);
        // A shader is content, not code: report the driver's log, whose line numbers are the source's.
        Unexpected error =
            fail(ErrorCode::CompilationFailed, Module::Rhi, "Shader module '{}' ({}) failed to compile:\n{}",
                 desc.debugName, stageName(desc.stage), log);
        TESERRA_LOG_ERROR(LogCategory::Rhi, "{}", error.value().message);
        return error;
    }
    if (!desc.debugName.empty()) {
        m_gl.ObjectLabel(GL_SHADER, shader, static_cast<GLsizei>(desc.debugName.size()),
                         desc.debugName.data());
    }
    return m_shaderModules.create(GlShaderModule{.shader = shader,
                                                 .stage = desc.stage,
                                                 .reflection = std::move(contents->reflection),
                                                 .debugName = std::string(desc.debugName)});
}

void GlDevice::destroy(ShaderModuleHandle handle) {
    if (handle.isNull()) {
        return;
    }
    requireContextThread();
    const GlShaderModule* shaderModule = m_shaderModules.tryGet(handle);
    TESERRA_ASSERT(shaderModule != nullptr, "Destroying shader module {}, which is not alive", handle);
    if (shaderModule == nullptr) {
        return;
    }
    m_gl.DeleteShader(shaderModule->shader);
    m_shaderModules.destroy(handle);
}

// ---------------------------------------------------------------------------------------------------------
// Bind group layouts, pipeline layouts and bind groups: GL has no such objects, so the device keeps the
// descriptors, and replaying bindGroup binds each buffer, texture and sampler at its flatBinding(set,
// binding).

Result<BindGroupLayoutHandle> GlDevice::createBindGroupLayout(const BindGroupLayoutDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateBindGroupLayoutDesc(desc);
    }
    for (const BindGroupLayoutEntry& entry : desc.entries) {
        if (isStorageBuffer(entry.type) && hasAny(entry.visibility, ShaderStage::Vertex) &&
            m_vertexStorageBlocks == 0) {
            return fail(ErrorCode::Unsupported, Module::Rhi,
                        "Bind group layout '{}': binding {} is a storage buffer visible to the vertex stage, "
                        "but GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS is 0",
                        desc.debugName, entry.binding);
        }
    }
    return m_bindGroupLayouts.create(StoredBindGroupLayout::from(desc));
}

Result<PipelineLayoutHandle> GlDevice::createPipelineLayout(const PipelineLayoutDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validatePipelineLayoutDesc(desc, GlLookup(*this));
    }
    std::array<const StoredBindGroupLayout*, kMaxBindGroups> layouts{};
    for (usize set = 0; set < desc.groups.size() && set < kMaxBindGroups; ++set) {
        layouts[set] = m_bindGroupLayouts.tryGet(desc.groups[set]);
        if (layouts[set] == nullptr) {
            continue;
        }
        // A storage binding's GL index depends on its set, so only the pipeline layout can check it.
        for (const BindGroupLayoutEntry& entry : layouts[set]->entries) {
            const u32 index = flatBinding(static_cast<u32>(set), entry.binding);
            if (isStorageBuffer(entry.type) && index >= m_storageBufferBindings) {
                return fail(ErrorCode::Unsupported, Module::Rhi,
                            "Pipeline layout '{}': the storage buffer at set {}, binding {} needs GL binding "
                            "{}, but GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS is {}",
                            desc.debugName, set, entry.binding, index, m_storageBufferBindings);
            }
        }
    }
    return m_pipelineLayouts.create(StoredPipelineLayout::from(desc, layouts));
}

Result<BindGroupHandle> GlDevice::createBindGroup(const BindGroupDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateBindGroupDesc(desc, GlLookup(*this), m_limits);
    }
    return m_bindGroups.create(StoredBindGroup::from(desc, m_bindGroupLayouts.tryGet(desc.layout)));
}

void GlDevice::destroy(BindGroupLayoutHandle handle) {
    if (!handle.isNull()) {
        TESERRA_ASSERT(m_bindGroupLayouts.contains(handle),
                       "Destroying bind group layout {}, which is not alive", handle);
        m_bindGroupLayouts.destroy(handle);
    }
}

void GlDevice::destroy(PipelineLayoutHandle handle) {
    if (!handle.isNull()) {
        TESERRA_ASSERT(m_pipelineLayouts.contains(handle),
                       "Destroying pipeline layout {}, which is not alive", handle);
        m_pipelineLayouts.destroy(handle);
    }
}

void GlDevice::destroy(BindGroupHandle handle) {
    if (!handle.isNull()) {
        TESERRA_ASSERT(m_bindGroups.contains(handle), "Destroying bind group {}, which is not alive", handle);
        m_bindGroups.destroy(handle);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Graphics pipelines: a shared program, a vertex array per pipeline and captured fixed-function state.

Result<GraphicsPipelineHandle> GlDevice::createGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateGraphicsPipelineDesc(desc);
        validateGraphicsPipelineResources(desc, GlLookup(*this));
    }
    const GlShaderModule* vertex = m_shaderModules.tryGet(desc.vertexShader);
    const GlShaderModule* fragment =
        desc.fragmentShader.isNull() ? nullptr : m_shaderModules.tryGet(desc.fragmentShader);
    const bool vertexValid = vertex != nullptr && vertex->stage == ShaderStage::Vertex;
    const bool fragmentValid =
        desc.fragmentShader.isNull() || (fragment != nullptr && fragment->stage == ShaderStage::Fragment);
    TESERRA_ASSERT(vertexValid, "Graphics pipeline '{}': vertex shader {} is not a live vertex shader",
                   desc.debugName, desc.vertexShader);
    TESERRA_ASSERT(fragmentValid, "Graphics pipeline '{}': fragment shader {} is not a live fragment shader",
                   desc.debugName, desc.fragmentShader);
    if (!vertexValid || !fragmentValid) {
        return fail(ErrorCode::InvalidArgument, Module::Rhi,
                    "Graphics pipeline '{}' needs a live vertex shader and, if any, a live fragment shader",
                    desc.debugName);
    }
    TESERRA_TRY_ASSIGN(const GLuint program, acquireProgram(desc, *vertex, fragment));

    GLuint vertexArray = 0;
    m_gl.CreateVertexArrays(1, &vertexArray);
    for (const VertexAttribute& attribute : desc.vertexAttributes) {
        const GlVertexFormat format = glVertexFormat(attribute.format);
        m_gl.EnableVertexArrayAttrib(vertexArray, attribute.location);
        if (format.integer) {
            m_gl.VertexArrayAttribIFormat(vertexArray, attribute.location, format.components, format.type,
                                          attribute.offset);
        } else {
            m_gl.VertexArrayAttribFormat(vertexArray, attribute.location, format.components, format.type,
                                         format.normalized ? GL_TRUE : GL_FALSE, attribute.offset);
        }
        m_gl.VertexArrayAttribBinding(vertexArray, attribute.location, attribute.bufferIndex);
    }
    const auto cachedProgram = std::ranges::find(m_programs, program, &CachedProgram::program);
    GlPipeline pipeline{
        .program = program,
        .emulatesBaseInstance = cachedProgram != m_programs.end() && cachedProgram->baseInstanceLocation >= 0,
        .vertexArray = vertexArray,
        .state = capturePipelineState(desc),
        .primitiveMode = glPrimitiveMode(desc.topology),
        .stored = desc,
        .layout = {}, // copied from the pipeline layout below
        .debugName = std::string(desc.debugName),
    };
    for (u32 i = 0; i < desc.vertexBuffers.size() && i < kMaxVertexBuffers; ++i) {
        const VertexBufferLayout& layout = desc.vertexBuffers[i];
        m_gl.VertexArrayBindingDivisor(vertexArray, i,
                                       layout.stepRate == VertexStepRate::PerInstance ? 1U : 0U);
        pipeline.vertexBuffers[i] = layout;
        pipeline.vertexBufferCount = i + 1;
    }
    if (!desc.debugName.empty()) {
        m_gl.ObjectLabel(GL_VERTEX_ARRAY, vertexArray, static_cast<GLsizei>(desc.debugName.size()),
                         desc.debugName.data());
    }
    if (desc.raster.depthBias.clamp != 0.0F) {
        TESERRA_LOG_WARN(LogCategory::Rhi,
                         "Graphics pipeline '{}': the depth bias clamp needs OpenGL 4.6 and is ignored",
                         desc.debugName);
    }
    // The views of the caller's descriptor are only valid during this call.
    pipeline.stored.vertexBuffers = {};
    pipeline.stored.vertexAttributes = {};
    pipeline.stored.debugName = {};
    if (const StoredPipelineLayout* layout = m_pipelineLayouts.tryGet(desc.layout)) {
        pipeline.layout = *layout;
    }
    if (m_validate) {
        pipeline.layout.uniformBlocks = uniformBlocksOf(desc, GlLookup(*this));
        pipeline.layout.pushConstantsRead = pushConstantsReadBy(desc, GlLookup(*this));
    }
    return m_pipelines.create(std::move(pipeline));
}

Result<GLuint> GlDevice::acquireProgram(const GraphicsPipelineDesc& desc, const GlShaderModule& vertex,
                                        const GlShaderModule* fragment) {
    const auto cached = std::ranges::find_if(m_programs, [&](const CachedProgram& entry) {
        return entry.vertexShader == desc.vertexShader && entry.fragmentShader == desc.fragmentShader;
    });
    if (cached != m_programs.end()) {
        ++cached->users;
        return cached->program;
    }

    const std::array shaders{&vertex, fragment};
    const std::string label = fragment != nullptr
                                  ? std::format("{} + {}", vertex.debugName, fragment->debugName)
                                  : vertex.debugName;
    TESERRA_TRY_ASSIGN(const GLuint program,
                       linkProgram(std::span(shaders.data(), fragment != nullptr ? 2U : 1U),
                                   std::format("Graphics pipeline '{}'", desc.debugName), label));
    // Active only where SPIRV-Cross's GLSL falls back to it: without GL_ARB_shader_draw_parameters, in a
    // vertex shader that reads gl_InstanceIndex.
    const GLint baseInstanceLocation = m_gl.GetUniformLocation(program, "SPIRV_Cross_BaseInstance");
    m_programs.push_back({.vertexShader = desc.vertexShader,
                          .fragmentShader = desc.fragmentShader,
                          .program = program,
                          .users = 1,
                          .baseInstanceLocation = baseInstanceLocation});
    return program;
}

Result<GLuint> GlDevice::linkProgram(std::span<const GlShaderModule* const> shaders,
                                     std::string_view pipeline, std::string_view label) {
    const GLuint program = m_gl.CreateProgram();
    for (const GlShaderModule* shader : shaders) {
        m_gl.AttachShader(program, shader->shader);
    }
    m_gl.LinkProgram(program);
    // A linked program keeps working without its shaders, which stay independent of pipelines.
    for (const GlShaderModule* shader : shaders) {
        m_gl.DetachShader(program, shader->shader);
    }
    GLint linked = GL_FALSE;
    m_gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked == GL_FALSE) {
        const std::string log = infoLog(program, m_gl.GetProgramiv, m_gl.GetProgramInfoLog);
        m_gl.DeleteProgram(program);
        Unexpected error =
            fail(ErrorCode::CompilationFailed, Module::Rhi, "{} failed to link:\n{}", pipeline, log);
        TESERRA_LOG_ERROR(LogCategory::Rhi, "{}", error.value().message);
        return error;
    }
    if (!label.empty()) {
        m_gl.ObjectLabel(GL_PROGRAM, program, static_cast<GLsizei>(label.size()), label.data());
    }
    return program;
}

void GlDevice::applyBaseInstance(u32 firstInstance) {
    if (!m_passPipeline->emulatesBaseInstance) {
        return;
    }
    const auto cached = std::ranges::find(m_programs, m_passPipeline->program, &CachedProgram::program);
    if (cached == m_programs.end() || cached->baseInstance == firstInstance) {
        return;
    }
    m_gl.ProgramUniform1i(cached->program, cached->baseInstanceLocation, static_cast<GLint>(firstInstance));
    cached->baseInstance = firstInstance;
}

void GlDevice::releaseProgram(GLuint program) {
    const auto cached = std::ranges::find(m_programs, program, &CachedProgram::program);
    TESERRA_ASSERT(cached != m_programs.end(), "Program {} is not in the cache", program);
    if (cached == m_programs.end() || --cached->users > 0) {
        return;
    }
    m_stateCache.unbind(program, 0);
    m_gl.DeleteProgram(program);
    m_programs.erase(cached);
}

void GlDevice::destroy(GraphicsPipelineHandle handle) {
    if (handle.isNull()) {
        return;
    }
    requireContextThread();
    const GlPipeline* pipeline = m_pipelines.tryGet(handle);
    TESERRA_ASSERT(pipeline != nullptr, "Destroying graphics pipeline {}, which is not alive", handle);
    if (pipeline == nullptr) {
        return;
    }
    m_stateCache.unbind(0, pipeline->vertexArray);
    m_gl.DeleteVertexArrays(1, &pipeline->vertexArray);
    releaseProgram(pipeline->program);
    m_pipelines.destroy(handle);
}

// ---------------------------------------------------------------------------------------------------------
// Compute pipelines (ADR-0043): a program of their own each; compute shaders are rarely shared.

Result<ComputePipelineHandle> GlDevice::createComputePipeline(const ComputePipelineDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateComputePipelineDesc(desc, GlLookup(*this));
    }
    const GlShaderModule* shader = m_shaderModules.tryGet(desc.shader);
    const bool shaderValid = shader != nullptr && shader->stage == ShaderStage::Compute;
    TESERRA_ASSERT(shaderValid, "Compute pipeline '{}': shader {} is not a live compute shader",
                   desc.debugName, desc.shader);
    if (!shaderValid) {
        return fail(ErrorCode::InvalidArgument, Module::Rhi,
                    "Compute pipeline '{}' needs a live compute shader", desc.debugName);
    }
    const std::array shaders{shader};
    TESERRA_TRY_ASSIGN(const GLuint program,
                       linkProgram(shaders, std::format("Compute pipeline '{}'", desc.debugName),
                                   desc.debugName.empty() ? shader->debugName : desc.debugName));
    GlComputePipeline pipeline{.program = program,
                               .shader = desc.shader,
                               .layout = {},
                               .layoutHandle = desc.layout,
                               .debugName = std::string(desc.debugName)};
    if (const StoredPipelineLayout* layout = m_pipelineLayouts.tryGet(desc.layout)) {
        pipeline.layout = *layout;
        pipeline.writesStorage = std::ranges::any_of(layout->groups, [](const auto& group) {
            return std::ranges::any_of(group, [](const BindGroupLayoutEntry& entry) {
                return entry.type == BindingType::ReadWriteStorageBuffer;
            });
        });
    }
    if (m_validate) {
        pipeline.layout.uniformBlocks = uniformBlocksOf(desc, GlLookup(*this));
        pipeline.layout.pushConstantsRead = pushConstantsReadBy(desc, GlLookup(*this));
    }
    return m_computePipelines.create(std::move(pipeline));
}

void GlDevice::destroy(ComputePipelineHandle handle) {
    if (handle.isNull()) {
        return;
    }
    requireContextThread();
    const GlComputePipeline* pipeline = m_computePipelines.tryGet(handle);
    TESERRA_ASSERT(pipeline != nullptr, "Destroying compute pipeline {}, which is not alive", handle);
    if (pipeline == nullptr) {
        return;
    }
    m_stateCache.unbind(pipeline->program, 0);
    m_gl.DeleteProgram(pipeline->program);
    m_computePipelines.destroy(handle);
}

// ---------------------------------------------------------------------------------------------------------
// Textures

Result<TextureHandle> GlDevice::createTexture(const TextureDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateTextureDesc(desc, m_limits);
    }
    if (desc.dimension == TextureDimension::Tex3D || desc.dimension == TextureDimension::Cube) {
        return fail(ErrorCode::Unsupported, Module::Rhi,
                    "Texture '{}': the OpenGL backend has no 3D or cube textures in v1", desc.debugName);
    }
    if (desc.sampleCount != 1) {
        return fail(ErrorCode::Unsupported, Module::Rhi,
                    "Texture '{}': the OpenGL backend has no multisampled textures in v1", desc.debugName);
    }
    TextureDesc resolved = desc;
    resolved.mipLevels = mipLevelCount(desc);
    return allocateTexture(resolved);
}

Result<TextureHandle> GlDevice::allocateTexture(const TextureDesc& desc) {
    const bool array = desc.dimension == TextureDimension::Tex2DArray;
    GLuint name = 0;
    m_gl.CreateTextures(array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, 1, &name);
    // Immutable storage for every mip level at once.
    const auto levels = static_cast<GLsizei>(desc.mipLevels);
    const auto width = static_cast<GLsizei>(desc.width);
    const auto height = static_cast<GLsizei>(desc.height);
    if (array) {
        m_gl.TextureStorage3D(name, levels, glInternalFormat(desc.format), width, height,
                              static_cast<GLsizei>(desc.depthOrLayers));
    } else {
        m_gl.TextureStorage2D(name, levels, glInternalFormat(desc.format), width, height);
    }
    if (m_gl.GetError() == GL_OUT_OF_MEMORY) {
        m_gl.DeleteTextures(1, &name);
        return fail(ErrorCode::OutOfMemory, Module::Rhi, "Out of GPU memory for texture '{}' ({}x{}x{})",
                    desc.debugName, desc.width, desc.height, desc.depthOrLayers);
    }
    m_gl.ObjectLabel(GL_TEXTURE, name, static_cast<GLsizei>(desc.debugName.size()), desc.debugName.data());
    return m_textures.create(GlTexture{
        .name = name,
        .dimension = desc.dimension,
        .format = desc.format,
        .size = {desc.width, desc.height},
        .layers = desc.depthOrLayers,
        .mipLevels = desc.mipLevels,
        .usage = desc.usage,
        .debugName = std::string(desc.debugName),
    });
}

void GlDevice::destroy(TextureHandle handle) {
    if (handle.isNull()) {
        return;
    }
    requireContextThread();
    releaseTexture(handle);
}

void GlDevice::writeTexture(TextureHandle handle, const TextureRegion& region,
                            std::span<const std::byte> data, u32 bytesPerRow) {
    requireContextThread();
    const GlTexture* texture = m_textures.tryGet(handle);
    TESERRA_ASSERT(texture != nullptr, "writeTexture to texture {}, which is not alive", handle);
    if (texture == nullptr) {
        return;
    }
    if (m_validate) {
        validateWriteTexture(texture->desc(), region, data.size(), bytesPerRow);
    }
    // GL orders it after the commands already replayed and before later ones.
    uploadTexels(*texture, region, bytesPerRow, data.data());
}

void GlDevice::uploadTexels(const GlTexture& texture, const TextureRegion& region, u32 bytesPerRow,
                            const void* pixels) {
    // Rows are read top row first into GL's first row, which is the top under the upper-left clip origin
    // (ADR-0024): no flip. The row length is in texels; 0 means tightly packed.
    const u32 texelSize = formatInfo(texture.format).bytesPerTexel;
    m_gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    m_gl.PixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(bytesPerRow / texelSize));
    const GlPixelFormat pixel = glPixelFormat(texture.format);
    const auto level = static_cast<GLint>(region.mipLevel);
    const auto x = static_cast<GLint>(region.x);
    const auto y = static_cast<GLint>(region.y);
    const auto width = static_cast<GLsizei>(region.width);
    const auto height = static_cast<GLsizei>(region.height);
    if (texture.dimension == TextureDimension::Tex2DArray) {
        m_gl.TextureSubImage3D(texture.name, level, x, y, static_cast<GLint>(region.arrayLayer), width,
                               height, static_cast<GLsizei>(region.layerCount), pixel.format, pixel.type,
                               pixels);
    } else {
        m_gl.TextureSubImage2D(texture.name, level, x, y, width, height, pixel.format, pixel.type, pixels);
    }
}

void GlDevice::generateMipmaps(TextureHandle handle) {
    requireContextThread();
    const GlTexture* texture = m_textures.tryGet(handle);
    TESERRA_ASSERT(texture != nullptr, "generateMipmaps of texture {}, which is not alive", handle);
    if (texture == nullptr) {
        return;
    }
    if (m_validate) {
        validateGenerateMipmaps(texture->desc());
    }
    // Drivers filter sRGB textures in linear space, as GL requires; the GPU test checks it.
    m_gl.GenerateTextureMipmap(texture->name);
}

// ---------------------------------------------------------------------------------------------------------
// Samplers: GL sampler objects, bound to a texture unit next to the texture of a binding.

Result<SamplerHandle> GlDevice::createSampler(const SamplerDesc& desc) {
    requireContextThread();
    if (m_validate) {
        validateSamplerDesc(desc);
    }
    GLuint name = 0;
    m_gl.CreateSamplers(1, &name);
    // Every parameter is set, so nothing depends on GL's defaults (which repeat and filter between mips).
    m_gl.SamplerParameteri(name, GL_TEXTURE_MIN_FILTER,
                           static_cast<GLint>(glMinFilter(desc.minFilter, desc.mipmapMode)));
    m_gl.SamplerParameteri(name, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(glFilter(desc.magFilter)));
    m_gl.SamplerParameteri(name, GL_TEXTURE_WRAP_S, static_cast<GLint>(glAddressMode(desc.addressU)));
    m_gl.SamplerParameteri(name, GL_TEXTURE_WRAP_T, static_cast<GLint>(glAddressMode(desc.addressV)));
    m_gl.SamplerParameteri(name, GL_TEXTURE_WRAP_R, static_cast<GLint>(glAddressMode(desc.addressW)));
    // maxSamplerAnisotropy is 1 without EXT_texture_filter_anisotropic, which leaves the parameter unset.
    const f32 anisotropy = std::min(desc.maxAnisotropy, m_limits.maxSamplerAnisotropy);
    if (anisotropy > 1.0F) {
        m_gl.SamplerParameterf(name, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);
    }
    if (desc.compare) {
        m_gl.SamplerParameteri(name, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        m_gl.SamplerParameteri(name, GL_TEXTURE_COMPARE_FUNC,
                               static_cast<GLint>(glCompareFunction(*desc.compare)));
    }
    if (!desc.debugName.empty()) {
        m_gl.ObjectLabel(GL_SAMPLER, name, static_cast<GLsizei>(desc.debugName.size()),
                         desc.debugName.data());
    }
    GlSampler sampler{.name = name, .stored = desc, .debugName = std::string(desc.debugName)};
    sampler.stored.debugName = {}; // a view of the caller's descriptor, only valid during this call
    return m_samplers.create(std::move(sampler));
}

void GlDevice::destroy(SamplerHandle handle) {
    if (handle.isNull()) {
        return;
    }
    requireContextThread();
    const GlSampler* sampler = m_samplers.tryGet(handle);
    TESERRA_ASSERT(sampler != nullptr, "Destroying sampler {}, which is not alive", handle);
    if (sampler == nullptr) {
        return;
    }
    // Deleting unbinds it from every texture unit that uses it.
    m_gl.DeleteSamplers(1, &sampler->name);
    m_samplers.destroy(handle);
}

// ---------------------------------------------------------------------------------------------------------
// Frames and submission

void GlDevice::beginFrame() {
    TESERRA_PROFILE_FUNCTION();
    requireContextThread();
    TESERRA_ASSERT(!m_inFrame, "beginFrame() twice without endFrame()");
    // The slot's per-frame data (command lists here, ring buffer regions in the renderer) is free once the
    // GPU has finished the frame that used it kMaxFramesInFlight frames ago.
    waitForFrameSlot(frameSlot());
    for (CommandList& list : m_commandLists[frameSlot()]) {
        list.reset();
    }
    m_commandListsInUse = 0;
    collectGpuTimings(frameSlot());
    m_inFrame = true;
}

bool GlDevice::isGpuTimingSupported() const noexcept {
    return m_gl.QueryCounter != nullptr && m_gl.GenQueries != nullptr &&
           m_gl.GetQueryObjectui64v != nullptr && m_gl.GetInteger64v != nullptr;
}

void GlDevice::collectGpuTimings(u32 slot) {
    TimedFrame& timed = m_timedFrames[slot];
    if (timed.timed) {
        // waitForFrameSlot() waited for this slot's fence, so the GPU has written every query of its frame.
        for (const backend::GpuTimingFrame::Group& group : timed.groups.groups()) {
            if (!group.closed) {
                continue;
            }
            GLuint64 begin = 0;
            GLuint64 end = 0;
            m_gl.GetQueryObjectui64v(timed.queries[group.begin], GL_QUERY_RESULT, &begin);
            m_gl.GetQueryObjectui64v(timed.queries[group.end], GL_QUERY_RESULT, &end);
            const i64 offset = timed.groups.offsetNs();
            m_gpuResults.add(timed.groups.name(group), static_cast<u64>(static_cast<i64>(begin) + offset),
                             static_cast<u64>(static_cast<i64>(end) + offset), group.depth,
                             timed.groups.frame());
        }
    }
    timed.timed = m_gpuTiming && isGpuTimingSupported();
    i64 offset = 0;
    if (timed.timed) {
        if (timed.queries.empty()) {
            timed.queries.resize(Device::kMaxGpuTimingsPerFrame * 2);
            m_gl.GenQueries(static_cast<GLsizei>(timed.queries.size()), timed.queries.data());
        }
        // The GPU's clock now against the CPU's steady clock: converts this frame's timestamps.
        GLint64 gpuNow = 0;
        m_gl.GetInteger64v(GL_TIMESTAMP, &gpuNow);
        const auto cpuNow = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count();
        offset = static_cast<i64>(cpuNow) - static_cast<i64>(gpuNow);
    }
    timed.groups.reset(m_frame, offset);
}

void GlDevice::beginTimedGroup(std::string_view label) {
    TimedFrame& timed = m_timedFrames[frameSlot()];
    if (!m_inFrame || !timed.timed) {
        return;
    }
    const usize index = timed.groups.groups().size();
    if (timed.groups.begin(label, index * 2)) {
        m_gl.QueryCounter(timed.queries[index * 2], GL_TIMESTAMP);
    }
}

void GlDevice::endTimedGroup() {
    TimedFrame& timed = m_timedFrames[frameSlot()];
    if (!m_inFrame || !timed.timed) {
        return;
    }
    if (timed.groups.endIsTimed()) {
        const usize index = timed.groups.closingGroup();
        m_gl.QueryCounter(timed.queries[(index * 2) + 1], GL_TIMESTAMP);
        timed.groups.end((index * 2) + 1);
    } else {
        timed.groups.end(0);
    }
}

void GlDevice::endFrame() {
    TESERRA_PROFILE_FUNCTION();
    requireContextThread();
    TESERRA_ASSERT(m_inFrame, "endFrame() without beginFrame()");
    if (m_gpuProfiler) {
        m_gpuProfiler->collect();
    }
    // beginFrame() waited for the slot's previous fence, so there is none to replace.
    m_fences[frameSlot()] = m_gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    m_inFrame = false;
    ++m_frame;
}

void GlDevice::waitForFrameSlot(u32 slot) {
    GLsync& fence = m_fences[slot];
    if (fence == nullptr) {
        return;
    }
    // The first wait flushes, so that the fence reaches the GPU; later ones only wait. A timeout means the
    // frame is still running, so the wait goes on.
    constexpr GLuint64 kTimeoutNanoseconds = 1'000'000'000;
    GLbitfield flags = GL_SYNC_FLUSH_COMMANDS_BIT;
    for (;;) {
        const GLenum status = m_gl.ClientWaitSync(fence, flags, kTimeoutNanoseconds);
        if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED) {
            break;
        }
        if (status == GL_WAIT_FAILED) {
            TESERRA_LOG_ERROR(LogCategory::Rhi, "Waiting for the GPU to finish frame slot {} failed", slot);
            break;
        }
        flags = 0;
    }
    m_gl.DeleteSync(fence);
    fence = nullptr;
}

CommandList& GlDevice::acquireCommandList() {
    TESERRA_ASSERT(m_inFrame, "acquireCommandList() outside beginFrame() / endFrame()");
    std::deque<CommandList>& lists = m_commandLists[frameSlot()];
    if (m_commandListsInUse == lists.size()) {
        lists.emplace_back();
    }
    return lists[m_commandListsInUse++];
}

void GlDevice::submit(CommandList& commands) {
    TESERRA_PROFILE_FUNCTION();
    requireContextThread();
    commands.finish();
    if (m_validate) {
        validateCommands(commands, GlLookup(*this), m_limits);
    }
    replay(commands);
}

Swapchain* GlDevice::swapchain() noexcept {
    return m_swapchain.get();
}

// ---------------------------------------------------------------------------------------------------------
// Replay

void GlDevice::replay(const CommandList& commands) {
    for (const Command command : commands.commands()) {
        switch (command.type()) {
            case CommandType::BeginRenderPass:
                beginRenderPass(command.as<BeginRenderPassCommand>().pass);
                break;
            case CommandType::EndRenderPass:
                endRenderPass();
                break;
            case CommandType::SetViewport: {
                // With GL_UPPER_LEFT clip control, window y counts from row 0, the top: no flip.
                const Viewport& viewport = command.as<SetViewportCommand>().viewport;
                m_gl.ViewportIndexedf(0, viewport.x, viewport.y, viewport.width, viewport.height);
                m_gl.DepthRangef(viewport.minDepth, viewport.maxDepth);
                break;
            }
            case CommandType::SetScissor: {
                const ScissorRect& scissor = command.as<SetScissorCommand>().scissor;
                m_gl.Enable(GL_SCISSOR_TEST);
                m_gl.Scissor(static_cast<GLint>(scissor.x), static_cast<GLint>(scissor.y),
                             static_cast<GLsizei>(scissor.width), static_cast<GLsizei>(scissor.height));
                break;
            }
            case CommandType::PushDebugGroup: {
                const std::string_view label = command.debugLabel();
                m_gl.PushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, static_cast<GLsizei>(label.size()),
                                    label.data());
                if (m_gpuProfiler) {
                    m_gpuProfiler->begin(label);
                }
                beginTimedGroup(label);
                break;
            }
            case CommandType::PopDebugGroup:
                endTimedGroup();
                if (m_gpuProfiler) {
                    m_gpuProfiler->end();
                }
                m_gl.PopDebugGroup();
                break;
            case CommandType::BindPipeline:
                bindPipeline(command.as<BindPipelineCommand>().pipeline);
                break;
            case CommandType::BindVertexBuffers:
                bindVertexBuffers(command.as<BindVertexBuffersCommand>().firstSlot, command.vertexBuffers());
                break;
            case CommandType::BindGroup: {
                const auto& bind = command.as<BindGroupCommand>();
                applyBindGroup(bind.index, bind.group, command.dynamicOffsets());
                break;
            }
            case CommandType::BindIndexBuffer:
                bindIndexBuffer(command.as<BindIndexBufferCommand>());
                break;
            case CommandType::Draw:
                draw(command.as<DrawCommand>().args);
                break;
            case CommandType::DrawIndexed:
                drawIndexed(command.as<DrawIndexedCommand>().args);
                break;
            case CommandType::CopyBuffer:
                copyBuffer(command.as<CopyBufferCommand>().copy);
                break;
            case CommandType::CopyBufferToTexture:
                copyBufferToTexture(command.as<CopyBufferToTextureCommand>().copy);
                break;
            case CommandType::CopyTextureToBuffer:
                copyTextureToBuffer(command.as<CopyTextureToBufferCommand>().copy);
                break;
            case CommandType::PushConstants: {
                const auto& push = command.as<PushConstantsCommand>();
                const std::span<const std::byte> data = command.pushConstantData();
                std::ranges::copy(data, m_pushConstants.begin() + push.offset);
                m_pushConstantsDirty = true;
                break;
            }
            case CommandType::BeginComputePass:
                // Each pass starts with nothing bound
                // (docs/architecture/rhi.md#command-recording-and-submission).
                m_passComputePipeline = nullptr;
                m_passLayout = nullptr;
                break;
            case CommandType::EndComputePass:
                break;
            case CommandType::BindComputePipeline:
                bindPipeline(command.as<BindComputePipelineCommand>().pipeline);
                break;
            case CommandType::Dispatch:
                dispatch(command.as<DispatchCommand>().args);
                break;
            case CommandType::DispatchIndirect:
                dispatchIndirect(command.as<DispatchIndirectCommand>().args);
                break;
            case CommandType::DrawIndirect:
                drawIndirect(command.as<DrawIndirectCommand>().args, /*indexed=*/false);
                break;
            case CommandType::DrawIndexedIndirect:
                drawIndirect(command.as<DrawIndexedIndirectCommand>().args, /*indexed=*/true);
                break;
            default:
                TESERRA_ASSERT(false, "The OpenGL backend cannot replay {} commands",
                               commandTypeName(command.type()));
                break;
        }
    }
}

void GlDevice::bindPipeline(GraphicsPipelineHandle handle) {
    const GlPipeline* pipeline = m_pipelines.tryGet(handle);
    TESERRA_ASSERT(pipeline != nullptr, "bindPipeline uses pipeline {}, which is not alive", handle);
    if (pipeline == nullptr) {
        return;
    }
    m_stateCache.bind(pipeline->program, pipeline->vertexArray, pipeline->state);
    m_passPipeline = pipeline;
    m_passLayout = &pipeline->layout;
}

void GlDevice::bindPipeline(ComputePipelineHandle handle) {
    const GlComputePipeline* pipeline = m_computePipelines.tryGet(handle);
    TESERRA_ASSERT(pipeline != nullptr, "bindPipeline uses compute pipeline {}, which is not alive", handle);
    if (pipeline == nullptr) {
        return;
    }
    m_stateCache.useProgram(pipeline->program);
    m_passComputePipeline = pipeline;
    m_passLayout = &pipeline->layout;
}

void GlDevice::applyBindGroup(u32 set, BindGroupHandle handle, std::span<const u32> dynamicOffsets) {
    const StoredBindGroup* group = m_bindGroups.tryGet(handle);
    TESERRA_ASSERT(group != nullptr, "bindGroup uses bind group {}, which is not alive", handle);
    if (group == nullptr) {
        return;
    }
    // Uniform buffer binding points and texture units are context state, not program state: a group stays
    // bound across pipelines, as the RHI defines. Entries and layout entries are both sorted by binding, and
    // the dynamic offsets follow the dynamic bindings in that order. Resources are looked up now, not at
    // creation: a destroyed object's GL name may already belong to another one.
    usize nextDynamicOffset = 0;
    for (usize i = 0; i < group->entries.size() && i < group->layoutEntries.size(); ++i) {
        const BindGroupLayoutEntry& binding = group->layoutEntries[i];
        const BindGroupEntry& entry = group->entries[i];
        if (binding.type == BindingType::SampledTexture) {
            const GlTexture* texture = m_textures.tryGet(entry.texture);
            const GlSampler* sampler = m_samplers.tryGet(entry.sampler);
            TESERRA_ASSERT(texture != nullptr,
                           "bindGroup '{}' uses texture {} at binding {}, which is not alive",
                           group->debugName, entry.texture, entry.binding);
            TESERRA_ASSERT(sampler != nullptr,
                           "bindGroup '{}' uses sampler {} at binding {}, which is not alive",
                           group->debugName, entry.sampler, entry.binding);
            if (texture == nullptr || sampler == nullptr) {
                continue;
            }
            // The shader's sampler2D reads the texture unit of its flat binding.
            const GLuint unit = flatBinding(set, entry.binding);
            m_gl.BindTextureUnit(unit, texture->name);
            m_gl.BindSampler(unit, sampler->name);
            continue;
        }
        u64 offset = entry.buffer.offset;
        if (binding.hasDynamicOffset && nextDynamicOffset < dynamicOffsets.size()) {
            offset += dynamicOffsets[nextDynamicOffset++];
        }
        const GlBuffer* buffer = m_buffers.tryGet(entry.buffer.buffer);
        TESERRA_ASSERT(buffer != nullptr, "bindGroup '{}' uses buffer {} at binding {}, which is not alive",
                       group->debugName, entry.buffer.buffer, entry.binding);
        if (buffer == nullptr) {
            continue;
        }
        const u64 size = entry.buffer.size != 0 ? entry.buffer.size : buffer->size - entry.buffer.offset;
        // GL keeps uniform and storage binding points apart, so both use the flat index.
        const GLenum target = isStorageBuffer(binding.type) ? GL_SHADER_STORAGE_BUFFER : GL_UNIFORM_BUFFER;
        m_gl.BindBufferRange(target, flatBinding(set, entry.binding), buffer->name,
                             static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size));
    }
}

void GlDevice::bindVertexBuffers(u32 firstSlot, std::span<const VertexBufferBinding> bindings) {
    for (usize i = 0; i < bindings.size(); ++i) {
        const GlBuffer* buffer = m_buffers.tryGet(bindings[i].buffer);
        TESERRA_ASSERT(buffer != nullptr, "bindVertexBuffers uses buffer {}, which is not alive",
                       bindings[i].buffer);
        m_passVertexBuffers[firstSlot + i] = {.name = buffer != nullptr ? buffer->name : 0,
                                              .offset = bindings[i].offset};
    }
    m_vertexInputDirty = true;
}

void GlDevice::bindIndexBuffer(const BindIndexBufferCommand& bind) {
    const GlBuffer* buffer = m_buffers.tryGet(bind.buffer);
    TESERRA_ASSERT(buffer != nullptr, "bindIndexBuffer uses buffer {}, which is not alive", bind.buffer);
    m_passIndexBuffer = {.name = buffer != nullptr ? buffer->name : 0, .offset = bind.offset};
    m_passIndexType = bind.indexType;
    m_vertexInputDirty = true;
}

bool GlDevice::flushVertexInput() {
    const GlPipeline* pipeline = m_passPipeline;
    if (pipeline == nullptr) {
        return false; // recording asserts that draws have a pipeline
    }
    if (!m_vertexInputDirty && m_flushedVertexArray == pipeline->vertexArray) {
        return true;
    }
    for (u32 slot = 0; slot < pipeline->vertexBufferCount; ++slot) {
        const BoundBuffer& bound = m_passVertexBuffers[slot];
        TESERRA_ASSERT(bound.name != 0, "draw needs vertex buffer {} of pipeline '{}', which is not bound",
                       slot, pipeline->debugName);
        m_gl.VertexArrayVertexBuffer(pipeline->vertexArray, slot, bound.name,
                                     static_cast<GLintptr>(bound.offset),
                                     static_cast<GLsizei>(pipeline->vertexBuffers[slot].stride));
    }
    if (m_passIndexBuffer.name != 0) {
        m_gl.VertexArrayElementBuffer(pipeline->vertexArray, m_passIndexBuffer.name);
    }
    m_flushedVertexArray = pipeline->vertexArray;
    m_vertexInputDirty = false;
    return true;
}

void GlDevice::flushPushConstants() {
    // std140 blocks are bound in whole 16-byte rows; the range is at most kMaxPushConstantSize, a multiple.
    const u64 size = (u64{m_passLayout->pushConstants.size} + 15) / 16 * 16;
    if (size == 0 || (!m_pushConstantsDirty && size == m_pushConstantBoundSize)) {
        return;
    }
    if (m_pushConstantBuffer == 0) {
        // On first use, so devices without push constants have no ring. Written with glNamedBufferSubData,
        // whose implicit synchronization keeps a slot that wraps around from changing under a draw that still
        // reads it.
        m_gl.CreateBuffers(1, &m_pushConstantBuffer);
        m_gl.NamedBufferStorage(m_pushConstantBuffer, kPushConstantRingSize, nullptr, GL_DYNAMIC_STORAGE_BIT);
        constexpr std::string_view kLabel = "Push constants";
        m_gl.ObjectLabel(GL_BUFFER, m_pushConstantBuffer, static_cast<GLsizei>(kLabel.size()), kLabel.data());
    }
    const u64 alignment = m_limits.uniformBufferOffsetAlignment;
    u64 offset = (m_pushConstantCursor + alignment - 1) / alignment * alignment;
    if (offset + size > kPushConstantRingSize) {
        offset = 0;
    }
    m_gl.NamedBufferSubData(m_pushConstantBuffer, static_cast<GLintptr>(offset),
                            static_cast<GLsizeiptr>(size), m_pushConstants.data());
    m_gl.BindBufferRange(GL_UNIFORM_BUFFER, kPushConstantBinding, m_pushConstantBuffer,
                         static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size));
    m_pushConstantCursor = offset + size;
    m_pushConstantBoundSize = size;
    m_pushConstantsDirty = false;
}

void GlDevice::draw(const DrawArgs& args) {
    if (!flushVertexInput()) {
        return;
    }
    flushPushConstants();
    applyBaseInstance(args.firstInstance);
    m_gl.DrawArraysInstancedBaseInstance(m_passPipeline->primitiveMode, static_cast<GLint>(args.firstVertex),
                                         static_cast<GLsizei>(args.vertexCount),
                                         static_cast<GLsizei>(args.instanceCount), args.firstInstance);
}

void GlDevice::drawIndexed(const DrawIndexedArgs& args) {
    if (!flushVertexInput()) {
        return;
    }
    flushPushConstants();
    applyBaseInstance(args.firstInstance);
    const bool wide = m_passIndexType == IndexType::Uint32;
    const u64 indexSize = wide ? 4 : 2;
    // GL takes the byte offset into the bound element buffer as a pointer.
    const auto offset =
        static_cast<std::uintptr_t>(m_passIndexBuffer.offset + (u64{args.firstIndex} * indexSize));
    m_gl.DrawElementsInstancedBaseVertexBaseInstance(
        m_passPipeline->primitiveMode, static_cast<GLsizei>(args.indexCount),
        wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
        reinterpret_cast<const void*>(offset), // NOLINT(performance-no-int-to-ptr): GL's offset convention
        static_cast<GLsizei>(args.instanceCount), args.vertexOffset, args.firstInstance);
}

bool GlDevice::bindIndirectBuffer(GLenum target, BufferHandle handle) {
    const GlBuffer* buffer = m_buffers.tryGet(handle);
    TESERRA_ASSERT(buffer != nullptr, "An indirect command reads buffer {}, which is not alive", handle);
    if (buffer == nullptr) {
        return false;
    }
    m_gl.BindBuffer(target, buffer->name);
    return true;
}

void GlDevice::drawIndirect(const IndirectArgs& args, bool indexed) {
    if (!flushVertexInput() || !bindIndirectBuffer(GL_DRAW_INDIRECT_BUFFER, args.buffer)) {
        return;
    }
    flushPushConstants();
    // The first instance is in the buffer, out of reach of the uniform that emulates gl_BaseInstanceARB:
    // there, gl_InstanceIndex counts from 0 (docs/architecture/rhi.md#opengl-backend-mapping).
    applyBaseInstance(0);
    // GL takes the byte offset into the bound indirect buffer as a pointer.
    const auto* offset =
        reinterpret_cast<const void*>( // NOLINT(performance-no-int-to-ptr): GL's offset convention
            static_cast<std::uintptr_t>(args.offset));
    if (!indexed) {
        m_gl.DrawArraysIndirect(m_passPipeline->primitiveMode, offset);
        return;
    }
    // Indices come from the start of the element buffer: validation keeps the bound offset at 0.
    m_gl.DrawElementsIndirect(m_passPipeline->primitiveMode,
                              m_passIndexType == IndexType::Uint32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                              offset);
}

void GlDevice::dispatch(const DispatchArgs& args) {
    if (m_passComputePipeline == nullptr) {
        return; // recording asserts that dispatches have a pipeline
    }
    flushPushConstants();
    m_gl.DispatchCompute(args.x, args.y, args.z);
    afterDispatch();
}

void GlDevice::dispatchIndirect(const IndirectArgs& args) {
    if (m_passComputePipeline == nullptr || !bindIndirectBuffer(GL_DISPATCH_INDIRECT_BUFFER, args.buffer)) {
        return;
    }
    flushPushConstants();
    m_gl.DispatchComputeIndirect(static_cast<GLintptr>(args.offset));
    afterDispatch();
}

void GlDevice::afterDispatch() {
    // GL orders storage writes before later reads only through barriers; the RHI promises that every later
    // command sees them (ADR-0043), so a dispatch that may write orders them before every kind of read.
    if (m_passComputePipeline->writesStorage) {
        m_gl.MemoryBarrier(kStorageWriteBarrier);
    }
}

void GlDevice::copyBuffer(const BufferCopy& copy) {
    const GlBuffer* source = m_buffers.tryGet(copy.source);
    const GlBuffer* destination = m_buffers.tryGet(copy.destination);
    TESERRA_ASSERT(source != nullptr, "copyBuffer reads buffer {}, which is not alive", copy.source);
    TESERRA_ASSERT(destination != nullptr, "copyBuffer writes buffer {}, which is not alive",
                   copy.destination);
    if (source == nullptr || destination == nullptr) {
        return;
    }
    m_gl.CopyNamedBufferSubData(source->name, destination->name, static_cast<GLintptr>(copy.sourceOffset),
                                static_cast<GLintptr>(copy.destinationOffset),
                                static_cast<GLsizeiptr>(copy.size));
}

void GlDevice::copyBufferToTexture(const BufferTextureCopy& copy) {
    const GlBuffer* buffer = m_buffers.tryGet(copy.buffer);
    const GlTexture* texture = m_textures.tryGet(copy.texture);
    TESERRA_ASSERT(buffer != nullptr, "copyBufferToTexture reads buffer {}, which is not alive", copy.buffer);
    TESERRA_ASSERT(texture != nullptr, "copyBufferToTexture writes texture {}, which is not alive",
                   copy.texture);
    if (buffer == nullptr || texture == nullptr) {
        return;
    }
    // With a pixel unpack buffer bound, GL reads the texels from it at the byte offset passed as the pointer.
    m_gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer->name);
    const auto offset = static_cast<std::uintptr_t>(copy.bufferOffset);
    uploadTexels(
        *texture,
        {.mipLevel = copy.mipLevel,
         .arrayLayer = copy.arrayLayer,
         .layerCount = copy.layerCount,
         .x = copy.x,
         .y = copy.y,
         .width = copy.width,
         .height = copy.height},
        copy.bytesPerRow,
        reinterpret_cast<const void*>(offset)); // NOLINT(performance-no-int-to-ptr): GL's offset convention
    // writeTexture() reads client memory, which needs no unpack buffer bound.
    m_gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
}

void GlDevice::copyTextureToBuffer(const BufferTextureCopy& copy) {
    const GlBuffer* buffer = m_buffers.tryGet(copy.buffer);
    const GlTexture* texture = m_textures.tryGet(copy.texture);
    TESERRA_ASSERT(buffer != nullptr, "copyTextureToBuffer writes buffer {}, which is not alive",
                   copy.buffer);
    TESERRA_ASSERT(texture != nullptr, "copyTextureToBuffer reads texture {}, which is not alive",
                   copy.texture);
    if (buffer == nullptr || texture == nullptr) {
        return;
    }
    // Texels are written in storage order, which is top row first under the upper-left clip origin
    // (ADR-0024): no flip, as for uploads. The row length is in texels; 0 means tightly packed.
    const u32 texelSize = formatInfo(texture->format).bytesPerTexel;
    m_gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
    m_gl.PixelStorei(GL_PACK_ROW_LENGTH, static_cast<GLint>(copy.bytesPerRow / texelSize));
    const GlPixelFormat pixel = glPixelFormat(texture->format);
    const u64 size = textureDataSize(
        texture->format, {.layerCount = copy.layerCount, .width = copy.width, .height = copy.height},
        copy.bytesPerRow);
    // Layers are the z range of an array texture; a 2D texture has one, at z = 0.
    const bool array = texture->dimension == TextureDimension::Tex2DArray;
    // With a pixel pack buffer bound, GL writes the texels into it at the byte offset passed as the pointer.
    m_gl.BindBuffer(GL_PIXEL_PACK_BUFFER, buffer->name);
    const auto offset = static_cast<std::uintptr_t>(copy.bufferOffset);
    m_gl.GetTextureSubImage(
        texture->name, static_cast<GLint>(copy.mipLevel), static_cast<GLint>(copy.x),
        static_cast<GLint>(copy.y), array ? static_cast<GLint>(copy.arrayLayer) : 0,
        static_cast<GLsizei>(copy.width), static_cast<GLsizei>(copy.height),
        array ? static_cast<GLsizei>(copy.layerCount) : 1, pixel.format, pixel.type,
        static_cast<GLsizei>(size),
        reinterpret_cast<void*>(offset)); // NOLINT(performance-no-int-to-ptr): GL's offset convention
    m_gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

void GlDevice::beginRenderPass(const RenderPassDesc& pass) {
    FramebufferKey key;
    UVec2 renderArea{};
    const DepthStencilAttachment& depthStencil = pass.depthStencil;
    const GlTexture* depthTexture = nullptr;
    if (!depthStencil.texture.isNull()) {
        depthTexture = m_textures.tryGet(depthStencil.texture);
        TESERRA_ASSERT(depthTexture != nullptr,
                       "The depth-stencil attachment uses texture {}, which is not alive",
                       depthStencil.texture);
        if (depthTexture == nullptr) {
            return;
        }
        key.depthStencil = {.texture = depthStencil.texture,
                            .mipLevel = depthStencil.mipLevel,
                            .arrayLayer = depthStencil.arrayLayer};
        // The render area is the first color attachment's size, or the depth attachment's without one.
        renderArea = {std::max(depthTexture->size.x >> depthStencil.mipLevel, 1U),
                      std::max(depthTexture->size.y >> depthStencil.mipLevel, 1U)};
    }
    for (u32 i = 0; i < kMaxColorAttachments; ++i) {
        const ColorAttachment& attachment = pass.colorAttachments[i];
        if (attachment.texture.isNull()) {
            break;
        }
        const GlTexture* texture = m_textures.tryGet(attachment.texture);
        TESERRA_ASSERT(texture != nullptr, "Color attachment {} uses texture {}, which is not alive", i,
                       attachment.texture);
        if (texture == nullptr) {
            return;
        }
        key.color[i] = {.texture = attachment.texture,
                        .mipLevel = attachment.mipLevel,
                        .arrayLayer = attachment.arrayLayer};
        if (i == 0) {
            renderArea = {std::max(texture->size.x >> attachment.mipLevel, 1U),
                          std::max(texture->size.y >> attachment.mipLevel, 1U)};
        }
    }

    // Each pass starts with nothing bound (docs/architecture/rhi.md#command-recording-and-submission).
    m_passPipeline = nullptr;
    m_passLayout = nullptr;
    m_passVertexBuffers.fill({});
    m_passIndexBuffer = {};
    m_vertexInputDirty = true;

    m_passFramebuffer = framebuffer(key);
    m_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_passFramebuffer);
    // A pass covers its whole render area until the commands say otherwise.
    m_gl.Disable(GL_SCISSOR_TEST);
    m_gl.ViewportIndexedf(0, 0.0F, 0.0F, static_cast<f32>(renderArea.x), static_cast<f32>(renderArea.y));
    m_gl.DepthRangef(0.0F, 1.0F);

    u32 colorCount = 0;
    while (colorCount < kMaxColorAttachments && !pass.colorAttachments[colorCount].texture.isNull()) {
        ++colorCount;
    }
    // Clears are masked like draws: a pipeline bound earlier must not keep components from being cleared.
    m_stateCache.prepareColorClear(colorCount);
    std::array<GLenum, kMaxColorAttachments + 2> undefined{};
    u32 undefinedCount = 0;
    m_passDiscardCount = 0;
    for (u32 i = 0; i < kMaxColorAttachments && !pass.colorAttachments[i].texture.isNull(); ++i) {
        const ColorAttachment& attachment = pass.colorAttachments[i];
        if (attachment.loadOp == LoadOp::Clear) {
            const std::array color{attachment.clearColor.x, attachment.clearColor.y, attachment.clearColor.z,
                                   attachment.clearColor.w};
            m_gl.ClearNamedFramebufferfv(m_passFramebuffer, GL_COLOR, static_cast<GLint>(i), color.data());
        } else if (attachment.loadOp == LoadOp::DontCare) {
            undefined[undefinedCount++] = GL_COLOR_ATTACHMENT0 + i;
        }
        if (attachment.storeOp == StoreOp::DontCare) {
            m_passDiscards[m_passDiscardCount++] = GL_COLOR_ATTACHMENT0 + i;
        }
    }
    if (depthTexture != nullptr) {
        const FormatInfo& format = formatInfo(depthTexture->format);
        const bool clearDepth = format.hasDepth && depthStencil.depthLoadOp == LoadOp::Clear;
        const bool clearStencil = format.hasStencil && depthStencil.stencilLoadOp == LoadOp::Clear;
        const auto stencil = static_cast<GLint>(depthStencil.clearStencil);
        if (clearDepth) {
            // Depth clears are masked like depth writes.
            m_stateCache.prepareDepthClear();
        }
        if (clearDepth && clearStencil) {
            m_gl.ClearNamedFramebufferfi(m_passFramebuffer, GL_DEPTH_STENCIL, 0, depthStencil.clearDepth,
                                         stencil);
        } else if (clearDepth) {
            m_gl.ClearNamedFramebufferfv(m_passFramebuffer, GL_DEPTH, 0, &depthStencil.clearDepth);
        } else if (clearStencil) {
            m_gl.ClearNamedFramebufferiv(m_passFramebuffer, GL_STENCIL, 0, &stencil);
        }
        // Each aspect is loaded and stored on its own, like on Vulkan.
        if (format.hasDepth && depthStencil.depthLoadOp == LoadOp::DontCare) {
            undefined[undefinedCount++] = GL_DEPTH_ATTACHMENT;
        }
        if (format.hasStencil && depthStencil.stencilLoadOp == LoadOp::DontCare) {
            undefined[undefinedCount++] = GL_STENCIL_ATTACHMENT;
        }
        if (format.hasDepth && depthStencil.depthStoreOp == StoreOp::DontCare) {
            m_passDiscards[m_passDiscardCount++] = GL_DEPTH_ATTACHMENT;
        }
        if (format.hasStencil && depthStencil.stencilStoreOp == StoreOp::DontCare) {
            m_passDiscards[m_passDiscardCount++] = GL_STENCIL_ATTACHMENT;
        }
    }
    if (undefinedCount > 0) {
        m_gl.InvalidateNamedFramebufferData(m_passFramebuffer, static_cast<GLsizei>(undefinedCount),
                                            undefined.data());
    }
}

void GlDevice::endRenderPass() {
    if (m_passDiscardCount > 0) {
        m_gl.InvalidateNamedFramebufferData(m_passFramebuffer, static_cast<GLsizei>(m_passDiscardCount),
                                            m_passDiscards.data());
    }
    m_gl.Disable(GL_SCISSOR_TEST);
    m_passFramebuffer = 0;
    m_passDiscardCount = 0;
}

// ---------------------------------------------------------------------------------------------------------
// Textures and framebuffers

TextureHandle GlDevice::createTexture2D(Format format, UVec2 size, TextureUsage usage,
                                        std::string_view debugName) {
    GLuint name = 0;
    m_gl.CreateTextures(GL_TEXTURE_2D, 1, &name);
    m_gl.TextureStorage2D(name, 1, glInternalFormat(format), static_cast<GLsizei>(size.x),
                          static_cast<GLsizei>(size.y));
    m_gl.ObjectLabel(GL_TEXTURE, name, static_cast<GLsizei>(debugName.size()), debugName.data());
    return m_textures.create(GlTexture{
        .name = name,
        .format = format,
        .size = size,
        .usage = usage,
        .debugName = std::string(debugName),
    });
}

void GlDevice::releaseTexture(TextureHandle handle) {
    const GlTexture* texture = m_textures.tryGet(handle);
    TESERRA_ASSERT(texture != nullptr, "Releasing texture {}, which is not alive", handle);
    if (texture == nullptr) {
        return;
    }
    const auto usesTexture = [&](const CachedFramebuffer& framebuffer) {
        return framebuffer.key.uses(handle);
    };
    for (const CachedFramebuffer& framebuffer : m_framebuffers) {
        if (usesTexture(framebuffer)) {
            m_gl.DeleteFramebuffers(1, &framebuffer.name);
        }
    }
    std::erase_if(m_framebuffers, usesTexture);
    m_gl.DeleteTextures(1, &texture->name);
    m_textures.destroy(handle);
}

GLuint GlDevice::colorFramebuffer(TextureHandle texture) {
    FramebufferKey key;
    key.color[0].texture = texture;
    return framebuffer(key);
}

GLuint GlDevice::framebuffer(const FramebufferKey& key) {
    const auto cached = std::ranges::find(m_framebuffers, key, &CachedFramebuffer::key);
    if (cached != m_framebuffers.end()) {
        return cached->name;
    }

    GLuint name = 0;
    m_gl.CreateFramebuffers(1, &name);
    std::array<GLenum, kMaxColorAttachments> drawBuffers{};
    GLsizei drawBufferCount = 0;
    for (const FramebufferKey::Attachment& attachment : key.color) {
        if (attachment.texture.isNull()) {
            break;
        }
        const GLenum point = GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(drawBufferCount);
        attach(name, point, attachment);
        drawBuffers[static_cast<usize>(drawBufferCount++)] = point;
    }
    if (!key.depthStencil.texture.isNull()) {
        const FormatInfo& format = formatInfo(m_textures.get(key.depthStencil.texture).format);
        attach(name, format.hasStencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, key.depthStencil);
    }
    m_gl.NamedFramebufferDrawBuffers(name, drawBufferCount, drawBuffers.data());
    const GLenum status = m_gl.CheckNamedFramebufferStatus(name, GL_DRAW_FRAMEBUFFER);
    TESERRA_ASSERT(status == GL_FRAMEBUFFER_COMPLETE, "Framebuffer of texture {} is incomplete (0x{:X})",
                   key.color[0].texture.isNull() ? key.depthStencil.texture : key.color[0].texture, status);
    m_framebuffers.push_back({.key = key, .name = name});
    return name;
}

void GlDevice::attach(GLuint name, GLenum point, const FramebufferKey::Attachment& attachment) {
    const GlTexture& texture = m_textures.get(attachment.texture);
    const auto level = static_cast<GLint>(attachment.mipLevel);
    // glNamedFramebufferTexture() would attach every layer of an array texture (a layered framebuffer).
    if (texture.dimension == TextureDimension::Tex2DArray) {
        m_gl.NamedFramebufferTextureLayer(name, point, texture.name, level,
                                          static_cast<GLint>(attachment.arrayLayer));
    } else {
        m_gl.NamedFramebufferTexture(name, point, texture.name, level);
    }
}

void GlDevice::waitIdle() {
    requireContextThread();
    m_gl.Finish();
    for (GLsync& fence : m_fences) {
        if (fence != nullptr) {
            m_gl.DeleteSync(fence);
            fence = nullptr;
        }
    }
}

void GlDevice::requireContextThread() const {
    TESERRA_ASSERT(std::this_thread::get_id() == m_thread,
                   "OpenGL device used from a thread other than the one that created it");
}

} // namespace teserra::rhi::opengl
