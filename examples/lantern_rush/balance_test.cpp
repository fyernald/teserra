// The crowd's curve (balance.hpp): thin at first, growing with time and the bearer's level.

#include "balance.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace balance = lantern::balance;

TEST_CASE("Lantern Rush: the opening is calm", "[lantern_rush][balance]") {
    // The first seconds at level 1, and a good first minute: a goblin or less a second, a handful at once.
    CHECK(balance::spawnsPerSecond(balance::heat(1, 0.0F)) < 0.5F);
    CHECK(balance::maxAlive(balance::heat(1, 0.0F)) <= 10);
    CHECK(balance::spawnsPerSecond(balance::heat(4, 60.0F)) < 1.2F);
    CHECK(balance::maxAlive(balance::heat(4, 60.0F)) < 30);
}

TEST_CASE("Lantern Rush: the crowd grows with time and level into a horde", "[lantern_rush][balance]") {
    CHECK(balance::heat(1, 120.0F) > balance::heat(1, 60.0F));
    CHECK(balance::heat(13, 60.0F) > balance::heat(1, 60.0F));
    for (int step = 0; step < 40; ++step) {
        const float hot = static_cast<float>(step);
        CHECK(balance::spawnsPerSecond(hot + 1.0F) >= balance::spawnsPerSecond(hot));
        CHECK(balance::maxAlive(hot + 1.0F) >= balance::maxAlive(hot));
    }
    // Ten minutes in, at level 25: a horde.
    CHECK(balance::spawnsPerSecond(balance::heat(25, 600.0F)) > 20.0F);
    CHECK(balance::maxAlive(balance::heat(25, 600.0F)) > 450);
    CHECK(balance::maxAlive(1000.0F) == 600);
    CHECK(balance::spawnsPerSecond(1000.0F) == 30.0F);
}

TEST_CASE("Lantern Rush: levels start cheap and ask for much more later", "[lantern_rush][balance]") {
    CHECK(balance::xpForNextLevel(1) == 5);
    CHECK(balance::xpForNextLevel(10) == 48);
    CHECK(balance::xpForNextLevel(30) == 288);
}

TEST_CASE("Lantern Rush: the crowd hits harder as time passes", "[lantern_rush][balance]") {
    CHECK(balance::contactDamage(1, 0.0F) == balance::kContactDamage + balance::kContactDamagePerShade);
    CHECK(balance::contactDamage(1, 600.0F) > 1.9F * balance::contactDamage(1, 0.0F));
    CHECK(balance::contactDamage(100, 0.0F) == balance::contactDamage(balance::kContactCrowd, 0.0F));
}

TEST_CASE("Lantern Rush: the first levels of an upgrade are as strong as before", "[lantern_rush][balance]") {
    using Catch::Approx;
    CHECK(balance::damageFactor(1) == Approx(1.25F));
    CHECK(balance::damageFactor(5) == Approx(std::pow(1.25F, 5.0F)));
    CHECK(balance::fireInterval(1) == Approx(balance::kFireInterval * balance::kFireIntervalStep));
    CHECK(balance::speed(1) == Approx(balance::kSpeed * balance::kSpeedStep));
    CHECK(balance::pickupRadius(1) == Approx(balance::kPickupRadius * balance::kReachStep));
    CHECK(balance::arrows(3) == 4);
    CHECK(balance::emberDamage(4) == Approx(balance::kEmberDamage + (3.0F * balance::kEmberDamagePerExtra)));
}

