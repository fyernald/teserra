// The OpenGL device on a real driver, in a hidden window. Skipped on machines without a window system or an
// OpenGL 4.5 driver, such as the CI runners; opengl_device_test.cpp covers the same paths with a fake driver.

#include <teserra/platform/opengl_context.hpp>
#include <teserra/platform/platform.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/shader.hpp>
#include <teserra/rhi/shader_blob.hpp>
#include <teserra/rhi_opengl/opengl_backend.hpp>
#include <teserra/test/gpu.hpp>
#include <teserra/test/log_capture.hpp>

#include "gl_device.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <glad/gl.h>
#include <rhi_opengl_tests/shaders.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::rhi;
using Catch::Matchers::ContainsSubstring;

namespace {

struct GpuWindow {
    std::unique_ptr<platform::Platform> platform;
    std::unique_ptr<platform::Window> window;
};

GpuWindow createGpuWindowOrSkip() {
    Result<std::unique_ptr<platform::Platform>> platform = platform::Platform::create();
    if (!platform) {
        TESERRA_SKIP_WITHOUT_GPU("No window system: " << std::format("{}", platform.error()));
    }
    Result<std::unique_ptr<platform::Window>> window = (*platform)->createWindow({
        .title = "Teserra OpenGL test",
        .size = {320, 200},
        .visible = false,
        .graphicsApi = platform::GraphicsApi::OpenGL,
        .debugContext = true,
    });
    if (!window) {
        TESERRA_SKIP_WITHOUT_GPU("No OpenGL 4.5 driver: " << std::format("{}", window.error()));
    }
    return {std::move(platform).value(), std::move(window).value()};
}

GLADapiproc loadFunction(void* context, const char* name) {
    return static_cast<platform::OpenGlContext*>(context)->getProcAddress(name);
}

// A .tshader blob around GLSL that does not compile. teserra_shaderc refuses such a shader at build time, so
// the test writes the blob itself to reach the driver's compiler; the SPIR-V only has to be whole words.
std::vector<std::byte> brokenBlob(std::string_view glsl) {
    constexpr std::array<u32, 2> kSpirvWords{0x07230203, 0x00010500};
    return writeShaderBlob(
        {.stage = ShaderStage::Fragment, .spirv = std::as_bytes(std::span(kSpirvWords)), .glsl = glsl});
}

// The vertex-colored triangles of the convention tests, in normalized device coordinates (+Y up): a green
// counter-clockwise one in the top-left corner and a red clockwise one in the top-right corner. With back
// faces culled, only the green one may appear, and at the top (ADR-0024).
constexpr std::array<f32, usize{6} * 7> kWindingVertices{
    -1.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, // counter-clockwise
    -1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, //
    0.0F,  1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, //
    1.0F,  1.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, // clockwise
    1.0F,  0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, //
    0.0F,  1.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, //
};

using Rgba = std::array<u8, 4>;
constexpr Rgba kGreen{0, 255, 0, 255};
constexpr Rgba kBlack{0, 0, 0, 255};

// What draws kWindingVertices into targets of one format, with back faces culled.
class WindingScene {
public:
    WindingScene(Device& device, Format format)
        : m_device(device) {
        m_vertex = *device.createShaderModule({.stage = ShaderStage::Vertex,
                                               .blob = test::shaders::kVertexColorVert,
                                               .debugName = "Winding vertex"});
        m_fragment = *device.createShaderModule({.stage = ShaderStage::Fragment,
                                                 .blob = test::shaders::kVertexColorFrag,
                                                 .debugName = "Winding fragment"});
        constexpr std::array kBuffers{VertexBufferLayout{.stride = 28}};
        constexpr std::array kAttributes{
            VertexAttribute{.location = 0, .format = VertexFormat::Float3},
            VertexAttribute{.location = 1, .format = VertexFormat::Float4, .offset = 12},
        };
        m_pipeline = *device.createGraphicsPipeline({
            .vertexShader = m_vertex,
            .fragmentShader = m_fragment,
            .vertexBuffers = kBuffers,
            .vertexAttributes = kAttributes,
            .raster = {.cullMode = CullMode::Back, .frontFace = FrontFace::CounterClockwise},
            .targets = {.colorFormats = {format}},
            .debugName = "Winding",
        });
        m_vertices = *device.createBuffer(
            {.sizeInBytes = sizeof(kWindingVertices), .usage = BufferUsage::Vertex | BufferUsage::CopyDst});
        device.writeBuffer(m_vertices, 0, std::as_bytes(std::span(kWindingVertices)));
    }
    ~WindingScene() {
        m_device.destroy(m_vertices);
        m_device.destroy(m_pipeline);
        m_device.destroy(m_fragment);
        m_device.destroy(m_vertex);
    }

    WindingScene(const WindingScene&) = delete;
    WindingScene& operator=(const WindingScene&) = delete;
    WindingScene(WindingScene&&) = delete;
    WindingScene& operator=(WindingScene&&) = delete;

    // Draws the triangles in the current render pass.
    void draw(CommandList& cmd) const {
        cmd.bindPipeline(m_pipeline);
        cmd.bindVertexBuffer(0, m_vertices);
        cmd.draw({.vertexCount = 6});
    }

private:
    Device& m_device;
    ShaderModuleHandle m_vertex;
    ShaderModuleHandle m_fragment;
    GraphicsPipelineHandle m_pipeline;
    BufferHandle m_vertices;
};

// Reads the texels of an RGBA8 texture back through RHI calls alone, as a Vulkan backend's conformance run
// would: copyTextureToBuffer into a Readback buffer, recorded after the rendering it reads.
class Readback {
public:
    Readback(Device& device, UVec2 size)
        : m_device(device), m_size(size) {
        m_buffer = *device.createBuffer({.sizeInBytes = u64{size.x} * size.y * 4,
                                         .usage = BufferUsage::CopyDst,
                                         .memory = MemoryLocation::Readback,
                                         .debugName = "Readback"});
    }
    ~Readback() { m_device.destroy(m_buffer); }

    Readback(const Readback&) = delete;
    Readback& operator=(const Readback&) = delete;
    Readback(Readback&&) = delete;
    Readback& operator=(Readback&&) = delete;

    void record(CommandList& cmd, TextureHandle texture) const {
        cmd.copyTextureToBuffer(
            {.buffer = m_buffer, .texture = texture, .width = m_size.x, .height = m_size.y});
    }

