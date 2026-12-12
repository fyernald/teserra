// Seeded random numbers (#626): the sequences are pinned by known answers from a reference implementation in
// another language, so a change of the generator or of a distribution is a visible break.

#include <teserra/core/random.hpp>

#include <teserra/test/assert.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <numeric>
#include <string>
#include <vector>

using namespace teserra;
using Catch::Approx;

TEST_CASE("Random: the first numbers of a seed are known", "[core][random]") {
    Random one{1};
    CHECK(one.nextU64() == 0xcfc5d07f6f03c29bULL);
    CHECK(one.nextU64() == 0xbf424132963fe08dULL);
    CHECK(one.nextU64() == 0x19a37d5757aaf520ULL);
    CHECK(one.nextU64() == 0xbf08119f05cd56d6ULL);

    Random again{1};
    CHECK(again.nextU32() == 3485847679U);
    CHECK(again.nextU32() == 3208790322U);
    CHECK(again.nextU32() == 430144855U);
    CHECK(again.nextU32() == 3204977055U);

    Random other{42};
    CHECK(other.nextU32() == 3497413967U);
    CHECK(other.nextU32() == 1369325940U);
    CHECK(other.nextU32() == 4225793275U);
}

TEST_CASE("Random: a float is exact, in [0, 1)", "[core][random]") {
    Random random{1};

    CHECK(random.nextFloat() == Approx(0.8116121292114258F).margin(1e-9));
    CHECK(random.nextFloat() == Approx(0.7471047043800354F).margin(1e-9));
    CHECK(random.nextFloat() == Approx(0.10015088319778442F).margin(1e-9));
    for (int step = 0; step < 10000; ++step) {
        const f32 value = random.nextFloat();
        REQUIRE(value >= 0.0F);
        REQUIRE(value < 1.0F);
    }
}

TEST_CASE("Random: a bounded integer sequence is known and unbiased", "[core][random]") {
    Random random{1};
    std::vector<i32> dice;
    dice.reserve(8);
    for (int roll = 0; roll < 8; ++roll) {
        dice.push_back(random.range(0, 5));
    }
    CHECK(dice == std::vector<i32>{4, 4, 0, 4, 1, 3, 5, 3});

    std::array<int, 6> counts{};
    Random many{7};
    constexpr int kRolls = 60000;
    for (int roll = 0; roll < kRolls; ++roll) {
        ++counts[static_cast<usize>(many.range(1, 6) - 1)];
    }
    for (const int count : counts) {
        CHECK(count > kRolls / 6 - 600);
        CHECK(count < kRolls / 6 + 600);
    }
}

TEST_CASE("Random: range covers its ends, negative numbers and the whole i32 range", "[core][random]") {
    Random random{3};
    bool sawLow = false;
    bool sawHigh = false;
    for (int step = 0; step < 2000; ++step) {
        const i32 value = random.range(-2, 2);
        REQUIRE(value >= -2);
        REQUIRE(value <= 2);
        sawLow = sawLow || value == -2;
        sawHigh = sawHigh || value == 2;
    }
    CHECK(sawLow);
    CHECK(sawHigh);
    CHECK(random.range(5, 5) == 5);
    static_cast<void>(random.range(INT32_MIN, INT32_MAX)); // every value, without a division by 0

    for (int step = 0; step < 1000; ++step) {
        const f32 value = random.range(-1.5F, 2.5F);
        REQUIRE(value >= -1.5F);
        REQUIRE(value < 2.5F);
    }
}

TEST_CASE("Random: streams depend on the seed and the id, not on the draws so far", "[core][random]") {
    Random random{1};
    Random fresh{1};
    static_cast<void>(random.nextU64());
    static_cast<void>(random.nextU64());

    Random first = random.stream(1);
    Random second = random.stream(2);
    Random fromFresh = fresh.stream(1);

    CHECK(first.nextU32() == 3179320534U);
    CHECK(first.nextU32() == 3202779902U);
    CHECK(first.nextU32() == 565017239U);
    CHECK(second.nextU32() == 2674900953U);
    CHECK(second.nextU32() == 1927322978U);
    CHECK(second.nextU32() == 4220525102U);
    CHECK(fromFresh.nextU32() == 3179320534U); // the same stream, whatever the parent has done
    CHECK(first.seed() != Random{1}.seed());
}

