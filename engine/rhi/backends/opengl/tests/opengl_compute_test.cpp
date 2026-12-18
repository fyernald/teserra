// OpenGL compute against the fake driver of fake_gl.hpp: compute pipelines linked from one shader, dispatches
// followed by a glMemoryBarrier only when the pipeline may write storage buffers, indirect dispatches and
// draws reading the bound indirect buffer, and the compute limits read from the driver (ADR-0043,
// docs/architecture/rhi.md#compute).

#include <teserra/rhi/device.hpp>
#include <teserra/rhi/shader.hpp>
#include <teserra/rhi/shader_blob.hpp>
#include <teserra/rhi_opengl/opengl_backend.hpp>
#include <teserra/test/assert.hpp>

#include "fake_gl.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::rhi;

namespace {

using Calls = std::vector<std::string>;

constexpr std::string_view kComputeSource = R"(#version 450 core
layout(local_size_x = 64) in;
layout(binding = 0, std430) readonly buffer Source { vec4 source[]; };
layout(binding = 1, std430) buffer Target { vec4 target[]; };
void main() { target[gl_GlobalInvocationID.x] = source[gl_GlobalInvocationID.x]; }
)";

constexpr std::string_view kVertexSource = R"(#version 450 core
layout(location = 0) in vec3 position;
void main() { gl_Position = vec4(position, 1.0); }
)";

constexpr std::string_view kFragmentSource = R"(#version 450 core
layout(location = 0) out vec4 fragColor;
void main() { fragColor = vec4(1.0); }
)";

