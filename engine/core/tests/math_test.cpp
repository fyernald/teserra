#include <teserra/core/math.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>

using namespace teserra;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kEpsilon = 1e-5F;

// Clip space -> normalized device coordinates.
Vec3 project(const Mat4& projection, const Vec3& point) {
    const Vec4 clip = projection * Vec4(point, 1.0F);
    return Vec3(clip) / clip.w;
}

void checkNear(const Vec3& actual, const Vec3& expected) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, kEpsilon));
    CHECK_THAT(actual.y, WithinAbs(expected.y, kEpsilon));
    CHECK_THAT(actual.z, WithinAbs(expected.z, kEpsilon));
}

} // namespace

// 3D readiness (ADR-0024): projections map depth to [0, 1] and keep +Y up.
TEST_CASE("math: perspective maps near and far to depth 0 and 1 with +Y up", "[core][math]") {
    const Mat4 projection = math::perspective(math::radians(90.0F), 1.0F, 1.0F, 100.0F);

    checkNear(project(projection, {0.0F, 0.0F, -1.0F}), {0.0F, 0.0F, 0.0F});
    checkNear(project(projection, {0.0F, 0.0F, -100.0F}), {0.0F, 0.0F, 1.0F});
    // With a 90 degree vertical field of view, y == distance is the top edge of the view.
    checkNear(project(projection, {0.0F, 1.0F, -1.0F}), {0.0F, 1.0F, 0.0F});
    checkNear(project(projection, {1.0F, 0.0F, -1.0F}), {1.0F, 0.0F, 0.0F});

    const f32 middleDepth = project(projection, {0.0F, 0.0F, -10.0F}).z;
    CHECK(middleDepth > 0.0F);
    CHECK(middleDepth < 1.0F);
}

TEST_CASE("math: orthographic maps the box to [-1, 1] x [-1, 1] x [0, 1] with +Y up", "[core][math]") {
    const Mat4 projection = math::orthographic(-10.0F, 10.0F, -5.0F, 5.0F, 0.0F, 20.0F);

    checkNear(project(projection, {0.0F, 0.0F, 0.0F}), {0.0F, 0.0F, 0.0F});
    checkNear(project(projection, {0.0F, 0.0F, -20.0F}), {0.0F, 0.0F, 1.0F});
    checkNear(project(projection, {10.0F, 5.0F, -10.0F}), {1.0F, 1.0F, 0.5F});
    checkNear(project(projection, {-10.0F, -5.0F, -10.0F}), {-1.0F, -1.0F, 0.5F});
}

TEST_CASE("math: lookAt puts the target in front of the camera along -Z", "[core][math]") {
    const Mat4 view = math::lookAt({0.0F, 0.0F, 5.0F}, {0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F});

    checkNear(Vec3(view * Vec4(0.0F, 0.0F, 0.0F, 1.0F)), {0.0F, 0.0F, -5.0F});
    checkNear(Vec3(view * Vec4(0.0F, 1.0F, 0.0F, 1.0F)), {0.0F, 1.0F, -5.0F});
    checkNear(Vec3(view * Vec4(1.0F, 0.0F, 0.0F, 1.0F)), {1.0F, 0.0F, -5.0F});
}

TEST_CASE("math: positive rotation around +Z is counter-clockwise", "[core][math]") {
    const Mat4 rotation = math::toMat4(math::angleAxis(std::numbers::pi_v<f32> / 2.0F, {0.0F, 0.0F, 1.0F}));

    checkNear(Vec3(rotation * Vec4(1.0F, 0.0F, 0.0F, 1.0F)), {0.0F, 1.0F, 0.0F});
    checkNear(Vec3(rotation * Vec4(0.0F, 1.0F, 0.0F, 1.0F)), {-1.0F, 0.0F, 0.0F});
}

TEST_CASE("math: inverse undoes a transform", "[core][math]") {
    const Mat4 transform = math::toMat4(math::angleAxis(0.7F, math::normalize(Vec3(1.0F, 2.0F, 3.0F)))) *
                           math::lookAt({3.0F, 4.0F, 5.0F}, {0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F});
    const Vec3 point{1.5F, -2.0F, 0.25F};

    checkNear(Vec3(math::inverse(transform) * (transform * Vec4(point, 1.0F))), point);
}

