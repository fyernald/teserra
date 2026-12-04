// The post-process chain on the null backend: nothing is recorded while every effect is off, each effect adds
// its own debug group in a fixed order, an HDR scene target is kept from frame to frame, and a steady-state
// frame with every effect creates nothing and allocates nothing.

#include <teserra/renderer/post_process.hpp>

#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;

namespace {

// Records the format of the scene target it is given.
class Probe final : public RenderPass {
public:
    explicit Probe(rhi::Format& seen) noexcept
        : m_seen(seen) {}
    [[nodiscard]] std::string_view name() const override { return "Probe"; }
    void declare(PassBuilder& builder) override { builder.writes(PassResource::SceneColor); }
    void execute(PassContext& context, rhi::CommandList& /*commands*/) override {
        m_seen = context.target(PassResource::SceneColor).format;
    }

private:
    rhi::Format& m_seen;
};

struct Frames {
    explicit Frames(const SceneTargetConfig& config = {}) {
        renderer = *Renderer::create(*device, {.scene = config});
        renderer->addPass(std::make_unique<Probe>(sceneFormat));
        target = {.texture = *device->createTexture({.format = rhi::Format::Rgba8Srgb,
                                                     .width = 320,
                                                     .height = 200,
                                                     .usage = rhi::TextureUsage::RenderTarget}),
                  .format = rhi::Format::Rgba8Srgb,
                  .size = {320, 200}};
    }
    ~Frames() {
        renderer.reset();
        device->destroy(target.texture);
    }
    Frames(const Frames&) = delete;
    Frames& operator=(const Frames&) = delete;
    Frames(Frames&&) = delete;
    Frames& operator=(Frames&&) = delete;

    void draw() {
        device->beginFrame();
        rhi::CommandList& commands = device->acquireCommandList();
        renderer->render(packet, target, commands);
        device->submit(commands);
        device->endFrame();
    }

    // One frame's commands, one per line without the nesting indentation.
    std::vector<std::string> commands() {
        device->beginFrame();
        rhi::CommandList& list = device->acquireCommandList();
        renderer->render(packet, target, list);
        device->submit(list);
        std::istringstream stream(rhi::describeCommands(*device->submitted()[0]));
        device->endFrame();
        std::vector<std::string> lines;
        for (std::string line; std::getline(stream, line);) {
            lines.push_back(line.substr(line.find_first_not_of(' ')));
        }
        return lines;
    }

    std::unique_ptr<rhi::null::NullDevice> device =
        rhi::null::createHeadlessDevice({.enableValidation = true});
    std::unique_ptr<Renderer> renderer;
    FrameTarget target;
    rhi::Format sceneFormat = rhi::Format::Undefined;
    FramePacket packet;
};

usize count(const std::vector<std::string>& lines, std::string_view prefix) {
    return static_cast<usize>(
        std::ranges::count_if(lines, [&](const std::string& line) { return line.starts_with(prefix); }));
}

usize lineOf(const std::vector<std::string>& lines, std::string_view wanted) {
    return static_cast<usize>(std::distance(lines.begin(), std::ranges::find(lines, wanted)));
}

} // namespace

TEST_CASE("Post-processing: with every effect off, only the composite draws", "[renderer][post]") {
    Frames frames;
    CHECK_FALSE(frames.packet.post.any());

    const std::vector<std::string> lines = frames.commands();

    CHECK(count(lines, R"(PushDebugGroup "Post process")") == 0);
    CHECK(count(lines, "BeginRenderPass") == 1); // the composite
    CHECK(count(lines, "Draw ") == 1);
    CHECK(frames.sceneFormat == rhi::Format::Rgba8Srgb);
}

TEST_CASE("Post-processing: each effect has its group, in order, before the composite", "[renderer][post]") {
    Frames frames;
    frames.packet.post.vignette.enabled = true;
    frames.packet.post.colorGrade.enabled = true;
    frames.packet.post.bloom = {.enabled = true, .levels = 3};

    const std::vector<std::string> lines = frames.commands();

    const usize bloom = lineOf(lines, R"(PushDebugGroup "Bloom")");
    const usize grade = lineOf(lines, R"(PushDebugGroup "Color grade")");
    const usize vignette = lineOf(lines, R"(PushDebugGroup "Vignette")");
    CHECK(lineOf(lines, R"(PushDebugGroup "Post process")") < bloom);
    CHECK(bloom < grade);
    CHECK(grade < vignette);
    CHECK(vignette < lineOf(lines, R"(PushDebugGroup "Composite")"));
    CHECK(vignette < lines.size());
    // Bloom: three steps down, two up and one into the scene; then the grade, the vignette and the composite.
    CHECK(count(lines, "Draw ") == 9);
    CHECK(count(lines, "BeginRenderPass") == 9);
}

