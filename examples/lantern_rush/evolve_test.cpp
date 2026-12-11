// The evolutions' rules (#441): what each asks for, and that the two halves are both needed.

#include "evolve.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace lantern;

namespace {

CardLevels levelsOf(Upgrade first, teserra::u32 firstLevel, Upgrade second, teserra::u32 secondLevel) {
    CardLevels levels{};
    levels[static_cast<teserra::usize>(first)] = firstLevel;
    levels[static_cast<teserra::usize>(second)] = secondLevel;
    return levels;
}

} // namespace

TEST_CASE("Lantern Rush: an evolution needs a level of both of its cards", "[lantern_rush][evolve]") {
    for (const EvolutionSpec& spec : kEvolutions) {
        CHECK(evolves(spec, levelsOf(spec.first, spec.firstLevel, spec.second, spec.secondLevel)));
        CHECK(evolves(spec, levelsOf(spec.first, spec.firstLevel + 5, spec.second, spec.secondLevel + 5)));
        // One half short, either one.
        CHECK_FALSE(evolves(spec, levelsOf(spec.first, spec.firstLevel - 1, spec.second, spec.secondLevel)));
        CHECK_FALSE(evolves(spec, levelsOf(spec.first, spec.firstLevel, spec.second, spec.secondLevel - 1)));
        // Neither.
        CHECK_FALSE(evolves(spec, CardLevels{}));
    }
}

TEST_CASE("Lantern Rush: the evolutions are told apart, each with a name and a banner",
          "[lantern_rush][evolve]") {
    for (teserra::usize i = 0; i < kEvolutionCount; ++i) {
        CHECK_FALSE(kEvolutions[i].name.empty());
        CHECK(kEvolutions[i].banner.find(kEvolutions[i].name) != std::string_view::npos);
        CHECK(kEvolutions[i].first != kEvolutions[i].second);
        for (teserra::usize j = i + 1; j < kEvolutionCount; ++j) {
            CHECK(kEvolutions[i].name != kEvolutions[j].name);
        }
    }
}

TEST_CASE("Lantern Rush: evolutionsOf lists the evolutions reached and no others", "[lantern_rush][evolve]") {
    const EvolutionSpec& lance = kEvolutions[static_cast<teserra::usize>(Evolution::Lance)];
    const auto reached =
        evolutionsOf(levelsOf(lance.first, lance.firstLevel, lance.second, lance.secondLevel));
    CHECK(reached[static_cast<teserra::usize>(Evolution::Lance)]);
    CHECK_FALSE(reached[static_cast<teserra::usize>(Evolution::Ring)]);
    CHECK_FALSE(reached[static_cast<teserra::usize>(Evolution::Hive)]);
    for (const bool each : evolutionsOf(CardLevels{})) {
        CHECK_FALSE(each);
    }
}

TEST_CASE("Lantern Rush: an evolved weapon is stronger than the plain one", "[lantern_rush][evolve]") {
    CHECK(balance::kLanceDamage > 1.0F);
    CHECK(balance::kLancePierce > 0);
    CHECK(balance::kRingScale > 1.0F);
    CHECK(balance::kRingDamage > 1.0F);
    CHECK(balance::kHiveSparks > 0);
    CHECK(balance::kHiveDamage > 1.0F);
}