constexpr std::array kReadEntries{
    BindGroupLayoutEntry{
        .binding = 0, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
    BindGroupLayoutEntry{
        .binding = 1, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
};
constexpr std::array kWriteEntries{
    BindGroupLayoutEntry{
        .binding = 0, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
    BindGroupLayoutEntry{
        .binding = 1, .type = BindingType::ReadWriteStorageBuffer, .visibility = ShaderStage::Compute},
};

constexpr std::array kBuffers{VertexBufferLayout{.stride = 12}};
constexpr std::array kAttributes{VertexAttribute{.location = 0, .format = VertexFormat::Float3}};

// A device on the fake driver with two compute pipelines of one shader: "Simulate", whose layout writes the
// second storage buffer, and "Measure", whose layout only reads both; a graphics pipeline for indirect draws;
// and the buffers they use, with an argument buffer for indirect commands.
struct ComputeScene {
    explicit ComputeScene(bool validation = true) {
        Result<std::unique_ptr<Device>> created = createDevice(
            {.backend = Backend::OpenGL, .enableValidation = validation, .enableBackendDebug = false},
            &window, std::array{opengl::backendFactory()});
        if (!created) {
            FAIL(std::format("{}", created.error()));
        }
        device = std::move(created).value();

        shader = *device->createShaderModule({.stage = ShaderStage::Compute,
                                              .blob = test::glslBlob(ShaderStage::Compute, kComputeSource),
                                              .debugName = "Particles"});
        writeGroupLayout = *device->createBindGroupLayout({.entries = kWriteEntries, .debugName = "Write"});
        readGroupLayout = *device->createBindGroupLayout({.entries = kReadEntries, .debugName = "Read"});
        writeLayout = *device->createPipelineLayout({.groups = std::array{writeGroupLayout}});
        readLayout = *device->createPipelineLayout({.groups = std::array{readGroupLayout}});
        simulate = *device->createComputePipeline(
            {.shader = shader, .layout = writeLayout, .debugName = "Simulate"});
        simulateProgram = gl().lastName;
        measure =
            *device->createComputePipeline({.shader = shader, .layout = readLayout, .debugName = "Measure"});
        measureProgram = gl().lastName;

        source =
            *device->createBuffer({.sizeInBytes = 256, .usage = BufferUsage::Storage, .debugName = "Source"});
        target =
            *device->createBuffer({.sizeInBytes = 256, .usage = BufferUsage::Storage, .debugName = "Target"});
        arguments = *device->createBuffer({.sizeInBytes = 64,
                                           .usage = BufferUsage::Indirect | BufferUsage::Storage,
                                           .debugName = "Arguments"});
        argumentsName = gl().lastName;
        const std::array resources{BindGroupEntry{.binding = 0, .buffer = {.buffer = source}},
                                   BindGroupEntry{.binding = 1, .buffer = {.buffer = target}}};
        writeGroup = *device->createBindGroup({.layout = writeGroupLayout, .entries = resources});
        readGroup = *device->createBindGroup({.layout = readGroupLayout, .entries = resources});

        const ShaderModuleHandle vertex = *device->createShaderModule(
            {.stage = ShaderStage::Vertex, .blob = test::glslBlob(ShaderStage::Vertex, kVertexSource)});
        const ShaderModuleHandle fragment = *device->createShaderModule(
            {.stage = ShaderStage::Fragment, .blob = test::glslBlob(ShaderStage::Fragment, kFragmentSource)});
        draw = *device->createGraphicsPipeline({
            .vertexShader = vertex,
            .fragmentShader = fragment,
            .vertexBuffers = kBuffers,
            .vertexAttributes = kAttributes,
            .targets = {.colorFormats = {Format::Rgba8Srgb}},
            .debugName = "Draw",
        });
        vertices = *device->createBuffer({.sizeInBytes = 36, .usage = BufferUsage::Vertex});
        indices = *device->createBuffer({.sizeInBytes = 12, .usage = BufferUsage::Index});
    }

    test::FakeGlState& gl() { return window.context.state; }

    // Submits a command list with the commands of `record`, and returns the GL calls of its replay.
    Calls submit(const std::function<void(CommandList&)>& record) {
        device->beginFrame();
        CommandList& cmd = device->acquireCommandList();
        record(cmd);
        gl().calls.clear();
        device->submit(cmd);
        Calls calls = gl().calls;
        device->endFrame();
        return calls;
    }

    // Submits one render pass into the swapchain image with the commands of `record`, and returns its draw
    // calls and the indirect buffer bindings before them.
    Calls submitPass(const std::function<void(CommandList&)>& record) {
        const TextureHandle image = device->swapchain()->acquireNextImage();
        Calls calls = submit([&](CommandList& cmd) {
            cmd.beginRenderPass({.colorAttachments = {{.texture = image}}});
            record(cmd);
            cmd.endRenderPass();
        });
        std::erase_if(calls, [](const std::string& call) {
            return !call.starts_with("Draw") && !call.starts_with("BindBuffer(GL_DRAW_INDIRECT_BUFFER");
        });
        return calls;
    }

    [[nodiscard]] std::string storageBinding(u32 index, BufferHandle buffer) const {
        return std::format("BindBufferRange(GL_SHADER_STORAGE_BUFFER, {}, {}, offset 0, size 256)", index,
                           buffer == source ? argumentsName - 2 : argumentsName - 1);
    }

    test::FakeGlWindow window;
    std::unique_ptr<Device> device;
    ShaderModuleHandle shader;
    BindGroupLayoutHandle writeGroupLayout;
    BindGroupLayoutHandle readGroupLayout;
    PipelineLayoutHandle writeLayout;
    PipelineLayoutHandle readLayout;
    ComputePipelineHandle simulate;
    ComputePipelineHandle measure;
    GLuint simulateProgram = 0;
    GLuint measureProgram = 0;
    BufferHandle source;
    BufferHandle target;
    BufferHandle arguments;
    GLuint argumentsName = 0;
    BindGroupHandle writeGroup;
    BindGroupHandle readGroup;
    GraphicsPipelineHandle draw;
    BufferHandle vertices;
    BufferHandle indices;
};

// What the device passes to glMemoryBarrier after a dispatch that may write storage buffers: every kind of
// read that may follow.
constexpr GLbitfield kWriteBarrier =
    GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT | GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT |
    GL_ELEMENT_ARRAY_BARRIER_BIT | GL_UNIFORM_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT |
    GL_PIXEL_BUFFER_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT | GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT;

} // namespace

TEST_CASE("OpenGL backend: compute limits come from the driver", "[rhi_opengl][compute]") {
    test::FakeGlWindow window;
    window.context.state.indexedIntegers[GL_MAX_COMPUTE_WORK_GROUP_SIZE] = {1536, 1024, 128};
    window.context.state.indexedIntegers[GL_MAX_COMPUTE_WORK_GROUP_COUNT] = {1 << 30, 65535, 70000};
    Result<std::unique_ptr<Device>> created =
        createDevice({.backend = Backend::OpenGL, .enableBackendDebug = false}, &window,
                     std::array{opengl::backendFactory()});
    REQUIRE(created);
    const DeviceLimits& limits = (*created)->limits();
    CHECK(limits.maxStorageBufferRange == u32{1} << 27);
    CHECK(limits.maxComputeInvocationsPerWorkgroup == 1024);
    CHECK(limits.maxComputeWorkgroupSize == std::array<u32, 3>{1536, 1024, 128});
    // One count for all three dimensions: the smallest.
    CHECK(limits.maxComputeWorkgroupsPerDimension == 65535);
}

TEST_CASE("OpenGL backend: drivers below the compute minimums are unsupported", "[rhi_opengl][compute]") {
    const auto failure = [](const std::function<void(test::FakeGlState&)>& configure) {
        test::FakeGlWindow window;
        configure(window.context.state);
        Result<std::unique_ptr<Device>> created =
            createDevice({.backend = Backend::OpenGL, .enableBackendDebug = false}, &window,
                         std::array{opengl::backendFactory()});
        REQUIRE_FALSE(created);
        CHECK(created.error().code == ErrorCode::Unsupported);
        return created.error().message;
    };
    CHECK(failure([](test::FakeGlState& gl) { gl.integers[GL_MAX_SHADER_STORAGE_BLOCK_SIZE] = 1 << 20; }) ==
          "GL_MAX_SHADER_STORAGE_BLOCK_SIZE is 1048576, but the OpenGL backend needs at least 16777216");
    CHECK(failure([](test::FakeGlState& gl) { gl.integers[GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS] = 512; }) ==
          "GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS is 512, but the OpenGL backend needs at least 1024");
    CHECK(
        failure([](test::FakeGlState& gl) { gl.indexedIntegers[GL_MAX_COMPUTE_WORK_GROUP_SIZE][2] = 32; }) ==
        "GL_MAX_COMPUTE_WORK_GROUP_SIZE and _COUNT are 32 and 65535 on axis 2, but the OpenGL backend needs "
        "at least 64 and 65535");
}

TEST_CASE("OpenGL backend: compute pipelines link a program of their own", "[rhi_opengl][compute]") {
    ComputeScene scene;
    CHECK(scene.measureProgram != scene.simulateProgram);
    CHECK(scene.gl().livePrograms.contains(scene.simulateProgram));

    scene.device->destroy(scene.simulate);
    CHECK_FALSE(scene.gl().livePrograms.contains(scene.simulateProgram));
    CHECK(scene.gl().livePrograms.contains(scene.measureProgram));
}

TEST_CASE("OpenGL backend: compute pipelines that fail to link report the driver's log",
          "[rhi_opengl][compute]") {
    ComputeScene scene;
    scene.gl().linkLog = "error: no main";
    const Result<ComputePipelineHandle> pipeline = scene.device->createComputePipeline(
        {.shader = scene.shader, .layout = scene.readLayout, .debugName = "Broken"});
    REQUIRE_FALSE(pipeline);
    CHECK(pipeline.error().message == "Compute pipeline 'Broken' failed to link:\nerror: no main");
}

TEST_CASE("OpenGL backend: dispatches that may write storage buffers are followed by a memory barrier",
          "[rhi_opengl][compute]") {
    ComputeScene scene;
    const std::string barrier = std::format("MemoryBarrier(0x{:X})", kWriteBarrier);

    CHECK(scene.submit([&](CommandList& cmd) {
        cmd.beginComputePass();
        cmd.bindPipeline(scene.simulate);
        cmd.bindGroup(0, scene.writeGroup);
        cmd.dispatch({.x = 4, .y = 2});
        cmd.dispatchIndirect({.buffer = scene.arguments, .offset = 16});
        cmd.bindPipeline(scene.measure);
        cmd.bindGroup(0, scene.readGroup);
        cmd.dispatch({.x = 1});
        cmd.endComputePass();
    }) == Calls{
              std::format("UseProgram({})", scene.simulateProgram),
              scene.storageBinding(0, scene.source),
              scene.storageBinding(1, scene.target),
              "DispatchCompute(4, 2, 1)",
              barrier,
              std::format("BindBuffer(GL_DISPATCH_INDIRECT_BUFFER, {})", scene.argumentsName),
              "DispatchComputeIndirect(offset 16)",
              barrier,
              std::format("UseProgram({})", scene.measureProgram),
              scene.storageBinding(0, scene.source),
              scene.storageBinding(1, scene.target),
              // Reads only: nothing to order.
              "DispatchCompute(1, 1, 1)",
          });
}

TEST_CASE("OpenGL backend: indirect draws read the bound indirect buffer", "[rhi_opengl][compute][draw]") {
    ComputeScene scene;

    const std::string bindArguments =
        std::format("BindBuffer(GL_DRAW_INDIRECT_BUFFER, {})", scene.argumentsName);
    CHECK(scene.submitPass([&](CommandList& cmd) {
        cmd.bindPipeline(scene.draw);
        cmd.bindVertexBuffer(0, scene.vertices);
        cmd.bindIndexBuffer(scene.indices, IndexType::Uint32);
        cmd.drawIndirect({.buffer = scene.arguments});
        cmd.drawIndexedIndirect({.buffer = scene.arguments, .offset = 32});
    }) == Calls{
              bindArguments,
              "DrawArraysIndirect(GL_TRIANGLES, offset 0)",
              bindArguments,
              "DrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, offset 32)",
          });
}