TEST_CASE("math: compose builds translate * rotate * scale", "[core][math]") {
    const Quat quarterTurn = math::angleAxis(math::radians(90.0F), {0.0F, 0.0F, 1.0F});
    const Mat4 matrix = math::compose({5.0F, 6.0F, 7.0F}, quarterTurn, {2.0F, 3.0F, 4.0F});

    // The point is scaled first, then turned a quarter counter-clockwise, then moved.
    checkNear(Vec3(matrix * Vec4(1.0F, 1.0F, 1.0F, 1.0F)), {5.0F - 3.0F, 6.0F + 2.0F, 7.0F + 4.0F});
    checkNear(Vec3(math::compose(Vec3(0.0F), Quat{1.0F, 0.0F, 0.0F, 0.0F}, Vec3(1.0F)) *
                   Vec4(1.0F, 2.0F, 3.0F, 1.0F)),
              {1.0F, 2.0F, 3.0F});
}

TEST_CASE("math: slerp turns at a constant speed the shorter way round", "[core][math]") {
    const Vec3 z{0.0F, 0.0F, 1.0F};
    const Quat from = math::angleAxis(0.0F, z);
    const Quat to = math::angleAxis(math::radians(90.0F), z);
    const auto turned = [](const Quat& rotation) {
        return Vec3(math::toMat4(rotation) * Vec4(1.0F, 0.0F, 0.0F, 1.0F));
    };

    checkNear(turned(math::slerp(from, to, 0.0F)), turned(from));
    checkNear(turned(math::slerp(from, to, 1.0F)), turned(to));
    // A third of the way is a third of the angle, not a third of the chord.
    const f32 third = math::radians(30.0F);
    checkNear(turned(math::slerp(from, to, 1.0F / 3.0F)), {std::cos(third), std::sin(third), 0.0F});
    // -q is the same rotation as q: halfway from 0 to -(a quarter turn) is still an eighth turn
    // counter-clockwise, not three eighths the other way.
    const f32 eighth = math::radians(45.0F);
    checkNear(turned(math::slerp(from, -to, 0.5F)), {std::cos(eighth), std::sin(eighth), 0.0F});
}

TEST_CASE("math: vector functions follow the right-handed conventions", "[core][math]") {
    checkNear(math::cross({1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}), {0.0F, 0.0F, 1.0F});
    CHECK_THAT(math::dot(Vec3(1.0F, 2.0F, 3.0F), Vec3(4.0F, 5.0F, 6.0F)), WithinAbs(32.0F, kEpsilon));
    CHECK_THAT(math::length(math::normalize(Vec3(3.0F, 4.0F, 12.0F))), WithinAbs(1.0F, kEpsilon));
    CHECK_THAT(math::length(Vec2(3.0F, 4.0F)), WithinAbs(5.0F, kEpsilon));
    CHECK_THAT(math::lerp(2.0F, 4.0F, 0.25F), WithinAbs(2.5F, kEpsilon));
    checkNear(math::lerp(Vec3(0.0F), Vec3(2.0F, 4.0F, 8.0F), 0.5F), {1.0F, 2.0F, 4.0F});
    CHECK(math::lerp(Color{0.0F, 0.0F, 0.0F, 0.0F}, Color{1.0F, 0.5F, 0.25F, 1.0F}, 0.5F) ==
          Color{0.5F, 0.25F, 0.125F, 0.5F});
    STATIC_CHECK(math::radians(180.0F) == std::numbers::pi_v<f32>);
    STATIC_CHECK(math::degrees(std::numbers::pi_v<f32>) == 180.0F);
    // A quarter turn around Z shows as a roll of 90 degrees.
    checkNear(math::eulerAngles(math::angleAxis(math::radians(90.0F), {0.0F, 0.0F, 1.0F})),
              {0.0F, 0.0F, math::radians(90.0F)});
}