    // The texel in column x of row y, row 0 being the top; valid once the copy has completed (waitIdle()).
    [[nodiscard]] Rgba texel(u32 x, u32 y) const {
        const std::span<const std::byte> bytes =
            m_device.map(m_buffer).subspan((usize{y} * m_size.x + x) * 4, 4);
        Rgba rgba{};
        std::memcpy(rgba.data(), bytes.data(), rgba.size());
        return rgba;
    }

private:
    Device& m_device;
    UVec2 m_size;
    BufferHandle m_buffer;
};

// No warnings and no errors, except the driver's performance hints: NVIDIA's says that a readback waits for
// the rendering, which is what these tests want (#921).
void checkNoWarnings(const test::LogCapture& log) {
    for (const test::CapturedLog& record : log.records()) {
        if (record.message.starts_with("OpenGL Performance ")) {
            continue;
        }
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

} // namespace

TEST_CASE("OpenGL backend (GPU): creates a device on the window's context", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    test::LogCapture log;

    auto created = createDevice({.backend = Backend::OpenGL, .enableBackendDebug = true}, gpu.window.get(),
                                std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    CHECK(device.backend() == Backend::OpenGL);
    INFO(device.info().name << " / " << device.info().vendor << " / " << device.info().driver);
    CHECK_FALSE(device.info().name.empty());
    CHECK_THAT(device.info().driver, ContainsSubstring("OpenGL 4."));

    const DeviceLimits minimums{};
    CHECK(device.limits().maxTextureDimension2D >= minimums.maxTextureDimension2D);
    CHECK(device.limits().maxTextureArrayLayers >= minimums.maxTextureArrayLayers);
    CHECK(device.limits().uniformBufferOffsetAlignment <= minimums.uniformBufferOffsetAlignment);
    CHECK(device.limits().maxUniformBufferRange >= minimums.maxUniformBufferRange);
    CHECK(device.limits().maxSamplerAnisotropy >= 1.0F);

    // The test's own function table, to look at the state the device set up.
    platform::OpenGlContext& context = *gpu.window->openGlContext();
    GladGLContext gl{};
    REQUIRE(gladLoadGLContextUserPtr(&gl, &loadFunction, &context) != 0);

    GLint clipOrigin = 0;
    GLint clipDepthMode = 0;
    gl.GetIntegerv(GL_CLIP_ORIGIN, &clipOrigin);
    gl.GetIntegerv(GL_CLIP_DEPTH_MODE, &clipDepthMode);
    CHECK(clipOrigin == GL_UPPER_LEFT);
    CHECK(clipDepthMode == GL_ZERO_TO_ONE);

    log.clear();
    gl.DebugMessageInsert(GL_DEBUG_SOURCE_APPLICATION, GL_DEBUG_TYPE_ERROR, 42, GL_DEBUG_SEVERITY_HIGH, -1,
                          "Inserted by the test");
    bool logged = false;
    for (const test::CapturedLog& record : log.records()) {
        logged = logged || (record.level == LogLevel::Error && record.category == LogCategory::Rhi &&
                            record.message == "OpenGL Error 42 from Application: Inserted by the test");
    }
    CHECK(logged);

    device.beginFrame();
    device.submit(device.acquireCommandList());
    device.endFrame();
    device.waitIdle();
}

TEST_CASE("OpenGL backend (GPU): clears and presents frames", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    const test::LogCapture log;
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);
    Swapchain& swapchain = *device.swapchain();
    REQUIRE(swapchain.format() == Format::Rgba8Srgb);

    for (int frame = 0; frame < 10; ++frame) {
        device.beginFrame();
        const TextureHandle image = swapchain.acquireNextImage();
        REQUIRE_FALSE(image.isNull());
        CommandList& cmd = device.acquireCommandList();
        cmd.pushDebugGroup("Clear");
        cmd.beginRenderPass({.colorAttachments = {{
                                 .texture = image,
                                 .loadOp = LoadOp::Clear,
                                 .clearColor = {0.5F, 0.25F, 1.0F, 1.0F}, // linear
                             }}});
        cmd.endRenderPass();
        cmd.popDebugGroup();
        device.submit(cmd);

        if (frame == 0) {
            // The image holds the sRGB encoding of the linear clear color: 0.5 -> 188, 0.25 -> 137.
            std::array<GLubyte, 4> texel{};
            device.gl().GetTextureSubImage(device.texture(image)->name, 0, 0, 0, 0, 1, 1, 1, GL_RGBA,
                                           GL_UNSIGNED_BYTE, static_cast<GLsizei>(texel.size()),
                                           texel.data());
            CHECK(std::abs(texel[0] - 188) <= 1);
            CHECK(std::abs(texel[1] - 137) <= 1);
            CHECK(texel[2] == 255);
            CHECK(texel[3] == 255);
        }
        swapchain.present();
        device.endFrame();
    }

    // Resizing and minimizing: a new image, then none, then one again.
    swapchain.resize({64, 48});
    CHECK(swapchain.size() == UVec2{64, 48});
    swapchain.resize({0, 0});
    CHECK(swapchain.acquireNextImage().isNull());
    swapchain.resize({320, 200});
    CHECK_FALSE(swapchain.acquireNextImage().isNull());
    device.waitIdle();

    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): texture uploads land top row first", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    const test::LogCapture log;
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);
    const auto readTexels = [&](TextureHandle texture, u32 layer, UVec2 size) {
        std::vector<GLubyte> texels(usize{size.x} * size.y * 4);
        device.gl().GetTextureSubImage(device.texture(texture)->name, 0, 0, 0, static_cast<GLint>(layer),
                                       static_cast<GLsizei>(size.x), static_cast<GLsizei>(size.y), 1, GL_RGBA,
                                       GL_UNSIGNED_BYTE, static_cast<GLsizei>(texels.size()), texels.data());
        return texels;
    };

    SECTION("a 2D texture with padded rows; the top row is row 0") {
        const TextureHandle texture = *device.createTexture(
            {.format = Format::Rgba8Unorm, .width = 2, .height = 3, .debugName = "Rows"});
        // Each row's texels hold their row number; rows are 12 bytes apart, the last 4 are padding (0xEE).
        std::vector<std::byte> data;
        for (u8 row = 0; row < 3; ++row) {
            for (int value = 0; value < 8; ++value) {
                data.push_back(std::byte{row});
            }
            if (row < 2) {
                data.insert(data.end(), 4, std::byte{0xEE});
            }
        }
        device.writeTexture(texture, {.width = 2, .height = 3}, data, 12);

        const std::vector<GLubyte> texels = readTexels(texture, 0, {2, 3});
        for (usize index = 0; index < texels.size(); ++index) {
            INFO("byte " << index);
            CHECK(texels[index] == index / 8); // 8 bytes per row
        }
        device.destroy(texture);
    }
    SECTION("a layer of an array texture, BGRA texels") {
        const TextureHandle texture = *device.createTexture({.dimension = TextureDimension::Tex2DArray,
                                                             .format = Format::Bgra8Unorm,
                                                             .width = 1,
                                                             .height = 1,
                                                             .depthOrLayers = 2,
                                                             .debugName = "Layers"});
        const std::array data{std::byte{10}, std::byte{20}, std::byte{30}, std::byte{40}}; // B, G, R, A
        device.writeTexture(texture, {.arrayLayer = 1, .width = 1, .height = 1}, data);

        CHECK(readTexels(texture, 1, {1, 1}) == std::vector<GLubyte>{30, 20, 10, 40}); // read as RGBA
        device.destroy(texture);
    }