TEST_CASE("Lantern Rush: every upgrade can be taken fifty times", "[lantern_rush][balance]") {
    for (unsigned level = 0; level < 50; ++level) {
        // Each level helps or leaves things as they are, and nothing runs away.
        CHECK(balance::damageFactor(level + 1) > balance::damageFactor(level));
        CHECK(balance::damageFactor(level + 1) < 40.0F);
        CHECK(balance::fireInterval(level + 1) <= balance::fireInterval(level));
        CHECK(balance::fireInterval(level + 1) >= balance::kFireIntervalFloor);
        CHECK(balance::speed(level + 1) >= balance::speed(level));
        CHECK(balance::speed(level + 1) <= balance::kSpeed * (1.0F + balance::kSpeedGain));
        CHECK(balance::pickupRadius(level + 1) >= balance::pickupRadius(level));
        CHECK(balance::pickupRadius(level + 1) <= balance::kPickupRadius * (1.0F + balance::kReachGain));
        CHECK(balance::arrowDamage(0, level + 1) >= balance::arrowDamage(0, level));
        CHECK(balance::arrows(level + 1) <= lantern::kMaxArrows);
        CHECK(balance::embers(level + 1) <= lantern::kMaxEmbers);
        CHECK(balance::emberDamage(level + 2) > balance::emberDamage(level + 1));
        CHECK(balance::pulseDamage(level + 2) > balance::pulseDamage(level + 1));
        CHECK(balance::pulseInterval(level + 1) >= 3.5F);
        CHECK(balance::pulseRadius(level + 1) <= 6.0F);
    }
    // Arrows past the most a shot has make all of them stronger.
    CHECK(balance::arrows(50) == lantern::kMaxArrows);
    CHECK(balance::arrowDamage(0, lantern::kMaxArrows) > balance::arrowDamage(0, lantern::kMaxArrows - 1));
}

TEST_CASE("Lantern Rush: without a level, the later cards do nothing", "[lantern_rush][balance]") {
    CHECK(balance::jumps(0) == 0);
    CHECK(balance::strikes(0) == 0);
    CHECK(balance::auraRadius(0) == 0.0F);
    CHECK(balance::bounces(0) == 0);
    CHECK(balance::arrowSeconds(0) == balance::kArrowSeconds);
    CHECK(balance::knockbackFactor(0) == 1.0F);
    CHECK(balance::leechShare(0) == 0.0F);
    CHECK(balance::leechPerSecond(0) == 0.0F);
    CHECK(balance::might(0) == 1.0F);
}

TEST_CASE("Lantern Rush: what the first levels of the later cards give", "[lantern_rush][balance]") {
    using Catch::Approx;
    CHECK(balance::jumps(1) == 2);
    CHECK(balance::jumpShare(1) == Approx(0.4F));
    CHECK(balance::strikes(1) == 1);
    CHECK(balance::strikeDamage(1) == Approx(20.0F));
    CHECK(balance::strikeInterval(1) == Approx(4.5F));
    CHECK(balance::auraRadius(1) == Approx(1.6F));
    CHECK(balance::auraDamage(1) == Approx(3.0F));
    CHECK(balance::bounces(1) == 1);
    CHECK(balance::arrowSeconds(1) == Approx(balance::kArrowSeconds + 0.15F));
    CHECK(balance::freezeSeconds(1) == Approx(0.6F));
    CHECK(balance::freezeSeconds(2) == Approx(0.75F));
    CHECK(balance::knockbackFactor(1) == Approx(1.4F));
    CHECK(balance::leechShare(1) == Approx(0.012F));
    CHECK(balance::might(1) == Approx(1.15F));
}

TEST_CASE("Lantern Rush: no card runs out of levels", "[lantern_rush][balance]") {
    // Something of every card still grows with each of its first twenty levels, and stays in bounds at fifty.
    for (unsigned level = 1; level < 20; ++level) {
        CHECK(balance::jumpShare(level + 1) > balance::jumpShare(level));
        CHECK(balance::strikeDamage(level + 1) > balance::strikeDamage(level));
        CHECK(balance::strikeInterval(level + 1) < balance::strikeInterval(level));
        CHECK(balance::auraRadius(level + 1) > balance::auraRadius(level));
        CHECK(balance::auraDamage(level + 1) > balance::auraDamage(level));
        CHECK(balance::arrowSeconds(level + 1) > balance::arrowSeconds(level));
        CHECK(balance::freezeSeconds(level + 1) > balance::freezeSeconds(level));
        CHECK(balance::poisonDamage(level + 1) > balance::poisonDamage(level));
        CHECK(balance::burnDamage(level + 1) > balance::burnDamage(level));
        CHECK(balance::knockbackFactor(level + 1) > balance::knockbackFactor(level));
        CHECK(balance::leechPerSecond(level + 1) > balance::leechPerSecond(level));
        CHECK(balance::might(level + 1) > balance::might(level));
    }
    CHECK(balance::jumps(50) == lantern::kMaxJumps);
    CHECK(balance::strikes(50) == lantern::kMaxStrikes);
    CHECK(balance::bounces(50) == lantern::kMaxBounces);
    CHECK(balance::strikeInterval(50) >= 1.5F);
    CHECK(balance::auraRadius(50) <= 4.0F);
    CHECK(balance::arrowSeconds(50) <= 3.0F);
    CHECK(balance::freezeSeconds(50) <= 2.0F);
    CHECK(balance::knockbackFactor(50) <= 3.5F);
    CHECK(balance::leechShare(50) <= 0.08F);
}

