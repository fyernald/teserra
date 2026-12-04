// The PostProcess resource: every scene has one with everything off, and extraction copies it into the frame.

#include <teserra/scene/post_process.hpp>

#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using namespace teserra::scene;

namespace {

const renderer::FramePacket& extract(Scene& level) {
    RenderExtraction& extraction = level.world().resource<RenderExtraction>();
    extraction.targetSize = {200U, 100U};
    level.run(ecs::Phase::PostUpdate);
    level.run(ecs::Phase::Extract);
    return extraction.packet;
}

} // namespace

TEST_CASE("Post-processing: a scene's settings reach its frame", "[scene][post]") {
    Scene level("post");
    CHECK_FALSE(level.world().resource<PostProcess>().any());
    CHECK_FALSE(extract(level).post.any());

    PostProcess& post = level.world().resource<PostProcess>();
    post.bloom = {.enabled = true, .threshold = 0.7F};
    post.colorGrade = {.enabled = true, .saturation = 0.25F};

    const renderer::FramePacket& frame = extract(level);
    CHECK(frame.post.bloom.enabled);
    CHECK(frame.post.bloom.threshold == 0.7F);
    CHECK(frame.post.colorGrade.saturation == 0.25F);
    CHECK_FALSE(frame.post.vignette.enabled);
}
