// Keyed curves: held before the first key and after the last, eased between two keys, a step where two keys
// share a time, and a mix of the caller's own for values math::lerp() does not know.

#include <teserra/core/curve.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <span>

using namespace teserra;
using Catch::Approx;

TEST_CASE("Curve: no keys give the value type's default", "[core][curve]") {
    CHECK(sampleCurve<f32>(std::span<const CurveKey<f32>>{}, 0.5F) == 0.0F);
}

TEST_CASE("Curve: one key holds its value at every time", "[core][curve]") {
    const std::array<CurveKey<f32>, 1> keys{{{.time = 0.5F, .value = 3.0F}}};
    CHECK(sampleCurve<f32>(keys, -1.0F) == 3.0F);
    CHECK(sampleCurve<f32>(keys, 0.5F) == 3.0F);
    CHECK(sampleCurve<f32>(keys, 9.0F) == 3.0F);
}

TEST_CASE("Curve: values between keys are mixed and eased by the earlier key", "[core][curve]") {
    const std::array<CurveKey<f32>, 3> keys{{{.time = 0.0F, .value = 0.0F},
                                             {.time = 1.0F, .value = 10.0F, .ease = Ease::QuadIn},
                                             {.time = 2.0F, .value = 20.0F}}};
    CHECK(sampleCurve<f32>(keys, -0.5F) == 0.0F);
    CHECK(sampleCurve<f32>(keys, 0.25F) == Approx(2.5F));        // linear
    CHECK(sampleCurve<f32>(keys, 1.0F) == 10.0F);                // on a key
    CHECK(sampleCurve<f32>(keys, 1.5F) == Approx(10.0F + 2.5F)); // QuadIn: a quarter of the way at half
    CHECK(sampleCurve<f32>(keys, 2.5F) == 20.0F);
}

TEST_CASE("Curve: two keys at one time make a step", "[core][curve]") {
    const std::array<CurveKey<f32>, 4> keys{{{.time = 0.0F, .value = 1.0F},
                                             {.time = 0.5F, .value = 1.0F},
                                             {.time = 0.5F, .value = 4.0F},
                                             {.time = 1.0F, .value = 4.0F}}};
    CHECK(sampleCurve<f32>(keys, 0.49F) == Approx(1.0F));
    CHECK(sampleCurve<f32>(keys, 0.51F) == Approx(4.0F));
}

TEST_CASE("Curve: colors and vectors mix by component", "[core][curve]") {
    const std::array<CurveKey<Color>, 2> colors{
        {{.time = 0.0F, .value = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}},
         {.time = 1.0F, .value = {.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 0.0F}}}};
    const Color half = sampleCurve<Color>(colors, 0.5F);
    CHECK(half.r == Approx(0.5F));
    CHECK(half.b == Approx(0.5F));
    CHECK(half.a == Approx(0.5F));

    const std::array<CurveKey<Vec2>, 2> points{
        {{.time = 0.0F, .value = {0.0F, 2.0F}}, {.time = 2.0F, .value = {4.0F, 2.0F}}}};
    CHECK(sampleCurve<Vec2>(points, 1.0F) == Vec2{2.0F, 2.0F});
}

TEST_CASE("Curve: a mix of the caller's own", "[core][curve]") {
    const std::array<CurveKey<int>, 2> keys{{{.time = 0.0F, .value = 0}, {.time = 1.0F, .value = 10}}};
    const auto nearest = [](int from, int to, f32 t) { return t < 0.5F ? from : to; };
    CHECK(sampleCurve<int>(keys, 0.4F, nearest) == 0);
    CHECK(sampleCurve<int>(keys, 0.6F, nearest) == 10);
}