TEST_CASE("Lantern Rush: arrows are removed just past the edge of the view", "[lantern_rush][balance]") {
    // A view 24 wide and 13.5 high around the camera.
    constexpr float kHalfWidth = 12.0F;
    constexpr float kHalfHeight = 6.75F;
    constexpr float kMargin = balance::kArrowViewMargin;
    const auto out = [&](float x, float y) { return balance::arrowOutOfView(x, y, kHalfWidth, kHalfHeight); };

    // Anything in the view, and in the margin around it, flies on.
    CHECK_FALSE(out(0.0F, 0.0F));
    CHECK_FALSE(out(kHalfWidth, kHalfHeight));
    CHECK_FALSE(out(-kHalfWidth - kMargin, kHalfHeight + kMargin));
    CHECK_FALSE(out(kHalfWidth + kMargin, -kHalfHeight - kMargin));
    // Past the margin on any side, it goes.
    CHECK(out(kHalfWidth + kMargin + 0.01F, 0.0F));
    CHECK(out(-kHalfWidth - kMargin - 0.01F, 0.0F));
    CHECK(out(0.0F, kHalfHeight + kMargin + 0.01F));
    CHECK(out(0.0F, -kHalfHeight - kMargin - 0.01F));
    // The margin is small: well under a screen, so nothing is felled far from the eye.
    CHECK(kMargin > 0.0F);
    CHECK(kMargin < 2.0F);
    // A wider view lets an arrow fly farther sideways, and a narrower one less.
    CHECK_FALSE(balance::arrowOutOfView(14.0F, 0.0F, 16.0F, kHalfHeight));
    CHECK(balance::arrowOutOfView(14.0F, 0.0F, 12.0F, kHalfHeight));
}

TEST_CASE("Lantern Rush: the chief's countdown ends when the chief is due", "[lantern_rush][balance]") {
    constexpr float kDue = 150.0F;
    // Time left, and zero from the moment the chief is due on, never below.
    CHECK(balance::chiefDueIn(0.0F, kDue) == 150.0F);
    CHECK(balance::chiefDueIn(100.5F, kDue) == Catch::Approx(49.5F));
    CHECK(balance::chiefDueIn(kDue, kDue) == 0.0F);
    CHECK(balance::chiefDueIn(kDue + 30.0F, kDue) == 0.0F);
    // The countdown reaches zero on exactly the frame the chief spawns (the same rule decides both).
    for (int step = 0; step < 540; ++step) {
        const float seconds = static_cast<float>(step) * 0.37F;
        CHECK((balance::chiefDueIn(seconds, kDue) == 0.0F) == balance::chiefIsDue(seconds, kDue));
        CHECK(balance::chiefDueIn(seconds, kDue) >= 0.0F);
    }
    CHECK_FALSE(balance::chiefIsDue(kDue - 0.001F, kDue));
    CHECK(balance::chiefIsDue(kDue, kDue));
    // The first chief is due at 2:30 and the next 2 minutes after one spawns.
    CHECK(balance::kFirstLordSeconds == 150.0F);
    CHECK(balance::chiefDueIn(0.0F, balance::kFirstLordSeconds) == 150.0F);
    CHECK(balance::chiefDueIn(150.0F, 150.0F + balance::kLordEverySeconds) == 120.0F);
}