    device.waitIdle();
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): sRGB textures filter in linear space", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    const test::LogCapture log;
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);

    // Black and white texels average to linear 0.5. Mip generation filters like sampling does, so the 1x1
    // level is the reference: the sRGB encoding of 0.5 (188) for an sRGB texture, and 0.5 itself (128) for a
    // linear one, which would also be what a wrongly decoded sRGB texture gives.
    constexpr std::array<u8, 16> kCheckers{0,   0,   0,   255, 255, 255, 255, 255,
                                           255, 255, 255, 255, 0,   0,   0,   255};
    const auto averageOf = [&](Format format) {
        const TextureHandle texture = *device.createTexture(
            {.format = format, .width = 2, .height = 2, .mipLevels = kAllMips, .debugName = "Checkers"});
        device.writeTexture(texture, {.width = 2, .height = 2}, std::as_bytes(std::span(kCheckers)));
        device.generateMipmaps(texture);
        std::array<GLubyte, 4> texel{};
        device.gl().GetTextureSubImage(device.texture(texture)->name, 1, 0, 0, 0, 1, 1, 1, GL_RGBA,
                                       GL_UNSIGNED_BYTE, static_cast<GLsizei>(texel.size()), texel.data());
        device.destroy(texture);
        return texel;
    };

    const std::array<GLubyte, 4> srgb = averageOf(Format::Rgba8Srgb);
    const std::array<GLubyte, 4> linear = averageOf(Format::Rgba8Unorm);
    for (usize channel = 0; channel < 3; ++channel) {
        INFO("channel " << channel);
        CHECK(std::abs(srgb[channel] - 188) <= 2);
        CHECK(std::abs(linear[channel] - 128) <= 1);
    }
    CHECK(srgb[3] == 255);
    CHECK(linear[3] == 255);

    device.waitIdle();
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): depth attachments are cleared and stored", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    const test::LogCapture log;
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);
    const TextureHandle depth = *device.createTexture({.format = Format::Depth32Float,
                                                       .width = 4,
                                                       .height = 4,
                                                       .usage = TextureUsage::DepthStencil,
                                                       .debugName = "Depth"});

    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.beginRenderPass(
        {.depthStencil = {.texture = depth, .depthStoreOp = StoreOp::Store, .clearDepth = 0.25F}});
    cmd.endRenderPass();
    device.submit(cmd);
    device.endFrame();
    device.waitIdle();

    std::array<GLfloat, 16> values{};
    device.gl().GetTextureSubImage(device.texture(depth)->name, 0, 0, 0, 0, 4, 4, 1, GL_DEPTH_COMPONENT,
                                   GL_FLOAT, static_cast<GLsizei>(sizeof(values)), values.data());
    for (const GLfloat value : values) {
        CHECK(value == 0.25F);
    }
    device.destroy(depth);

    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): buffer uploads round trip through readback", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    const test::LogCapture log;
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;

    constexpr usize kSize = 1024;
    std::vector<std::byte> pattern(kSize);
    for (usize i = 0; i < kSize; ++i) {
        pattern[i] = static_cast<std::byte>((i * 7) & 0xFFU);
    }
    const BufferHandle gpuOnly = *device.createBuffer({.sizeInBytes = kSize,
                                                       .usage = BufferUsage::CopySrc | BufferUsage::CopyDst,
                                                       .debugName = "Round trip: GpuOnly"});
    const BufferHandle upload = *device.createBuffer({.sizeInBytes = kSize,
                                                      .usage = BufferUsage::CopySrc,
                                                      .memory = MemoryLocation::Upload,
                                                      .debugName = "Round trip: Upload"});
    const BufferHandle readback = *device.createBuffer({.sizeInBytes = 2 * kSize,
                                                        .usage = BufferUsage::CopyDst,
                                                        .memory = MemoryLocation::Readback,
                                                        .debugName = "Round trip: Readback"});

    device.writeBuffer(gpuOnly, 0, pattern);
    std::ranges::reverse_copy(pattern, device.map(upload).begin());

    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.copyBuffer({.source = gpuOnly, .destination = readback, .size = kSize});
    cmd.copyBuffer({.source = upload, .destination = readback, .destinationOffset = kSize, .size = kSize});
    device.submit(cmd);
    device.endFrame();
    device.waitIdle();

    const std::span<const std::byte> result = device.map(readback);
    REQUIRE(result.size() == 2 * kSize);
    CHECK(std::ranges::equal(result.first(kSize), pattern));
    CHECK(std::ranges::equal(result.last(kSize), std::views::reverse(pattern)));

    device.destroy(gpuOnly);
    device.destroy(upload);
    device.destroy(readback);
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): compiles .tshader blobs and reports driver errors with line numbers",
          "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    const test::LogCapture log;

    const std::span<const std::byte> vertexBlob = test::shaders::kVertexColorVert;
    const std::span<const std::byte> fragmentBlob = test::shaders::kVertexColorFrag;
    const auto vertex = device.createShaderModule(
        {.stage = ShaderStage::Vertex, .blob = vertexBlob, .debugName = "GPU test vertex"});
    const auto fragment = device.createShaderModule(
        {.stage = ShaderStage::Fragment, .blob = fragmentBlob, .debugName = "GPU test fragment"});
    REQUIRE(vertex.has_value());
    REQUIRE(fragment.has_value());
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }

    // An undeclared identifier on line 4.
    const std::vector<std::byte> broken = brokenBlob(R"(#version 450 core
layout(location = 0) out vec4 fragColor;
void main() {
    fragColor = undeclaredColor;
}
)");
    const auto brokenShader = device.createShaderModule(
        {.stage = ShaderStage::Fragment, .blob = broken, .debugName = "GPU test broken"});
    REQUIRE_FALSE(brokenShader.has_value());
    CHECK(brokenShader.error().code == ErrorCode::CompilationFailed);
    const std::string& message = brokenShader.error().message;
    INFO(message);
    CHECK(message.starts_with("Shader module 'GPU test broken' (fragment) failed to compile:\n"));
    // Drivers write the line as "0(4)" (NVIDIA), "0:4:" (Intel, AMD) or "0:4(17)" with the column (Mesa,
    // including llvmpipe on CI runners, #52).
    CHECK((message.find("(4)") != std::string::npos || message.find(":4:") != std::string::npos ||
           message.find(":4(") != std::string::npos));

    device.destroy(*vertex);
    device.destroy(*fragment);
}

