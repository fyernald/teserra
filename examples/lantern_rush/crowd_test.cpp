// Keeping goblins apart (crowd.hpp).

#include "crowd.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using lantern::CrowdGrid;
using teserra::Vec2;

TEST_CASE("Lantern Rush: overlapping bodies are pushed apart", "[lantern_rush][crowd]") {
    CrowdGrid crowd;
    crowd.add({5.0F, 5.0F}, 0.5F);
    crowd.add({5.6F, 5.0F}, 0.5F);
    crowd.add({20.0F, 5.0F}, 0.5F);
    crowd.build({96.0F, 72.0F});

    // They overlap by 0.4 and share it.
    CHECK(crowd.push(0, 16).x == Approx(-0.2F));
    CHECK(crowd.push(1, 16).x == Approx(0.2F));
    CHECK(crowd.push(0, 16).y == Approx(0.0F));
    CHECK(crowd.push(2, 16) == Vec2{});
}

TEST_CASE("Lantern Rush: a larger neighbor pushes more", "[lantern_rush][crowd]") {
    CrowdGrid crowd;
    crowd.add({5.0F, 5.0F}, 0.3F);
    crowd.add({5.0F, 5.6F}, 0.9F);
    crowd.build({96.0F, 72.0F});

    CHECK(crowd.push(0, 16).y == Approx(-0.6F * 0.75F));
    CHECK(crowd.push(1, 16).y == Approx(0.6F * 0.25F));
}

TEST_CASE("Lantern Rush: bodies on one spot part, also at the area's edges", "[lantern_rush][crowd]") {
    CrowdGrid crowd;
    crowd.add({-1.0F, 500.0F}, 0.4F);
    crowd.add({-1.0F, 500.0F}, 0.4F);
    crowd.build({96.0F, 72.0F});

    CHECK(crowd.push(0, 16).x > 0.0F);
    CHECK(crowd.push(1, 16).x < 0.0F);
}

TEST_CASE("Lantern Rush: a body looks at a limited number of neighbors", "[lantern_rush][crowd]") {
    CrowdGrid crowd;
    crowd.add({5.0F, 5.0F}, 0.4F);
    for (int i = 0; i < 100; ++i) {
        crowd.add({5.1F, 5.0F}, 0.4F);
    }
    crowd.build({96.0F, 72.0F});

    // Three of the hundred, each overlapping by 0.7 and pushing half of it.
    CHECK(crowd.push(0, 3).x == Approx(-3.0F * 0.35F));
    crowd.clear();
    CHECK(crowd.size() == 0);
}
