// Easing curves (#428): every curve maps 0 to exactly 0 and 1 to exactly 1, clamps outside, and matches the
// reference values of https://easings.net in the middle.

#include <teserra/core/easing.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <limits>

using namespace teserra;
using Catch::Approx;

namespace {

constexpr std::array kAll{
    Ease::Linear,     Ease::SineIn,       Ease::SineOut,    Ease::SineInOut, Ease::QuadIn,
    Ease::QuadOut,    Ease::QuadInOut,    Ease::CubicIn,    Ease::CubicOut,  Ease::CubicInOut,
    Ease::QuartIn,    Ease::QuartOut,     Ease::QuartInOut, Ease::ExpoIn,    Ease::ExpoOut,
    Ease::ExpoInOut,  Ease::BackIn,       Ease::BackOut,    Ease::BackInOut, Ease::ElasticIn,
    Ease::ElasticOut, Ease::ElasticInOut, Ease::BounceIn,   Ease::BounceOut, Ease::BounceInOut};

struct Reference {
    Ease curve;
    f32 quarter;
    f32 half;
    f32 threeQuarters;
};

} // namespace

TEST_CASE("Easing: every curve maps 0 to 0 and 1 to 1, and clamps outside", "[core][easing]") {
    STATIC_REQUIRE(kAll.size() == static_cast<usize>(Ease::BounceInOut) + 1);
    for (const Ease curve : kAll) {
        INFO("curve " << static_cast<int>(curve));
        CHECK(ease(curve, 0.0F) == 0.0F);
        CHECK(ease(curve, 1.0F) == 1.0F);
        CHECK(ease(curve, -3.0F) == 0.0F);
        CHECK(ease(curve, 7.0F) == 1.0F);
        CHECK(ease(curve, std::numeric_limits<f32>::quiet_NaN()) == 0.0F);
        // Near the ends it is near them: no jump.
        CHECK(ease(curve, 0.001F) == Approx(0.0F).margin(0.02));
        CHECK(ease(curve, 0.999F) == Approx(1.0F).margin(0.02));
    }
}

TEST_CASE("Easing: reference values", "[core][easing]") {
    const std::array references{
        Reference{Ease::Linear, 0.25F, 0.5F, 0.75F},
        Reference{Ease::SineIn, 0.076120F, 0.292893F, 0.617317F},
        Reference{Ease::SineOut, 0.382683F, 0.707107F, 0.923880F},
        Reference{Ease::SineInOut, 0.146447F, 0.5F, 0.853553F},
        Reference{Ease::QuadIn, 0.0625F, 0.25F, 0.5625F},
        Reference{Ease::QuadOut, 0.4375F, 0.75F, 0.9375F},
        Reference{Ease::QuadInOut, 0.125F, 0.5F, 0.875F},
        Reference{Ease::CubicIn, 0.015625F, 0.125F, 0.421875F},
        // NOLINTNEXTLINE(modernize-use-std-numbers): 1 - (3/4)^3, not 1/sqrt(3)
        Reference{Ease::CubicOut, 0.578125F, 0.875F, 0.984375F},
        Reference{Ease::CubicInOut, 0.0625F, 0.5F, 0.9375F},
        Reference{Ease::QuartIn, 0.003906F, 0.0625F, 0.316406F},
        Reference{Ease::QuartOut, 0.683594F, 0.9375F, 0.996094F},
        Reference{Ease::QuartInOut, 0.03125F, 0.5F, 0.96875F},
        Reference{Ease::ExpoIn, 0.005524F, 0.03125F, 0.176777F},
        Reference{Ease::ExpoOut, 0.823223F, 0.96875F, 0.994476F},
        Reference{Ease::ExpoInOut, 0.015625F, 0.5F, 0.984375F},
        Reference{Ease::BackIn, -0.064137F, -0.087698F, 0.182590F},
        Reference{Ease::BackOut, 0.817410F, 1.087698F, 1.064137F},
        Reference{Ease::BackInOut, -0.099682F, 0.5F, 1.099682F},
        Reference{Ease::ElasticIn, -0.005524F, -0.015625F, 0.088388F},
        Reference{Ease::ElasticOut, 0.911612F, 1.015625F, 1.005524F},
        Reference{Ease::ElasticInOut, 0.011969F, 0.5F, 0.988031F},
        Reference{Ease::BounceIn, 0.027344F, 0.234375F, 0.527344F},
        Reference{Ease::BounceOut, 0.472656F, 0.765625F, 0.972656F},
        Reference{Ease::BounceInOut, 0.117188F, 0.5F, 0.882813F},
    };
    for (const Reference& reference : references) {
        INFO("curve " << static_cast<int>(reference.curve));
        CHECK(ease(reference.curve, 0.25F) == Approx(reference.quarter).margin(1e-4));
        CHECK(ease(reference.curve, 0.5F) == Approx(reference.half).margin(1e-4));
        CHECK(ease(reference.curve, 0.75F) == Approx(reference.threeQuarters).margin(1e-4));
    }
}