TEST_CASE("OpenGL backend (GPU): creates and binds a graphics pipeline", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    const test::LogCapture log;

    const auto vertex = device.createShaderModule({.stage = ShaderStage::Vertex,
                                                   .blob = test::shaders::kVertexColorVert,
                                                   .debugName = "GPU pipeline vertex"});
    const auto fragment = device.createShaderModule({.stage = ShaderStage::Fragment,
                                                     .blob = test::shaders::kVertexColorFrag,
                                                     .debugName = "GPU pipeline fragment"});
    REQUIRE(vertex.has_value());
    REQUIRE(fragment.has_value());

    constexpr std::array kBuffers{VertexBufferLayout{.stride = 28}};
    constexpr std::array kAttributes{
        VertexAttribute{.location = 0, .format = VertexFormat::Float3},
        VertexAttribute{.location = 1, .format = VertexFormat::Float4, .offset = 12},
    };
    const auto pipeline = device.createGraphicsPipeline({
        .vertexShader = *vertex,
        .fragmentShader = *fragment,
        .vertexBuffers = kBuffers,
        .vertexAttributes = kAttributes,
        .raster = {.cullMode = CullMode::Back},
        .colorBlend = {{.enabled = true,
                        .srcColor = BlendFactor::SrcAlpha,
                        .dstColor = BlendFactor::OneMinusSrcAlpha}},
        .targets = {.colorFormats = {device.swapchain()->format()}},
        .debugName = "GPU pipeline",
    });
    REQUIRE(pipeline.has_value());

    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.beginRenderPass({.colorAttachments = {{.texture = device.swapchain()->acquireNextImage()}}});
    cmd.bindPipeline(*pipeline);
    cmd.bindPipeline(*pipeline);
    cmd.endRenderPass();
    device.submit(cmd);
    device.endFrame();
    device.waitIdle();

    device.destroy(*pipeline);
    device.destroy(*vertex);
    device.destroy(*fragment);
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): rendered, sampled and read back, row 0 is the top and front faces are "
          "counter-clockwise",
          "[rhi_opengl][gpu][conventions]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    // Only RHI calls from here on: the Vulkan backend will pass the same test.
    Device& device = **created;
    const test::LogCapture log;
    constexpr UVec2 kSize{8, 8};
    constexpr Format kFormat = Format::Rgba8Unorm;
    {
        const WindingScene winding(device, kFormat);
        const TextureHandle rendered = *device.createTexture(
            {.format = kFormat,
             .width = kSize.x,
             .height = kSize.y,
             .usage = TextureUsage::RenderTarget | TextureUsage::Sampled | TextureUsage::CopySrc,
             .debugName = "Rendered"});
        const TextureHandle resampled =
            *device.createTexture({.format = kFormat,
                                   .width = kSize.x,
                                   .height = kSize.y,
                                   .usage = TextureUsage::RenderTarget | TextureUsage::CopySrc,
                                   .debugName = "Resampled"});

        // A triangle over the whole target that copies `rendered` texel for texel: UV (0, 0) is its top-left
        // texel.
        const ShaderModuleHandle vertex = *device.createShaderModule({.stage = ShaderStage::Vertex,
                                                                      .blob = test::shaders::kSampledVert,
                                                                      .debugName = "Sampled vertex"});
        const ShaderModuleHandle fragment = *device.createShaderModule({.stage = ShaderStage::Fragment,
                                                                        .blob = test::shaders::kSampledFrag,
                                                                        .debugName = "Sampled fragment"});
        constexpr std::array kEntries{BindGroupLayoutEntry{
            .binding = 0, .type = BindingType::SampledTexture, .visibility = ShaderStage::Fragment}};
        const BindGroupLayoutHandle materialLayout = *device.createBindGroupLayout({.entries = kEntries});
        const std::array groups{BindGroupLayoutHandle{}, BindGroupLayoutHandle{}, materialLayout};
        const PipelineLayoutHandle layout = *device.createPipelineLayout({.groups = groups});
        const GraphicsPipelineHandle copy = *device.createGraphicsPipeline({
            .vertexShader = vertex,
            .fragmentShader = fragment,
            .layout = layout,
            .targets = {.colorFormats = {kFormat}},
            .debugName = "Copy",
        });
        const SamplerHandle nearest =
            *device.createSampler({.minFilter = Filter::Nearest, .magFilter = Filter::Nearest});
        const std::array resources{BindGroupEntry{.binding = 0, .texture = rendered, .sampler = nearest}};
        const BindGroupHandle group =
            *device.createBindGroup({.layout = materialLayout, .entries = resources});

        const Readback renderedTexels(device, kSize);
        const Readback resampledTexels(device, kSize);
        device.beginFrame();
        CommandList& cmd = device.acquireCommandList();
        cmd.beginRenderPass({.colorAttachments = {{.texture = rendered, .loadOp = LoadOp::Clear}}});
        winding.draw(cmd);
        cmd.endRenderPass();
        renderedTexels.record(cmd, rendered);
        // The next pass samples what the last one rendered. The RHI has no barrier call: backends order such
        // hazards themselves (docs/architecture/rhi.md#synchronization-and-frames-in-flight).
        cmd.beginRenderPass({.colorAttachments = {{.texture = resampled, .loadOp = LoadOp::Clear}}});
        cmd.bindPipeline(copy);
        cmd.bindGroup(kMaterialGroup, group);
        cmd.draw({.vertexCount = 3});
        cmd.endRenderPass();
        resampledTexels.record(cmd, resampled);
        device.submit(cmd);
        device.endFrame();
        device.waitIdle();

        const std::array readbacks{std::pair{"rendered", &renderedTexels},
                                   std::pair{"rendered, sampled and rendered again", &resampledTexels}};
        for (const auto& [name, texels] : readbacks) {
            INFO(name);
            CHECK(texels->texel(0, 0) == kGreen); // the counter-clockwise triangle, in row 0
            CHECK(texels->texel(1, 1) == kGreen);
            CHECK(texels->texel(0, 2) == kGreen);
            CHECK(texels->texel(kSize.x - 1, 0) == kBlack); // the clockwise one is culled
            CHECK(texels->texel(0, kSize.y - 1) == kBlack); // nothing at the bottom
        }

        device.destroy(group);
        device.destroy(nearest);
        device.destroy(copy);
        device.destroy(layout);
        device.destroy(materialLayout);
        device.destroy(fragment);
        device.destroy(vertex);
        device.destroy(resampled);
        device.destroy(rendered);
    }
    checkNoWarnings(log);
}

TEST_CASE("OpenGL backend (GPU): the swapchain image keeps row 0 at the top until present() flips it",
          "[rhi_opengl][gpu][conventions]") {
    // The window itself cannot be checked here: drivers leave the pixels of a hidden window undefined. The
    // swapchain image is read back like any texture, the flip of present() is checked against the fake driver
    // (opengl_swapchain_test.cpp), and the window by eye
    // (docs/guides/testing-strategy.md#gpu-integration-tests).
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    const test::LogCapture log;
    Swapchain& swapchain = *device.swapchain();
    const UVec2 size = swapchain.size();
    {
        const WindingScene winding(device, swapchain.format());
        const Readback presented(device, size);
        device.beginFrame();
        const TextureHandle image = swapchain.acquireNextImage();
        CommandList& cmd = device.acquireCommandList();
        cmd.beginRenderPass({.colorAttachments = {{.texture = image, .loadOp = LoadOp::Clear}}});
        winding.draw(cmd);
        cmd.endRenderPass();
        presented.record(cmd, image);
        device.submit(cmd);
        swapchain.present();
        device.endFrame();
        device.waitIdle();

        // Green and black are the same in sRGB and linear values.
        CHECK(presented.texel(4, 4) == kGreen);          // the image's top-left corner
        CHECK(presented.texel(size.x - 5, 4) == kBlack); // the clockwise triangle is culled
        CHECK(presented.texel(4, size.y - 5) == kBlack); // nothing at the bottom
    }
    checkNoWarnings(log);
}

