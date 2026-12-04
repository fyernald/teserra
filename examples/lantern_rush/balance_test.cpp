// The crowd's curve (balance.hpp): thin at first, growing with time and the bearer's level.

#include "balance.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
    const float toughness =
        1.0F + ((balance::kFirstLordSeconds - balance::kToughnessFrom) / balance::kToughnessSeconds);
    CHECK(balance::kLord.health * toughness * balance::lordStrength(1) < 1000.0F);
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
