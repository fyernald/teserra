// The relics (#499): three different ones are offered, and each has a strength and a price.

#include "relics.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lantern;

TEST_CASE("Lantern Rush: three different relics are offered", "[lantern_rush][relics]") {
    float next = 0.0F;
    const auto random = [&next] {
        next += 0.29F;
        next -= next >= 1.0F ? 1.0F : 0.0F;
        return next;
    };
    for (int draw = 0; draw < 60; ++draw) {
        const auto three = drawRelics(random);
        CHECK(three[0] != three[1]);
        CHECK(three[0] != three[2]);
        CHECK(three[1] != three[2]);
    }
    // The ends of the random range stay inside the set.
    const auto low = drawRelics([] { return 0.0F; });
    const auto high = drawRelics([] { return 0.999999F; });
    CHECK(static_cast<std::size_t>(low[2]) < kRelicCount);
    CHECK(static_cast<std::size_t>(high[0]) < kRelicCount);
}

TEST_CASE("Lantern Rush: every relic gives something and costs something", "[lantern_rush][relics]") {
    for (const RelicSpec& relic : kRelics) {
        const RelicEffects& fx = relic.effects;
        INFO(relic.name);
        CHECK((fx.damage > 1.0F || fx.chiefDamage > 1.0F || fx.reach > 1.0F || fx.speed > 1.0F ||
               fx.dashRecovery > 1.0F || fx.chest || fx.burningSteps));
        CHECK((fx.damage < 1.0F || fx.health < 1.0F || fx.healing < 1.0F || fx.goblinSpeed > 1.0F ||
               fx.goblinHealth > 1.0F));
        CHECK_FALSE(relic.name.empty());
        CHECK_FALSE(relic.good.empty());
        CHECK_FALSE(relic.price.empty());
    }
}