TEST_CASE("OpenGL backend (GPU): bind groups at sets 0, 2 and 3 reach the shader", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);
    const test::LogCapture log;

    // The shader source declares (set, binding); the blob's GLSL and the backend agree on the GL index.
    const auto vertex = device.createShaderModule(
        {.stage = ShaderStage::Vertex, .blob = test::shaders::kBindingSetsVert, .debugName = "Sets vertex"});
    const auto fragment = device.createShaderModule({.stage = ShaderStage::Fragment,
                                                     .blob = test::shaders::kBindingSetsFrag,
                                                     .debugName = "Sets fragment"});
    REQUIRE(vertex.has_value());
    REQUIRE(fragment.has_value());
    constexpr std::array kFrameEntries{
        BindGroupLayoutEntry{.binding = 0, .visibility = ShaderStage::Fragment}};
    constexpr std::array kMaterialEntries{
        BindGroupLayoutEntry{.binding = 0, .visibility = ShaderStage::Fragment},
        BindGroupLayoutEntry{.binding = 1, .visibility = ShaderStage::Fragment},
    };
    constexpr std::array kDrawEntries{
        BindGroupLayoutEntry{.binding = 0, .visibility = ShaderStage::Fragment, .hasDynamicOffset = true}};
    const BindGroupLayoutHandle frameLayout = *device.createBindGroupLayout({.entries = kFrameEntries});
    const BindGroupLayoutHandle materialLayout = *device.createBindGroupLayout({.entries = kMaterialEntries});
    const BindGroupLayoutHandle drawLayout = *device.createBindGroupLayout({.entries = kDrawEntries});
    const std::array groups{frameLayout, BindGroupLayoutHandle{}, materialLayout, drawLayout};
    const PipelineLayoutHandle layout = *device.createPipelineLayout({.groups = groups});
    const auto pipeline = device.createGraphicsPipeline({
        .vertexShader = *vertex,
        .fragmentShader = *fragment,
        .layout = layout,
        .targets = {.colorFormats = {Format::Rgba8Unorm}},
        .debugName = "Sets",
    });
    REQUIRE(pipeline.has_value());

    // The spike's check (#36): the linked program's blocks sit at flatBinding(set, binding).
    const GladGLContext& gl = device.gl();
    const GLuint program = device.pipeline(*pipeline)->program;
    const auto blockBinding = [&](const char* name) {
        const GLuint index = gl.GetProgramResourceIndex(program, GL_UNIFORM_BLOCK, name);
        const GLenum property = GL_BUFFER_BINDING;
        GLint binding = -1;
        gl.GetProgramResourceiv(program, GL_UNIFORM_BLOCK, index, 1, &property, 1, nullptr, &binding);
        return binding;
    };
    CHECK(blockBinding("Frame") == static_cast<GLint>(flatBinding(0, 0)));
    CHECK(blockBinding("Material") == 16);
    CHECK(blockBinding("MaterialExtra") == 17);
    CHECK(blockBinding("Draw") == 24);

    // One vec4 per slot, each slot at the device's uniform buffer offset alignment: red, green, blue, and two
    // alphas that the draws pick with their dynamic offset.
    const u32 slot = device.limits().uniformBufferOffsetAlignment;
    const std::array<std::array<f32, 4>, 5> values{{
        {0.2F, 0.0F, 0.0F, 0.0F},
        {0.0F, 0.4F, 0.0F, 0.0F},
        {0.0F, 0.0F, 0.6F, 0.0F},
        {0.0F, 0.0F, 0.0F, 0.25F},
        {0.0F, 0.0F, 0.0F, 0.75F},
    }};
    const BufferHandle uniforms = *device.createBuffer({.sizeInBytes = u64{slot} * values.size(),
                                                        .usage = BufferUsage::Uniform | BufferUsage::CopyDst,
                                                        .debugName = "Sets uniforms"});
    for (usize i = 0; i < values.size(); ++i) {
        device.writeBuffer(uniforms, u64{slot} * i, std::as_bytes(std::span(values[i])));
    }
    const auto range = [&](u32 index) {
        return BufferBinding{.buffer = uniforms, .offset = u64{slot} * index, .size = 16};
    };
    const std::array frameResources{BindGroupEntry{.binding = 0, .buffer = range(0)}};
    const std::array materialResources{BindGroupEntry{.binding = 0, .buffer = range(1)},
                                       BindGroupEntry{.binding = 1, .buffer = range(2)}};
    const std::array drawResources{BindGroupEntry{.binding = 0, .buffer = range(3)}};
    const BindGroupHandle frameGroup =
        *device.createBindGroup({.layout = frameLayout, .entries = frameResources});
    const BindGroupHandle materialGroup =
        *device.createBindGroup({.layout = materialLayout, .entries = materialResources});
    const BindGroupHandle drawGroup =
        *device.createBindGroup({.layout = drawLayout, .entries = drawResources});

    // The left half with the first alpha, the right half with the second.
    constexpr UVec2 kSize{64, 32};
    const TextureHandle target =
        device.createTexture2D(Format::Rgba8Unorm, kSize, TextureUsage::RenderTarget, "Sets target");
    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.beginRenderPass({.colorAttachments = {{.texture = target, .loadOp = LoadOp::Clear}}});
    cmd.bindPipeline(*pipeline);
    cmd.bindGroup(kFrameGroup, frameGroup);
    cmd.bindGroup(kMaterialGroup, materialGroup);
    const std::array firstAlpha{u32{0}};
    const std::array secondAlpha{slot};
    cmd.setScissor({.width = kSize.x / 2, .height = kSize.y});
    cmd.bindGroup(kDrawGroup, drawGroup, firstAlpha);
    cmd.draw({.vertexCount = 3});
    cmd.setScissor({.x = kSize.x / 2, .width = kSize.x / 2, .height = kSize.y});
    cmd.bindGroup(kDrawGroup, drawGroup, secondAlpha);
    cmd.draw({.vertexCount = 3});
    cmd.endRenderPass();
    device.submit(cmd);
    device.endFrame();

    const auto texel = [&](u32 x, u32 y) {
        std::array<GLubyte, 4> rgba{};
        gl.GetTextureSubImage(device.texture(target)->name, 0, static_cast<GLint>(x), static_cast<GLint>(y),
                              0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, static_cast<GLsizei>(rgba.size()),
                              rgba.data());
        return rgba;
    };
    const auto near = [](const std::array<GLubyte, 4>& actual, const std::array<int, 4>& expected) {
        for (usize i = 0; i < actual.size(); ++i) {
            if (std::abs(actual[i] - expected[i]) > 1) {
                return false;
            }
        }
        return true;
    };
    const std::array<GLubyte, 4> left = texel(8, 16);
    const std::array<GLubyte, 4> right = texel(kSize.x - 8, 16);
    INFO(std::format("left {} {} {} {}, right {} {} {} {}", left[0], left[1], left[2], left[3], right[0],
                     right[1], right[2], right[3]));
    CHECK(near(left, {51, 102, 153, 64}));   // 0.2, 0.4, 0.6, 0.25
    CHECK(near(right, {51, 102, 153, 191})); // 0.2, 0.4, 0.6, 0.75
    device.waitIdle();

    device.releaseTexture(target);
    device.destroy(drawGroup);
    device.destroy(materialGroup);
    device.destroy(frameGroup);
    device.destroy(uniforms);
    device.destroy(*pipeline);
    device.destroy(layout);
    device.destroy(drawLayout);
    device.destroy(materialLayout);
    device.destroy(frameLayout);
    device.destroy(*vertex);
    device.destroy(*fragment);
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): a storage buffer at set 2 reaches the shader", "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);
    const test::LogCapture log;

    // GL guarantees 8 storage buffer bindings; the shader's block is at flatBinding(2, 1). A driver with
    // fewer refuses the shader (and the layout, which the engine reports as Unsupported).
    GLint bindings = 0;
    device.gl().GetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &bindings);
    const u32 needed = flatBinding(2, 1) + 1;
    if (static_cast<u32>(bindings) < needed) {
        SKIP("The driver has " << bindings << " storage buffer bindings, this test needs " << needed);
    }

    const auto vertex = device.createShaderModule({.stage = ShaderStage::Vertex,
                                                   .blob = test::shaders::kBindingSetsVert,
                                                   .debugName = "Storage vertex"});
    const auto fragment = device.createShaderModule({.stage = ShaderStage::Fragment,
                                                     .blob = test::shaders::kStorageFrag,
                                                     .debugName = "Storage fragment"});
    REQUIRE(vertex.has_value());
    INFO((fragment ? std::string{} : std::string{fragment.error().message}));
    REQUIRE(fragment.has_value());
    constexpr std::array kEntries{BindGroupLayoutEntry{
        .binding = 1, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Fragment}};
    const BindGroupLayoutHandle materialLayout = *device.createBindGroupLayout({.entries = kEntries});
    const std::array groups{BindGroupLayoutHandle{}, BindGroupLayoutHandle{}, materialLayout};
    const auto layout = device.createPipelineLayout({.groups = groups});
    REQUIRE(layout.has_value());
    const auto pipeline = device.createGraphicsPipeline({
        .vertexShader = *vertex,
        .fragmentShader = *fragment,
        .layout = *layout,
        .targets = {.colorFormats = {Format::Rgba8Unorm}},
        .debugName = "Storage",
    });
    REQUIRE(pipeline.has_value());

    // The palette starts one alignment into the buffer, so the bind group's offset is applied too.
    const u64 offset = device.limits().storageBufferOffsetAlignment;
    const std::array<std::array<f32, 4>, 2> palette{{{0.2F, 0.4F, 0.6F, 1.0F}, {0.8F, 0.0F, 0.4F, 0.5F}}};
    const BufferHandle buffer = *device.createBuffer({.sizeInBytes = offset + sizeof(palette),
                                                      .usage = BufferUsage::Storage | BufferUsage::CopyDst,
                                                      .debugName = "Palette"});
    device.writeBuffer(buffer, offset, std::as_bytes(std::span(palette)));
    const std::array resources{BindGroupEntry{.binding = 1, .buffer = {.buffer = buffer, .offset = offset}}};
    const BindGroupHandle group = *device.createBindGroup({.layout = materialLayout, .entries = resources});

    constexpr UVec2 kSize{64, 32};
    const TextureHandle target =
        device.createTexture2D(Format::Rgba8Unorm, kSize, TextureUsage::RenderTarget, "Storage target");
    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.beginRenderPass({.colorAttachments = {{.texture = target, .loadOp = LoadOp::Clear}}});
    cmd.bindPipeline(*pipeline);
    cmd.bindGroup(kMaterialGroup, group);
    cmd.draw({.vertexCount = 3});
    cmd.endRenderPass();
    device.submit(cmd);
    device.endFrame();

    const GladGLContext& gl = device.gl();
    const auto texel = [&](u32 x, u32 y) {
        std::array<GLubyte, 4> rgba{};
        gl.GetTextureSubImage(device.texture(target)->name, 0, static_cast<GLint>(x), static_cast<GLint>(y),
                              0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, static_cast<GLsizei>(rgba.size()),
                              rgba.data());
        return std::array<int, 4>{rgba[0], rgba[1], rgba[2], rgba[3]};
    };
    const auto near = [](const std::array<int, 4>& actual, const std::array<int, 4>& expected) {
        for (usize i = 0; i < actual.size(); ++i) {
            if (std::abs(actual[i] - expected[i]) > 1) {
                return false;
            }
        }
        return true;
    };
    const std::array<int, 4> left = texel(8, 16);
    const std::array<int, 4> right = texel(kSize.x - 8, 16);
    INFO(std::format("left {} {} {} {}, right {} {} {} {}", left[0], left[1], left[2], left[3], right[0],
                     right[1], right[2], right[3]));
    CHECK(near(left, {51, 102, 153, 255})); // 0.2, 0.4, 0.6, 1.0
    CHECK(near(right, {204, 0, 102, 128})); // 0.8, 0.0, 0.4, 0.5
    device.waitIdle();

    device.releaseTexture(target);
    device.destroy(group);
    device.destroy(buffer);
    device.destroy(*pipeline);
    device.destroy(*layout);
    device.destroy(materialLayout);
    device.destroy(*vertex);
    device.destroy(*fragment);
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): a dispatch reads the arguments and values that an earlier one wrote",
          "[rhi_opengl][gpu][compute]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    const test::LogCapture log;

    // The first dispatch writes the arguments of the second, which scales half of the values: the other
    // half staying zero shows that the second read the written arguments, not a full dispatch.
    constexpr u32 kWorkgroups = 2;
    constexpr u32 kFactor = 3;
    constexpr u32 kCount = 4 * 64;
    std::vector<u32> values(kCount);
    for (u32 i = 0; i < kCount; ++i) {
        values[i] = i + 1;
    }
    const auto argumentsShader = device.createShaderModule({.stage = ShaderStage::Compute,
                                                            .blob = test::shaders::kComputeArgumentsComp,
                                                            .debugName = "Arguments"});
    const auto scaleShader = device.createShaderModule(
        {.stage = ShaderStage::Compute, .blob = test::shaders::kComputeScaleComp, .debugName = "Scale"});
    INFO((argumentsShader ? std::string{} : std::string{argumentsShader.error().message}));
    INFO((scaleShader ? std::string{} : std::string{scaleShader.error().message}));
    REQUIRE(argumentsShader.has_value());
    REQUIRE(scaleShader.has_value());
    constexpr std::array kEntries{
        BindGroupLayoutEntry{
            .binding = 0, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
        BindGroupLayoutEntry{
            .binding = 1, .type = BindingType::ReadWriteStorageBuffer, .visibility = ShaderStage::Compute},
    };
    const BindGroupLayoutHandle groupLayout = *device.createBindGroupLayout({.entries = kEntries});
    const PipelineLayoutHandle layout =
        *device.createPipelineLayout({.groups = std::array{groupLayout},
                                      .pushConstants = {.size = 8, .visibility = ShaderStage::Compute}});
    const auto argumentsPipeline = device.createComputePipeline(
        {.shader = *argumentsShader, .layout = layout, .debugName = "Arguments"});
    const auto scalePipeline =
        device.createComputePipeline({.shader = *scaleShader, .layout = layout, .debugName = "Scale"});
    REQUIRE(argumentsPipeline.has_value());
    REQUIRE(scalePipeline.has_value());

    constexpr u64 kBytes = u64{kCount} * sizeof(u32);
    const BufferHandle source = *device.createBuffer(
        {.sizeInBytes = kBytes, .usage = BufferUsage::Storage | BufferUsage::CopyDst, .debugName = "Source"});
    const BufferHandle target =
        *device.createBuffer({.sizeInBytes = kBytes,
                              .usage = BufferUsage::Storage | BufferUsage::CopySrc | BufferUsage::CopyDst,
                              .debugName = "Target"});
    const BufferHandle arguments = *device.createBuffer(
        {.sizeInBytes = 16, .usage = BufferUsage::Storage | BufferUsage::Indirect, .debugName = "Arguments"});
    const BufferHandle readback = *device.createBuffer({.sizeInBytes = kBytes,
                                                        .usage = BufferUsage::CopyDst,
                                                        .memory = MemoryLocation::Readback,
                                                        .debugName = "Compute readback"});
    device.writeBuffer(source, 0, std::as_bytes(std::span(values)));
    const std::vector<u32> zeros(kCount);
    device.writeBuffer(target, 0, std::as_bytes(std::span(zeros)));
    const std::array argumentResources{BindGroupEntry{.binding = 0, .buffer = {.buffer = source}},
                                       BindGroupEntry{.binding = 1, .buffer = {.buffer = arguments}}};
    const std::array scaleResources{BindGroupEntry{.binding = 0, .buffer = {.buffer = source}},
                                    BindGroupEntry{.binding = 1, .buffer = {.buffer = target}}};
    const BindGroupHandle argumentGroup =
        *device.createBindGroup({.layout = groupLayout, .entries = argumentResources});
    const BindGroupHandle scaleGroup =
        *device.createBindGroup({.layout = groupLayout, .entries = scaleResources});

    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.beginComputePass();
    cmd.bindPipeline(*argumentsPipeline);
    cmd.pushConstants(std::array{kWorkgroups, kFactor});
    cmd.bindGroup(0, argumentGroup);
    cmd.dispatch({});
    cmd.bindPipeline(*scalePipeline);
    cmd.bindGroup(0, scaleGroup);
    cmd.dispatchIndirect({.buffer = arguments});
    cmd.endComputePass();
    cmd.copyBuffer({.source = target, .destination = readback, .size = kBytes});
    device.submit(cmd);
    device.endFrame();
    device.waitIdle();

    std::vector<u32> result(kCount);
    std::memcpy(result.data(), device.map(readback).data(), kBytes);
    u32 wrong = 0;
    for (u32 i = 0; i < kCount; ++i) {
        const u32 expected = i < kWorkgroups * 64 ? values[i] * kFactor : 0;
        if (result[i] != expected && wrong++ < 5) {
            FAIL_CHECK(std::format("value {}: {} instead of {}", i, result[i], expected));
        }
    }
    CHECK(wrong == 0);

    device.destroy(readback);
    device.destroy(scaleGroup);
    device.destroy(argumentGroup);
    device.destroy(arguments);
    device.destroy(target);
    device.destroy(source);
    device.destroy(*scalePipeline);
    device.destroy(*argumentsPipeline);
    device.destroy(layout);
    device.destroy(groupLayout);
    device.destroy(*scaleShader);
    device.destroy(*argumentsShader);
    checkNoWarnings(log);
}