TEST_CASE("Lantern Rush: the countdown shows whole seconds, rounded up", "[lantern_rush][balance]") {
    CHECK(balance::countdownSeconds(0.0F) == 0);
    CHECK(balance::countdownSeconds(-3.0F) == 0);
    // It reads 1 until the chief is due, then 0.
    CHECK(balance::countdownSeconds(0.01F) == 1);
    CHECK(balance::countdownSeconds(1.0F) == 1);
    CHECK(balance::countdownSeconds(1.01F) == 2);
    CHECK(balance::countdownSeconds(41.2F) == 42);
    CHECK(balance::countdownSeconds(42.0F) == 42);
    CHECK(balance::countdownSeconds(120.0F) == 120);
    // It never skips a second going down.
    unsigned last = balance::countdownSeconds(150.0F);
    for (int step = 0; step < 3000; ++step) {
        const float left = 150.0F - (static_cast<float>(step) * 0.05F);
        const unsigned shown = balance::countdownSeconds(left);
        CHECK(shown <= last);
        CHECK(last - shown <= 1);
        last = shown;
    }
}

TEST_CASE("Lantern Rush: the first chiefs are far weaker than later ones", "[lantern_rush][balance]") {
    CHECK(balance::lordStrength(1) == 0.3F);
    CHECK(balance::lordStrength(4) == 1.0F);
    for (teserra::u32 number = 2; number < 10; ++number) {
        CHECK(balance::lordStrength(number) > balance::lordStrength(number - 1));
    }
    // The first one, at 150 s, has under a thousand health instead of three thousand.
    CHECK(balance::kLord.health * balance::chiefHealthFactor(balance::kFirstLordSeconds) *
              balance::lordStrength(1) <
          1000.0F);
}

TEST_CASE("Lantern Rush: every level of the shield comes back sooner, up to the fifth",
          "[lantern_rush][balance]") {
    CHECK(balance::shieldRecharge(1) == balance::kShieldRecharge);
    for (teserra::u32 level = 2; level <= lantern::kShieldLevels; ++level) {
        CHECK(balance::shieldRecharge(level) < balance::shieldRecharge(level - 1));
    }
    // The fifth is the last: nothing past it is quicker, and none is ever instant.
    CHECK(balance::shieldRecharge(lantern::kShieldLevels + 1) ==
          balance::shieldRecharge(lantern::kShieldLevels));
    CHECK(balance::shieldRecharge(100) == balance::shieldRecharge(lantern::kShieldLevels));
    CHECK(balance::shieldRecharge(lantern::kShieldLevels) > 5.0F);
    // A shield not yet taken counts as the first.
    CHECK(balance::shieldRecharge(0) == balance::shieldRecharge(1));
    // The card is Rare and ends at the fifth level.
    CHECK(lantern::kUpgrades[static_cast<teserra::usize>(lantern::Upgrade::Shield)].rarity ==
          lantern::Rarity::Rare);
    CHECK(lantern::atLastLevel(lantern::Upgrade::Shield, lantern::kShieldLevels));
    CHECK_FALSE(lantern::atLastLevel(lantern::Upgrade::Shield, lantern::kShieldLevels - 1));
}

TEST_CASE("Lantern Rush: the Orbit and Swarm cards are Rare and end at the fifth level",
          "[lantern_rush][balance]") {
    for (const lantern::Upgrade card : {lantern::Upgrade::Orbit, lantern::Upgrade::Swarm}) {
        CHECK(lantern::kUpgrades[static_cast<teserra::usize>(card)].rarity == lantern::Rarity::Rare);
        CHECK(lantern::atLastLevel(card, 5));
        CHECK_FALSE(lantern::atLastLevel(card, 4));
    }
}