TEST_CASE("Aabb: is 3D; contains, intersects and merges", "[core][math]") {
    const Aabb box{{0.0F, 0.0F, 0.0F}, {2.0F, 4.0F, 6.0F}};

    checkNear(math::center(box), {1.0F, 2.0F, 3.0F});
    checkNear(math::size(box), {2.0F, 4.0F, 6.0F});
    CHECK(math::contains(box, {1.0F, 1.0F, 1.0F}));
    CHECK(math::contains(box, {2.0F, 4.0F, 6.0F})); // faces are inside
    CHECK_FALSE(math::contains(box, {1.0F, 1.0F, 7.0F}));

    CHECK(math::intersects(box, Aabb{{1.0F, 1.0F, 5.0F}, {3.0F, 3.0F, 9.0F}}));
    CHECK(math::intersects(box, Aabb{{2.0F, 0.0F, 0.0F}, {3.0F, 1.0F, 1.0F}}));       // touching
    CHECK_FALSE(math::intersects(box, Aabb{{0.0F, 0.0F, 6.5F}, {1.0F, 1.0F, 7.0F}})); // apart along z only

    CHECK(math::merge(box, Aabb{{-1.0F, 1.0F, 1.0F}, {1.0F, 5.0F, 2.0F}}) ==
          Aabb{{-1.0F, 0.0F, 0.0F}, {2.0F, 5.0F, 6.0F}});
}

TEST_CASE("Aabb: a 2D box is an Aabb with zero thickness", "[core][math]") {
    const Aabb sprite{{0.0F, 0.0F, 0.0F}, {1.0F, 1.0F, 0.0F}};
    const Aabb tile{{0.5F, 0.5F, 0.0F}, {2.0F, 2.0F, 0.0F}};
    const Aabb otherLayer{{0.5F, 0.5F, 1.0F}, {2.0F, 2.0F, 1.0F}};

    CHECK(math::size(sprite).z == 0.0F);
    CHECK(math::intersects(sprite, tile));
    CHECK(math::contains(sprite, {0.5F, 0.5F, 0.0F}));
    CHECK_FALSE(math::intersects(sprite, otherLayer));
    CHECK_FALSE(math::intersects(sprite, Aabb{{1.5F, 0.0F, 0.0F}, {2.0F, 1.0F, 0.0F}}));
}

TEST_CASE("Rect: top-left position and size, right and bottom edges exclusive", "[core][math]") {
    const Rect viewport{{0.0F, 0.0F}, {800.0F, 600.0F}};

    CHECK(math::contains(viewport, {0.0F, 0.0F}));
    CHECK(math::contains(viewport, {799.5F, 599.5F}));
    CHECK_FALSE(math::contains(viewport, {800.0F, 10.0F}));
    CHECK_FALSE(math::contains(viewport, {10.0F, 600.0F}));
}

TEST_CASE("math: glm is configured by teserra_core", "[core][math]") {
#if defined(GLM_FORCE_DEPTH_ZERO_TO_ONE) && defined(GLM_FORCE_RADIANS) && !defined(GLM_FORCE_LEFT_HANDED)
    SUCCEED("depth [0, 1], radians, right-handed");
#else
    FAIL("unexpected glm configuration");
#endif
}

TEST_CASE("math: linearFromSrgb follows the sRGB curve, straight below the knee", "[core][math]") {
    CHECK(linearFromSrgb(0U) == 0.0F);
    CHECK_THAT(linearFromSrgb(255U), WithinAbs(1.0, 1e-6));
    CHECK_THAT(linearFromSrgb(10U), WithinAbs(10.0 / 255.0 / 12.92, 1e-6));
    CHECK_THAT(linearFromSrgb(128U), WithinAbs(0.2158605, 1e-5));
}

TEST_CASE("math: a product and a sum round twice, never fused into one", "[core][math]") {
    // The square of 1 + 2^-12 is 1 + 2^-11 + 2^-24, which rounds to 1 + 2^-11; fused, the 2^-24 is left over.
    volatile f32 input = 1.0F + 0x1p-12F;
    const f32 x = input;
    const f32 rest = (x * x) - (1.0F + 0x1p-11F);
    CHECK(rest == 0.0F);
}
