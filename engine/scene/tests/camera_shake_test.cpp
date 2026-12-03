// Camera shake (#429): the offset is deterministic for a seed, grows with the square of the trauma, and
// decays to exactly nothing on real time.

#include <teserra/scene/camera_shake.hpp>

#include <teserra/scene/scene.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

TEST_CASE("Camera shake: deterministic for a seed, within its limits", "[scene][shake]") {
    CameraShake shake{.trauma = 1.0F, .maxOffset = 0.5F, .maxRoll = 0.1F, .seed = 7};
    bool moved = false;
    for (int step = 0; step < 200; ++step) {
        shake.time = static_cast<f32>(step) * 0.013F;
        const ShakeOffset first = shakeOffset(shake);
        const ShakeOffset again = shakeOffset(shake);
        CHECK(first.offset == again.offset);
        CHECK(first.roll == again.roll);
        CHECK(std::abs(first.offset.x) <= 0.5F);
        CHECK(std::abs(first.offset.y) <= 0.5F);
        CHECK(std::abs(first.roll) <= 0.1F);
        moved = moved || std::abs(first.offset.x) > 0.1F;
    }
    CHECK(moved);

    shake.time = 0.35F;
    const ShakeOffset full = shakeOffset(shake);
    shake.trauma = 0.5F; // a quarter of the offset
    CHECK(shakeOffset(shake).offset.x == Approx(full.offset.x * 0.25F));
    shake.seed = 8;
    CHECK(shakeOffset(shake).offset.x != Approx(full.offset.x * 0.25F));
}

TEST_CASE("Camera shake: decays on real time to exactly no offset", "[scene][shake]") {
    Scene level{"shake"};
    const ecs::Entity camera = level.spawn();
    level.add<CameraShake>(camera, CameraShake{.decayPerSecond = 2.0F});
    level.world().get<CameraShake>(camera).add(0.4F);
    level.world().get<CameraShake>(camera).add(0.9F);
    CHECK(level.world().get<CameraShake>(camera).trauma == Approx(1.0F));

    level.time().setTimeScale(0.0F); // paused: the shake goes on
    level.time().advance(0.25F, 0.02F);
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<CameraShake>(camera).trauma == Approx(0.5F));
    level.time().advance(0.5F, 0.02F);
    level.run(ecs::Phase::PostUpdate);
    const CameraShake& shake = level.world().get<CameraShake>(camera);
    CHECK(shake.trauma == 0.0F);
    CHECK(shakeOffset(shake).offset == Vec2{0.0F});
    CHECK(shakeOffset(shake).roll == 0.0F);
}