TEST_CASE("Lantern Rush: later chiefs take a real fight", "[lantern_rush][balance]") {
    // The first two stay as #483 made them, whatever the bearer hits for.
    CHECK(balance::lordStrength(1) == 0.3F);
    CHECK(balance::lordStrength(2) == 0.5F);
    CHECK(balance::lordGrit(1, 200.0F) == 1.0F);
    CHECK(balance::lordGrit(2, 200.0F) == 1.0F);
    // Past them, a bearer who hits harder meets a tougher chief, and one who hits as at the start meets none.
    CHECK(balance::lordGrit(3, balance::kBoltDamage) == 1.0F);
    CHECK(balance::lordGrit(3, balance::kBoltDamage * 0.5F) == 1.0F);
    CHECK(balance::lordGrit(3, balance::kBoltDamage * 3.0F) == Catch::Approx(2.0F));
    for (teserra::u32 number = 3; number < 10; ++number) {
        CHECK(balance::lordGrit(number, 40.0F) > balance::lordGrit(number, 20.0F));
    }
    // Each chief after the fourth holds out longer than the one before, at the same time of the round.
    for (teserra::u32 number = 5; number < 12; ++number) {
        CHECK(balance::lordStrength(number) > balance::lordStrength(number - 1));
    }
    // The fourth, at 510 s, has many times the health of the first, at 150 s, for the same bearer.
    const float first = balance::chiefHealthFactor(150.0F) * balance::lordStrength(1);
    const float fourth = balance::chiefHealthFactor(510.0F) * balance::lordStrength(4);
    CHECK(fourth > 8.0F * first);
}

TEST_CASE("Lantern Rush: a chief hits harder the later it comes", "[lantern_rush][balance]") {
    // The first two hit as their base says.
    CHECK(balance::chiefHit(20.0F, 1) == 20.0F);
    CHECK(balance::chiefHit(20.0F, 2) == 20.0F);
    // Then a quarter more for each, to three times the base and no further.
    CHECK(balance::chiefHit(20.0F, 3) == Catch::Approx(25.0F));
    CHECK(balance::chiefHit(20.0F, 4) == Catch::Approx(30.0F));
    for (teserra::u32 number = 2; number < 30; ++number) {
        CHECK(balance::chiefHit(20.0F, number) >= balance::chiefHit(20.0F, number - 1));
        CHECK(balance::chiefHit(20.0F, number) <= 20.0F * balance::kLordHitMost);
    }
    CHECK(balance::chiefHit(20.0F, 100) == Catch::Approx(60.0F));
}

TEST_CASE("Lantern Rush: chiefs grow by time alone, not by the crowd's curve", "[lantern_rush][balance]") {
    CHECK(balance::chiefHealthFactor(0.0F) == 1.0F);
    CHECK(balance::chiefHealthFactor(balance::kToughnessFrom) == 1.0F);
    CHECK(balance::chiefHealthFactor(balance::kToughnessFrom + 60.0F) == 2.0F);
    CHECK(balance::chiefHealthFactor(600.0F) < balance::healthFactor(1, 600.0F));
}

TEST_CASE("Lantern Rush: bombs grow stronger without limit and wider up to one", "[lantern_rush][balance]") {
    CHECK(balance::blastRadius(1) == 1.0F);
    CHECK(balance::blastDamage(1) == 10.0F);
    for (teserra::u32 level = 2; level < 40; ++level) {
        CHECK(balance::blastRadius(level) >= balance::blastRadius(level - 1));
        CHECK(balance::blastRadius(level) <= 2.5F);
        CHECK(balance::blastDamage(level) > balance::blastDamage(level - 1));
    }
}

TEST_CASE("Lantern Rush: the burning trail grows hotter, longer and longer lasting",
          "[lantern_rush][balance]") {
    for (teserra::u32 level = 2; level < 40; ++level) {
        CHECK(balance::burnDamage(level) > balance::burnDamage(level - 1));
        CHECK(balance::patchSeconds(level) >= balance::patchSeconds(level - 1));
        CHECK(balance::trailBurnSeconds(level) >= balance::trailBurnSeconds(level - 1));
        CHECK(balance::patchSeconds(level) <= 5.0F);
    }
}

