// Compute pipelines, dispatches and indirect commands on the null backend, and the shared validation of them
// (ADR-0043, docs/architecture/rhi.md#compute).

#include <teserra/rhi/device.hpp>
#include <teserra/rhi/shader_blob.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/assert.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::rhi;

namespace {

constexpr std::array<u32, 6> kSpirvWords{0x07230203, 0x00010500, 0x0008000B, 42, 0, 0x00020011};

// A .tshader blob whose reflection lists `bindings` and `pushConstantSize` bytes of push constants.
std::vector<std::byte> blob(ShaderStage stage, std::vector<ShaderBinding> bindings,
                            u32 pushConstantSize = 0) {
    return writeShaderBlob(
        {.stage = stage,
         .spirv = std::as_bytes(std::span(kSpirvWords)),
         .glsl = "#version 450\nvoid main() {}\n",
         .reflection = {.bindings = std::move(bindings), .pushConstantSize = pushConstantSize}});
}

// Functions, not constants: a static ShaderBinding would allocate its name before main().
std::vector<ShaderBinding> simulationBindings() {
    return {{.group = 0, .binding = 0, .type = BindingType::StorageBuffer, .name = "Source"},
            {.group = 0, .binding = 1, .type = BindingType::ReadWriteStorageBuffer, .name = "Target"}};
}

constexpr std::array kSimulationEntries{
    BindGroupLayoutEntry{
        .binding = 0, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
    BindGroupLayoutEntry{
        .binding = 1, .type = BindingType::ReadWriteStorageBuffer, .visibility = ShaderStage::Compute},
};

// A compute shader that reads a storage buffer, writes another and reads 16 bytes of push constants; its
// layouts, a pipeline ("Simulate"), the buffers and a bind group, and an argument buffer.
struct ComputeScene {
    explicit ComputeScene(null::NullDevice& sceneDevice)
        : device(sceneDevice) {
        const std::vector<std::byte> computeBlob = blob(ShaderStage::Compute, simulationBindings(), 16);
        shader = *device.createShaderModule(
            {.stage = ShaderStage::Compute, .blob = computeBlob, .debugName = "Particles"});
        groupLayout =
            *device.createBindGroupLayout({.entries = kSimulationEntries, .debugName = "Simulation"});
        const std::array groups{groupLayout};
        layout =
            *device.createPipelineLayout({.groups = groups,
                                          .pushConstants = {.size = 16, .visibility = ShaderStage::Compute},
                                          .debugName = "Simulation"});
        pipeline =
            *device.createComputePipeline({.shader = shader, .layout = layout, .debugName = "Simulate"});
        source =
            *device.createBuffer({.sizeInBytes = 256, .usage = BufferUsage::Storage, .debugName = "Source"});
        target = *device.createBuffer(
            {.sizeInBytes = 256, .usage = BufferUsage::Storage | BufferUsage::Vertex, .debugName = "Target"});
        const std::array resources{BindGroupEntry{.binding = 0, .buffer = {.buffer = source}},
                                   BindGroupEntry{.binding = 1, .buffer = {.buffer = target}}};
        group =
            *device.createBindGroup({.layout = groupLayout, .entries = resources, .debugName = "Simulation"});
        arguments = *device.createBuffer({.sizeInBytes = 32,
                                          .usage = BufferUsage::Indirect | BufferUsage::Storage,
                                          .debugName = "Arguments"});
    }

    // A compute pass that binds the pipeline, its group and its push constants.
    void bindAll(CommandList& cmd) const {
        cmd.bindPipeline(pipeline);
        cmd.bindGroup(0, group);
        cmd.pushConstants(std::array<u32, 4>{});
    }

    // Submits one compute pass with the commands of `record`; returns the assertion message, or "" if none.
    std::string submitPass(const std::function<void(CommandList&)>& record) const {
        device.beginFrame();
        CommandList& cmd = device.acquireCommandList();
        cmd.beginComputePass();
        record(cmd);
        cmd.endComputePass();
        const auto failure = test::captureAssert([&] { device.submit(cmd); });
        device.endFrame();
        return failure ? failure->message() : "";
    }

    null::NullDevice& device;
    ShaderModuleHandle shader;
    BindGroupLayoutHandle groupLayout;
    PipelineLayoutHandle layout;
    ComputePipelineHandle pipeline;
    BufferHandle source;
    BufferHandle target;
    BindGroupHandle group;
    BufferHandle arguments;
};

} // namespace

TEST_CASE("Null backend: devices report the compute limits", "[rhi_null]") {
    const auto device = null::createHeadlessDevice();
    const DeviceLimits& limits = device->limits();
    CHECK(limits.maxStorageBufferRange == 16U * 1024 * 1024);
    CHECK(limits.maxComputeWorkgroupSize == std::array<u32, 3>{1024, 1024, 64});
    CHECK(limits.maxComputeInvocationsPerWorkgroup == 1024);
    CHECK(limits.maxComputeWorkgroupsPerDimension == 65535);
}

TEST_CASE("Null backend: compute pipelines keep their descriptor and layout", "[rhi_null]") {
    const auto device = null::createHeadlessDevice({.enableValidation = true});
    const ComputeScene scene(*device);
    const usize objects = device->liveObjectCount();

    const ComputePipelineDesc* desc = device->computePipeline(scene.pipeline);
    REQUIRE(desc != nullptr);
    CHECK(desc->shader == scene.shader);
    CHECK(desc->layout == scene.layout);
    CHECK(desc->debugName == "Simulate");
    const auto* layout = device->storedComputePipelineLayout(scene.pipeline);
    REQUIRE(layout != nullptr);
    CHECK(layout->groups[0].size() == 2);
    CHECK(layout->pushConstants.size == 16);
    CHECK(layout->pushConstantsRead == 16);

    device->destroy(scene.pipeline);
    CHECK(device->computePipeline(scene.pipeline) == nullptr);
    CHECK(device->liveObjectCount() == objects - 1);
    device->destroy(ComputePipelineHandle{}); // null handles are ignored
}

TEST_CASE("Null backend: a dispatch with everything bound is recorded", "[rhi_null]") {
    const auto device = null::createHeadlessDevice({.enableValidation = true});
    const ComputeScene scene(*device);

    CHECK(scene
              .submitPass([&](CommandList& cmd) {
                  scene.bindAll(cmd);
                  cmd.dispatch({.x = 4});
                  cmd.dispatchIndirect({.buffer = scene.arguments, .offset = 20});
              })
              .empty());
}

#if TESERRA_ENABLE_ASSERTS

namespace {

template <typename Function>
std::string failureOf(Function&& function) {
    return test::requireAssert(std::forward<Function>(function)).message();
}

} // namespace

TEST_CASE("Null backend: compute pipelines are validated against their shader and layout",
          "[rhi_null][validation]") {
    const auto device = null::createHeadlessDevice({.enableValidation = true});
    const ComputeScene scene(*device);
    const auto create = [&](const ComputePipelineDesc& desc) {
        return failureOf([&] { static_cast<void>(device->createComputePipeline(desc)); });
    };

    const std::vector<std::byte> vertexBlob = blob(ShaderStage::Vertex, {});
    const ShaderModuleHandle vertex =
        *device->createShaderModule({.stage = ShaderStage::Vertex, .blob = vertexBlob, .debugName = "VS"});
    CHECK(create({.shader = vertex, .layout = scene.layout, .debugName = "Sim"}) ==
          "Compute pipeline 'Sim': shader 'VS' is a vertex shader");
    CHECK(create({.shader = ShaderModuleHandle{40, 1}, .layout = scene.layout, .debugName = "Sim"}) ==
          "Compute pipeline 'Sim': its shader 40:1 is not alive");

    // The layout must hold what the shader uses, with the same types and visible to the compute stage.
    const PipelineLayoutHandle empty = *device->createPipelineLayout(
        {.pushConstants = {.size = 16, .visibility = ShaderStage::Compute}, .debugName = "Empty"});
    CHECK(create({.shader = scene.shader, .layout = empty, .debugName = "Sim"}) ==
          "Compute pipeline 'Sim': compute shader 'Particles' uses storage buffer 'Source' at (group 0, "
          "binding 0), which layout 'Empty' does not have");

    const std::array readOnly{
        BindGroupLayoutEntry{
            .binding = 0, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
        BindGroupLayoutEntry{
            .binding = 1, .type = BindingType::StorageBuffer, .visibility = ShaderStage::Compute},
    };
    const BindGroupLayoutHandle readOnlyGroup =
        *device->createBindGroupLayout({.entries = readOnly, .debugName = "ReadOnly"});
    const std::array readOnlyGroups{readOnlyGroup};
    const PipelineLayoutHandle readOnlyLayout =
        *device->createPipelineLayout({.groups = readOnlyGroups,
                                       .pushConstants = {.size = 16, .visibility = ShaderStage::Compute},
                                       .debugName = "ReadOnly"});
    CHECK(create({.shader = scene.shader, .layout = readOnlyLayout, .debugName = "Sim"}) ==
          "Compute pipeline 'Sim': compute shader 'Particles' uses 'Target' at (group 0, binding 1) as a "
          "read-write storage buffer, but layout 'ReadOnly' has a storage buffer there");
}

TEST_CASE("Null backend: storage bindings are validated", "[rhi_null][validation]") {
    const auto device = null::createHeadlessDevice({.enableValidation = true});
    const ComputeScene scene(*device);

    const BufferHandle huge = *device->createBuffer(
        {.sizeInBytes = (16U * 1024 * 1024) + 256, .usage = BufferUsage::Storage, .debugName = "Huge"});
    const std::array resources{BindGroupEntry{.binding = 0, .buffer = {.buffer = huge}},
                               BindGroupEntry{.binding = 1, .buffer = {.buffer = scene.target}}};
    CHECK(failureOf([&] {
              static_cast<void>(device->createBindGroup(
                  {.layout = scene.groupLayout, .entries = resources, .debugName = "G"}));
          }) == "Bind group 'G': binding 0 sees 16777472 bytes of buffer 'Huge', more than the device's "
                "maxStorageBufferRange (16777216)");
}

TEST_CASE("Null backend: dispatches are validated against the bound pipeline", "[rhi_null][validation]") {
    const auto device = null::createHeadlessDevice({.enableValidation = true});
    const ComputeScene scene(*device);

    CHECK(scene.submitPass([&](CommandList& cmd) {
        cmd.bindPipeline(scene.pipeline);
        cmd.pushConstants(std::array<u32, 4>{});
        cmd.dispatch({});
    }) == "dispatch needs a bind group at set 0 for pipeline 'Simulate', and none is bound");

    CHECK(
        scene
            .submitPass([&](CommandList& cmd) {
                cmd.bindPipeline(scene.pipeline);
                cmd.bindGroup(0, scene.group);
                cmd.dispatch({});
            })
            .starts_with("dispatch with pipeline 'Simulate', whose shaders read 16 bytes of push constants"));

    CHECK(scene.submitPass([&](CommandList& cmd) {
        scene.bindAll(cmd);
        cmd.dispatch({.x = 65536});
    }) == "dispatch of 65536x1x1 workgroups with pipeline 'Simulate'; the device's "
          "maxComputeWorkgroupsPerDimension is 65535");

    CHECK(scene.submitPass([&](CommandList& cmd) { cmd.bindPipeline(ComputePipelineHandle{40, 1}); }) ==
          "bindPipeline uses compute pipeline 40:1, which is not alive");
}

TEST_CASE("Null backend: indirect arguments are validated", "[rhi_null][validation]") {
    const auto device = null::createHeadlessDevice({.enableValidation = true});
    const ComputeScene scene(*device);

    CHECK(scene.submitPass([&](CommandList& cmd) {
        scene.bindAll(cmd);
        cmd.dispatchIndirect({.buffer = scene.source});
    }) == "dispatchIndirect uses buffer 'Source', created without BufferUsage::Indirect");
    CHECK(scene.submitPass([&](CommandList& cmd) {
        scene.bindAll(cmd);
        cmd.dispatchIndirect({.buffer = scene.arguments, .offset = 24});
    }) == "dispatchIndirect reads 12 bytes of arguments from offset 24 of buffer 'Arguments', which has 32");

    // Indirect draws: a pipeline without bindings, and an index buffer.
    const std::vector<std::byte> vertexBlob = blob(ShaderStage::Vertex, {});
    const ShaderModuleHandle vertex =
        *device->createShaderModule({.stage = ShaderStage::Vertex, .blob = vertexBlob, .debugName = "VS"});
    const PipelineLayoutHandle layout = *device->createPipelineLayout({.debugName = "Empty"});
    const GraphicsPipelineHandle pipeline = *device->createGraphicsPipeline(
        {.vertexShader = vertex, .layout = layout, .targets = {.colorFormats = {Format::Rgba8Srgb}}});
    const TextureHandle color =
        *device->createTexture({.width = 4, .height = 4, .usage = TextureUsage::RenderTarget});
    const BufferHandle indices =
        *device->createBuffer({.sizeInBytes = 64, .usage = BufferUsage::Index, .debugName = "Indices"});
    const auto submitDraw = [&](const std::function<void(CommandList&)>& record) {
        device->beginFrame();
        CommandList& cmd = device->acquireCommandList();
        cmd.beginRenderPass({.colorAttachments = {{.texture = color}}});
        cmd.bindPipeline(pipeline);
        record(cmd);
        cmd.endRenderPass();
        const auto failure = test::captureAssert([&] { device->submit(cmd); });
        device->endFrame();
        return failure ? failure->message() : std::string{};
    };

    CHECK(submitDraw([&](CommandList& cmd) {
              cmd.bindIndexBuffer(indices, IndexType::Uint16);
              cmd.drawIndirect({.buffer = scene.arguments, .offset = 16});
              cmd.drawIndexedIndirect({.buffer = scene.arguments, .offset = 12});
          }).empty());
    CHECK(
        submitDraw([&](CommandList& cmd) { cmd.drawIndirect({.buffer = scene.arguments, .offset = 20}); }) ==
        "drawIndirect reads 16 bytes of arguments from offset 20 of buffer 'Arguments', which has 32");
    CHECK(submitDraw([&](CommandList& cmd) {
              cmd.bindIndexBuffer(indices, IndexType::Uint16, 8);
              cmd.drawIndexedIndirect({.buffer = scene.arguments});
          }) ==
          "drawIndexedIndirect with the index buffer bound at offset 8; indirect draws read indices from "
          "the start of the buffer, so bind it at offset 0 and count the offset in firstIndex");
}

#endif