TEST_CASE("Post-processing: only the enabled effects run", "[renderer][post]") {
    Frames frames;
    frames.packet.post.vignette.enabled = true;

    const std::vector<std::string> lines = frames.commands();

    CHECK(count(lines, R"(PushDebugGroup "Vignette")") == 1);
    CHECK(count(lines, R"(PushDebugGroup "Bloom")") == 0);
    CHECK(count(lines, R"(PushDebugGroup "Color grade")") == 0);
    CHECK(count(lines, "Draw ") == 2);

    // Turned off again at runtime, the frame is as it was without it.
    frames.packet.post.vignette.enabled = false;
    CHECK(count(frames.commands(), "Draw ") == 1);
}

TEST_CASE("Post-processing: the lens runs only while something bends the picture", "[renderer][post]") {
    Frames frames;
    // Switched on with nothing to do, the frame is as without it.
    frames.packet.post.aberration = {.enabled = true, .offset = 0.0F};
    frames.packet.post.distortion.enabled = true;
    CHECK_FALSE(frames.packet.post.any());
    CHECK(count(frames.commands(), "Draw ") == 1);

    frames.packet.post.distortion.shockwaves[2] = {.center = {0.5F, 0.5F}, .radius = 0.2F, .strength = 8.0F};
    CHECK(frames.packet.post.any());
    std::vector<std::string> lines = frames.commands();
    CHECK(count(lines, R"(PushDebugGroup "Lens")") == 1);
    CHECK(count(lines, "Draw ") == 2); // the lens and the composite

    // Switched off, its sources count for nothing.
    frames.packet.post.distortion.enabled = false;
    CHECK_FALSE(frames.packet.post.any());
    frames.packet.post.aberration.offset = 2.0F;
    lines = frames.commands();
    CHECK(count(lines, R"(PushDebugGroup "Lens")") == 1);
}

TEST_CASE("Post-processing: the lens runs after the grade and before the vignette", "[renderer][post]") {
    Frames frames;
    frames.packet.post.colorGrade.enabled = true;
    frames.packet.post.aberration.enabled = true;
    frames.packet.post.vignette.enabled = true;

    const std::vector<std::string> lines = frames.commands();

    const usize grade = lineOf(lines, R"(PushDebugGroup "Color grade")");
    const usize lens = lineOf(lines, R"(PushDebugGroup "Lens")");
    const usize vignette = lineOf(lines, R"(PushDebugGroup "Vignette")");
    CHECK(grade < lens);
    CHECK(lens < vignette);
    CHECK(vignette < lineOf(lines, R"(PushDebugGroup "Composite")"));
    CHECK(count(lines, "Draw ") == 4);
}

TEST_CASE("Post-processing: bloom's levels stop where there is nothing left to halve", "[renderer][post]") {
    Frames frames;
    frames.packet.post.bloom = {.enabled = true, .levels = 100};

    // 320x200 halves to 160x100, 80x50, 40x25, 20x12, 10x6, 5x3, 2x1 is too small: six levels.
    CHECK(count(frames.commands(), "Draw ") == 6 + 5 + 1 + 1);
}

TEST_CASE("Post-processing: an HDR scene target is Rgba16Float and is kept", "[renderer][post]") {
    Frames frames({.hdr = true});
    frames.draw();
    CHECK(frames.sceneFormat == rhi::Format::Rgba16Float);
    const usize objects = frames.device->liveObjectCount();
    const usize pending = frames.device->pendingDestructionCount();

    frames.draw();
    frames.draw();

    CHECK(frames.device->liveObjectCount() == objects);
    CHECK(frames.device->pendingDestructionCount() <= pending);

    // Switched off at runtime, the scene has the output's format again.
    frames.renderer->setSceneTarget({});
    frames.draw();
    CHECK(frames.sceneFormat == rhi::Format::Rgba8Srgb);
}

TEST_CASE("Post-processing: steady-state frames create nothing and allocate nothing",
          "[renderer][post][allocation]") {
    Frames frames({.hdr = true});
    frames.packet.post.bloom.enabled = true;
    frames.packet.post.colorGrade.enabled = true;
    frames.packet.post.vignette.enabled = true;
    frames.packet.post.aberration.enabled = true;
    frames.packet.post.distortion = {.enabled = true};
    frames.packet.post.distortion.hazes[0] = {.radius = 0.1F, .strength = 2.0F};
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        frames.draw();
    }
    const usize objects = frames.device->liveObjectCount();

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        frames.draw();
        frames.draw();
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(frames.device->liveObjectCount() == objects);
}