TEST_CASE("Lantern Rush: ghosts come one by one up to a few, and reach farther", "[lantern_rush][balance]") {
    CHECK(balance::ghosts(0) == 0);
    CHECK(balance::ghosts(1) == 1);
    CHECK(balance::ghosts(100) == balance::kMaxGhosts);
    CHECK(balance::ghostReach(2) > balance::ghostReach(1));
    CHECK(balance::ghostReach(100) == 8.0F);
    CHECK(balance::ghostDamage(2) > balance::ghostDamage(1));
}

TEST_CASE("Lantern Rush: goblins keep their health for the first minute", "[lantern_rush][balance]") {
    // One bolt takes a Shade, whatever the level, until the first minute is over.
    for (unsigned level = 1; level <= 30; ++level) {
        CHECK(balance::healthFactor(level, 0.0F) == 1.0F);
        CHECK(balance::healthFactor(level, balance::kToughnessFrom) == 1.0F);
    }
    CHECK(balance::healthFactor(1, balance::kToughnessFrom + 60.0F) ==
          Catch::Approx(1.0F + balance::kHealthPerMinute));
}

TEST_CASE("Lantern Rush: goblin health never goes down with time or level", "[lantern_rush][balance]") {
    for (unsigned level = 1; level <= 40; ++level) {
        for (int step = 0; step < 100; ++step) {
            const float seconds = static_cast<float>(step) * 7.0F;
            CHECK(balance::healthFactor(level, seconds + 7.0F) >= balance::healthFactor(level, seconds));
            CHECK(balance::healthFactor(level + 1, seconds) >= balance::healthFactor(level, seconds));
        }
    }
    // A level of 0 counts as the first.
    CHECK(balance::healthFactor(0, 300.0F) == balance::healthFactor(1, 300.0F));
    // Later and higher is much tougher than before: a goblin of minute 10 at level 25 is over 20 times its
    // base.
    CHECK(balance::healthFactor(25, 600.0F) > 20.0F);
    CHECK(balance::healthFactor(1, 300.0F) == Catch::Approx(7.0F));
}

TEST_CASE("Lantern Rush: goblins never outrun the bearer", "[lantern_rush][balance]") {
    const std::array<balance::EnemyStats, 3> kinds{balance::kShade, balance::kWisp, balance::kBrute};
    for (const balance::EnemyStats& kind : kinds) {
        // Even with the most of its speed's jitter.
        const float base = kind.speed + 0.4F;
        float last = 0.0F;
        for (int step = 0; step < 200; ++step) {
            const float seconds = static_cast<float>(step) * 30.0F;
            for (unsigned level = 1; level <= 60; level += 7) {
                const float speed = balance::enemySpeed(base, level, seconds);
                CHECK(speed < balance::kSpeed);
                CHECK(speed >= std::min(base, balance::kEnemySpeedCap));
                CHECK(speed >= balance::enemySpeed(base, level, seconds - (seconds > 0.0F ? 30.0F : 0.0F)));
                CHECK(balance::enemySpeed(base, level + 1, seconds) >= speed);
            }
            last = balance::enemySpeed(base, 1, seconds);
        }
        CHECK(last <= balance::kEnemySpeedCap);
    }
    // A slow goblin does speed up with time, a little.
    CHECK(balance::enemySpeed(balance::kShade.speed, 1, 0.0F) == balance::kShade.speed);
    CHECK(balance::enemySpeed(balance::kShade.speed, 1, 600.0F) > balance::kShade.speed);
    CHECK(balance::enemySpeed(balance::kShade.speed, 1, 600.0F) < 1.2F * balance::kShade.speed);
}

TEST_CASE("Lantern Rush: the crowd hits harder as the bearer levels", "[lantern_rush][balance]") {
    // The same as before at the first level; harder at a higher one, and never softer later.
    CHECK(balance::contactDamage(3, 120.0F, 1) == balance::contactDamage(3, 120.0F));
    CHECK(balance::contactDamage(3, 120.0F, 11) > balance::contactDamage(3, 120.0F, 1));
    CHECK(balance::contactDamage(3, 120.0F, 11) < 1.5F * balance::contactDamage(3, 120.0F, 1));
    CHECK(balance::contactDamage(3, 300.0F, 11) > balance::contactDamage(3, 120.0F, 11));
}