TEST_CASE("OpenGL backend (GPU): textures are sampled through bind groups, nearest or linear",
          "[rhi_opengl][gpu]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    auto& device = static_cast<opengl::GlDevice&>(**created);
    const test::LogCapture log;

    const auto vertex = device.createShaderModule(
        {.stage = ShaderStage::Vertex, .blob = test::shaders::kSampledVert, .debugName = "Sampled vertex"});
    const auto fragment = device.createShaderModule({.stage = ShaderStage::Fragment,
                                                     .blob = test::shaders::kSampledFrag,
                                                     .debugName = "Sampled fragment"});
    REQUIRE(vertex.has_value());
    REQUIRE(fragment.has_value());
    constexpr std::array kEntries{BindGroupLayoutEntry{
        .binding = 0, .type = BindingType::SampledTexture, .visibility = ShaderStage::Fragment}};
    const BindGroupLayoutHandle materialLayout = *device.createBindGroupLayout({.entries = kEntries});
    const std::array groups{BindGroupLayoutHandle{}, BindGroupLayoutHandle{}, materialLayout};
    const PipelineLayoutHandle layout = *device.createPipelineLayout({.groups = groups});
    const auto pipeline = device.createGraphicsPipeline({
        .vertexShader = *vertex,
        .fragmentShader = *fragment,
        .layout = layout,
        .targets = {.colorFormats = {Format::Rgba8Unorm}},
        .debugName = "Sampled",
    });
    REQUIRE(pipeline.has_value());

    // A 2x2 texture, top row first: red, green / blue, white. Unorm, so filtering mixes the stored values.
    const TextureHandle texture = *device.createTexture(
        {.format = Format::Rgba8Unorm, .width = 2, .height = 2, .debugName = "Quadrants"});
    constexpr std::array<u8, 16> kTexels{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    device.writeTexture(texture, {.width = 2, .height = 2}, std::as_bytes(std::span(kTexels)));
    const SamplerHandle nearest = *device.createSampler(
        {.minFilter = Filter::Nearest, .magFilter = Filter::Nearest, .debugName = "Nearest"});
    const SamplerHandle linear = *device.createSampler({.debugName = "Linear"});
    const std::array nearestResources{BindGroupEntry{.binding = 0, .texture = texture, .sampler = nearest}};
    const std::array linearResources{BindGroupEntry{.binding = 0, .texture = texture, .sampler = linear}};
    const BindGroupHandle nearestGroup =
        *device.createBindGroup({.layout = materialLayout, .entries = nearestResources});
    const BindGroupHandle linearGroup =
        *device.createBindGroup({.layout = materialLayout, .entries = linearResources});

    // Draws the texture magnified to 4x4 texels and reads them back, top row first.
    constexpr UVec2 kSize{4, 4};
    const TextureHandle target =
        device.createTexture2D(Format::Rgba8Unorm, kSize, TextureUsage::RenderTarget, "Sampled target");
    const auto drawWith = [&](BindGroupHandle group) {
        device.beginFrame();
        CommandList& cmd = device.acquireCommandList();
        cmd.beginRenderPass({.colorAttachments = {{.texture = target, .loadOp = LoadOp::Clear}}});
        cmd.bindPipeline(*pipeline);
        cmd.bindGroup(kMaterialGroup, group);
        cmd.draw({.vertexCount = 3});
        cmd.endRenderPass();
        device.submit(cmd);
        device.endFrame();
        std::array<GLubyte, usize{kSize.x} * kSize.y * 4> texels{};
        device.gl().GetTextureSubImage(device.texture(target)->name, 0, 0, 0, 0,
                                       static_cast<GLsizei>(kSize.x), static_cast<GLsizei>(kSize.y), 1,
                                       GL_RGBA, GL_UNSIGNED_BYTE, static_cast<GLsizei>(texels.size()),
                                       texels.data());
        return texels;
    };
    const auto rgb = [&](const auto& texels, u32 x, u32 y) {
        const usize index = (usize{y} * kSize.x + x) * 4;
        return std::array<int, 3>{texels[index], texels[index + 1], texels[index + 2]};
    };
    const auto near = [](const std::array<int, 3>& actual, const std::array<int, 3>& expected) {
        for (usize i = 0; i < actual.size(); ++i) {
            if (std::abs(actual[i] - expected[i]) > 2) {
                return false;
            }
        }
        return true;
    };

    SECTION("nearest: each texel of the texture covers a 2x2 quadrant, red at row 0, column 0") {
        const auto texels = drawWith(nearestGroup);
        CHECK(rgb(texels, 0, 0) == std::array{255, 0, 0});
        CHECK(rgb(texels, 1, 1) == std::array{255, 0, 0});
        CHECK(rgb(texels, 3, 0) == std::array{0, 255, 0});
        CHECK(rgb(texels, 0, 3) == std::array{0, 0, 255});
        CHECK(rgb(texels, 3, 3) == std::array{255, 255, 255});
    }
    SECTION("linear: the corners clamp to their texel, the inner texels mix all four") {
        const auto texels = drawWith(linearGroup);
        CHECK(rgb(texels, 0, 0) == std::array{255, 0, 0});
        CHECK(rgb(texels, 3, 3) == std::array{255, 255, 255});
        // Texel (1, 1) samples 1/4 texel from the red one's center: 9/16 red, 3/16 green and blue, 1/16
        // white.
        const std::array<int, 3> inner = rgb(texels, 1, 1);
        INFO(std::format("texel (1, 1): {} {} {}", inner[0], inner[1], inner[2]));
        CHECK(near(inner, {159, 64, 64}));
    }

    device.waitIdle();
    device.releaseTexture(target);
    device.destroy(linearGroup);
    device.destroy(nearestGroup);
    device.destroy(linear);
    device.destroy(nearest);
    device.destroy(texture);
    device.destroy(*pipeline);
    device.destroy(layout);
    device.destroy(materialLayout);
    device.destroy(*vertex);
    device.destroy(*fragment);
    for (const test::CapturedLog& record : log.records()) {
        INFO(record.message);
        CHECK(record.level < LogLevel::Warn);
    }
}

TEST_CASE("OpenGL backend (GPU): gl_InstanceIndex counts from the draw's first instance",
          "[rhi_opengl][gpu][conventions]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    const test::LogCapture log;
    constexpr UVec2 kSize{4, 4};
    constexpr Format kFormat = Format::Rgba8Unorm;

    // The compiled shader takes gl_BaseInstanceARB where the driver has GL_ARB_shader_draw_parameters.
    // The hand-written one is what SPIRV-Cross emits without it: the uniform the backend sets (#185).
    constexpr std::string_view kUniformPath = R"(#version 450
uniform int SPIRV_Cross_BaseInstance;
layout(location = 0) flat out int vInstance;
void main() {
    vInstance = gl_InstanceID + SPIRV_Cross_BaseInstance;
    const vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static constexpr std::array<u32, 2> kSpirvWords{0x07230203, 0x00010500}; // not read by OpenGL
    const std::vector<std::byte> uniformBlob = writeShaderBlob(
        {.stage = ShaderStage::Vertex, .spirv = std::as_bytes(std::span(kSpirvWords)), .glsl = kUniformPath});
    const std::array vertexShaders{
        std::pair{"compiled .tshader", *device.createShaderModule({.stage = ShaderStage::Vertex,
                                                                   .blob = test::shaders::kInstanceIndexVert,
                                                                   .debugName = "Instance index vertex"})},
        std::pair{"uniform fallback", *device.createShaderModule({.stage = ShaderStage::Vertex,
                                                                  .blob = uniformBlob,
                                                                  .debugName = "Uniform base instance"})},
    };
    const ShaderModuleHandle fragment = *device.createShaderModule({.stage = ShaderStage::Fragment,
                                                                    .blob = test::shaders::kInstanceIndexFrag,
                                                                    .debugName = "Instance index fragment"});
    for (const auto& [name, vertex] : vertexShaders) {
        INFO(name);
        const GraphicsPipelineHandle pipeline = *device.createGraphicsPipeline({
            .vertexShader = vertex,
            .fragmentShader = fragment,
            .targets = {.colorFormats = {kFormat}},
            .debugName = "Instance index",
        });
        // Three draws, each into its own target: first instance 3, then 5, then 0 again.
        constexpr std::array<u32, 3> kFirstInstances{3, 5, 0};
        std::vector<TextureHandle> targets;
        std::vector<std::unique_ptr<Readback>> readbacks;
        device.beginFrame();
        CommandList& cmd = device.acquireCommandList();
        for (const u32 first : kFirstInstances) {
            targets.push_back(
                *device.createTexture({.format = kFormat,
                                       .width = kSize.x,
                                       .height = kSize.y,
                                       .usage = TextureUsage::RenderTarget | TextureUsage::CopySrc}));
            readbacks.push_back(std::make_unique<Readback>(device, kSize));
            cmd.beginRenderPass({.colorAttachments = {{.texture = targets.back(), .loadOp = LoadOp::Clear}}});
            cmd.bindPipeline(pipeline);
            cmd.draw({.vertexCount = 3, .firstInstance = first});
            cmd.endRenderPass();
            readbacks.back()->record(cmd, targets.back());
        }
        device.submit(cmd);
        device.endFrame();
        device.waitIdle();

        for (usize i = 0; i < kFirstInstances.size(); ++i) {
            INFO("first instance " << kFirstInstances[i]);
            CHECK(readbacks[i]->texel(1, 1)[0] == kFirstInstances[i]);
        }
        readbacks.clear();
        for (const TextureHandle target : targets) {
            device.destroy(target);
        }
        device.destroy(pipeline);
        device.destroy(vertex);
    }
    device.destroy(fragment);
    checkNoWarnings(log);
}

TEST_CASE("OpenGL backend (GPU): push constants reach both stages, also after the ring wraps around",
          "[rhi_opengl][gpu][push_constants]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created =
        createDevice({.backend = Backend::OpenGL, .enableValidation = true, .enableBackendDebug = true},
                     gpu.window.get(), std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    const test::LogCapture log;
    constexpr UVec2 kSize{128, 64};
    constexpr Format kFormat = Format::Rgba8Unorm;

    // The same blobs a Vulkan backend would take: the GLSL in them reads the block at kPushConstantBinding.
    const ShaderModuleHandle vertex = *device.createShaderModule({.stage = ShaderStage::Vertex,
                                                                  .blob = test::shaders::kPushConstantsVert,
                                                                  .debugName = "Push constants vertex"});
    const ShaderModuleHandle fragment = *device.createShaderModule({.stage = ShaderStage::Fragment,
                                                                    .blob = test::shaders::kPushConstantsFrag,
                                                                    .debugName = "Push constants fragment"});
    const PipelineLayoutHandle layout =
        *device.createPipelineLayout({.pushConstants = {.size = 32}, .debugName = "Push constants"});
    const GraphicsPipelineHandle pipeline = *device.createGraphicsPipeline({
        .vertexShader = vertex,
        .fragmentShader = fragment,
        .layout = layout,
        .targets = {.colorFormats = {kFormat}},
        .debugName = "Push constants",
    });
    const TextureHandle target =
        *device.createTexture({.format = kFormat,
                               .width = kSize.x,
                               .height = kSize.y,
                               .usage = TextureUsage::RenderTarget | TextureUsage::CopySrc});
    const Readback readback(device, kSize);

    // One draw per texel, each with its own color, through more slots than the backend's 64 KiB ring holds at
    // the driver's offset alignment. The tint is written once and lasts for every draw; its zero blue proves
    // that the fragment stage reads the block too.
    const u32 draws =
        std::min(kSize.x * kSize.y, (64 * 1024 / device.limits().uniformBufferOffsetAlignment) + 64);
    const auto colorOf = [](u32 i) {
        const u32 low = i % 256;
        const u32 high = i / 256;
        return std::array{static_cast<f32>(low) / 255.0F, static_cast<f32>(high) / 255.0F, 1.0F, 1.0F};
    };
    device.beginFrame();
    CommandList& cmd = device.acquireCommandList();
    cmd.beginRenderPass({.colorAttachments = {{.texture = target, .loadOp = LoadOp::Clear}}});
    cmd.bindPipeline(pipeline);
    cmd.pushConstants(std::array{1.0F, 1.0F, 0.0F, 1.0F}, 16);
    for (u32 i = 0; i < draws; ++i) {
        const u32 column = i % kSize.x;
        const u32 row = i / kSize.x;
        cmd.setViewport({.x = static_cast<f32>(column), .y = static_cast<f32>(row), .width = 1, .height = 1});
        cmd.pushConstants(colorOf(i));
        cmd.draw({.vertexCount = 3});
    }
    cmd.endRenderPass();
    readback.record(cmd, target);
    device.submit(cmd);
    device.endFrame();
    device.waitIdle();

    u32 wrong = 0;
    for (u32 i = 0; i < draws; ++i) {
        const Rgba expected{static_cast<u8>(i % 256), static_cast<u8>(i / 256), 0, 255};
        const Rgba texel = readback.texel(i % kSize.x, i / kSize.x);
        if (texel != expected && wrong++ < 5) {
            FAIL_CHECK(std::format("draw {}: ({}, {}, {}, {}) instead of ({}, {}, 0, 255)", i, texel[0],
                                   texel[1], texel[2], texel[3], expected[0], expected[1]));
        }
    }
    CHECK(wrong == 0);

    device.destroy(target);
    device.destroy(pipeline);
    device.destroy(layout);
    device.destroy(vertex);
    device.destroy(fragment);
    checkNoWarnings(log);
}

TEST_CASE("OpenGL backend (GPU): debug groups are timed with timestamp queries",
          "[rhi_opengl][gpu][timing]") {
    const GpuWindow gpu = createGpuWindowOrSkip();
    auto created = createDevice({.backend = Backend::OpenGL, .enableValidation = true}, gpu.window.get(),
                                std::array{opengl::backendFactory()});
    REQUIRE(created.has_value());
    Device& device = **created;
    if (!device.isGpuTimingSupported()) {
        SKIP("The driver has no timestamp queries");
    }
    device.setGpuTiming(true);
    Swapchain& swapchain = *device.swapchain();

    struct Seen {
        std::string name;
        GpuTiming timing;
    };
    std::vector<Seen> seen;
    for (int frame = 0; frame < 6; ++frame) {
        device.beginFrame();
        const TextureHandle image = swapchain.acquireNextImage();
        REQUIRE_FALSE(image.isNull());
        CommandList& cmd = device.acquireCommandList();
        cmd.pushDebugGroup("Outer");
        cmd.pushDebugGroup("Clear");
        cmd.beginRenderPass({.colorAttachments = {{.texture = image, .loadOp = LoadOp::Clear}}});
        cmd.endRenderPass();
        cmd.popDebugGroup();
        cmd.popDebugGroup();
        device.submit(cmd);
        swapchain.present();
        device.endFrame();
        device.forEachGpuTiming([&](const GpuTiming& timing) {
            seen.push_back({.name = std::string(timing.name), .timing = timing});
        });
    }
    device.waitIdle();

    // The first frames' results came back while later frames were recorded.
    REQUIRE(seen.size() >= 4);
    for (const Seen& entry : seen) {
        CHECK(entry.timing.endNs >= entry.timing.startNs);
        CHECK(entry.timing.frame < 6);
    }
    CHECK(seen[0].name == "Outer"); // in the order the groups were opened
    CHECK(seen[0].timing.depth == 0);
    CHECK(seen[1].name == "Clear");
    CHECK(seen[1].timing.depth == 1);
    CHECK(seen[0].timing.startNs <= seen[1].timing.startNs);
    CHECK(seen[1].timing.endNs <= seen[0].timing.endNs);
}