TEST_CASE("Random: the state saves and restores the sequence", "[core][random]") {
    Random random{99};
    for (int step = 0; step < 5; ++step) {
        static_cast<void>(random.nextU64());
    }
    const RandomState saved = random.state();
    const u64 next = random.nextU64();
    const u64 afterThat = random.nextU64();

    Random restored;
    restored.setState(saved);

    CHECK(restored.nextU64() == next);
    CHECK(restored.nextU64() == afterThat);
    CHECK(restored.seed() == 99U);
    CHECK(saved == saved);
}

TEST_CASE("Random: reseed starts the sequence again", "[core][random]") {
    Random random{5};
    const u64 first = random.nextU64();
    static_cast<void>(random.nextU64());

    random.reseed(5);

    CHECK(random.nextU64() == first);
}

TEST_CASE("Random: chance follows the probability", "[core][random]") {
    Random random{11};
    int hits = 0;
    constexpr int kTries = 40000;
    for (int step = 0; step < kTries; ++step) {
        hits += random.chance(0.25F) ? 1 : 0;
    }

    CHECK(hits > kTries / 4 - 600);
    CHECK(hits < kTries / 4 + 600);
    CHECK_FALSE(random.chance(0.0F));
    CHECK(random.chance(1.0F));
}

TEST_CASE("Random: points are in the disc and on the circle", "[core][random]") {
    Random random{13};
    Vec2 sum{0.0F};
    for (int step = 0; step < 4000; ++step) {
        const Vec2 inside = random.insideUnitCircle();
        REQUIRE(math::length(inside) <= 1.0F + 1e-6F);
        const Vec2 direction = random.onUnitCircle();
        REQUIRE(math::length(direction) == Approx(1.0F).margin(1e-5F));
        sum += direction;
    }
    // Directions are even: their sum stays small next to 4000.
    CHECK(math::length(sum) < 300.0F);
}

TEST_CASE("Random: shuffle gives a permutation, and the same one for the same seed", "[core][random]") {
    std::vector<int> items(50);
    std::iota(items.begin(), items.end(), 0);
    std::vector<int> other = items;

    Random first{21};
    Random second{21};
    first.shuffle(std::span<int>{items});
    second.shuffle(std::span<int>{other});

    CHECK(items == other);
    CHECK_FALSE(std::is_sorted(items.begin(), items.end()));
    std::ranges::sort(items);
    std::vector<int> expected(50);
    std::iota(expected.begin(), expected.end(), 0);
    CHECK(items == expected);

    std::vector<int> one{7};
    first.shuffle(std::span<int>{one});
    CHECK(one == std::vector<int>{7});
}

TEST_CASE("Random: pick takes an item and weighted follows the weights", "[core][random]") {
    Random random{31};
    const std::array<std::string, 3> names{"a", "b", "c"};
    std::array<int, 3> picked{};
    for (int step = 0; step < 3000; ++step) {
        const std::string& name = random.pick(std::span<const std::string>{names});
        ++picked[static_cast<usize>(name[0] - 'a')];
    }
    for (const int count : picked) {
        CHECK(count > 800);
    }

    const std::array<f32, 4> weights{1.0F, 0.0F, 3.0F, 0.0F};
    std::array<int, 4> chosen{};
    constexpr int kTries = 20000;
    for (int step = 0; step < kTries; ++step) {
        ++chosen[random.weighted(weights)];
    }
    CHECK(chosen[1] == 0);
    CHECK(chosen[3] == 0);
    CHECK(chosen[0] > kTries / 4 - 500);
    CHECK(chosen[0] < kTries / 4 + 500);
    CHECK(chosen[2] + chosen[0] == kTries);
}

#if TESERRA_ENABLE_ASSERTS
namespace {

template <class F>
std::string assertMessage(F&& action) {
    if (const auto failure = test::captureAssert(std::forward<F>(action))) {
        return std::string(failure->message());
    }
    return {};
}

} // namespace

TEST_CASE("Random: an empty range, an empty pick and all-zero weights assert", "[core][random]") {
    Random random{1};
    const std::array<f32, 2> zeros{0.0F, 0.0F};

    CHECK(assertMessage([&] { static_cast<void>(random.range(3, 2)); }) == "The range 3 to 2 is empty");
    CHECK(assertMessage([&] { static_cast<void>(random.pick(std::span<const int>{})); }) ==
          "Cannot pick from nothing");
    CHECK(assertMessage([&] { static_cast<void>(random.weighted(zeros)); }) ==
          "At least one weight must be above 0");
}
#endif
