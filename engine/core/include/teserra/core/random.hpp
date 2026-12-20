#pragma once

// Seeded random numbers (docs/architecture/ecs.md#determinism): the same seed gives the same numbers on every
// platform and compiler, because the generator and every distribution are written here with integer
// operations, not taken from <random> (whose distributions differ between standard libraries).
//
//     Random random{seed};
//     const i32 damage = random.range(3, 6);         // 3, 4, 5 or 6
//     if (random.chance(0.25F)) { dropLoot(); }
//     Random loot = random.stream(kLootStream);       // independent of what `random` rolls
//
// Floating point caveat: nextFloat() and the integer functions are bit-exact everywhere; insideUnitCircle()
// and onUnitCircle() use only +, * and a correctly rounded sqrt and division, so they are too unless the
// compiler fuses multiply-add or reorders floating point (-ffast-math), which the engine does not do.

#include <teserra/core/assert.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <span>
#include <utility>

namespace teserra {

/// Everything needed to continue a Random where it was: for saves and replays.
struct RandomState {
    /// The seed the sequence started from.
    u64 seed = 1;
    /// The four words of the generator's state.
    std::array<u64, 4> words{};

    /// Whether the seed and the words are equal.
    friend bool operator==(const RandomState&, const RandomState&) = default;
};

/// A xoshiro256++ generator seeded through SplitMix64. Cheap to copy (40 bytes), allocates nothing, and is
/// not thread safe: give each thread or system its own stream().
class Random {
public:
    /// Starts the sequence of `seed`. Any seed is fine, 0 included.
    explicit Random(u64 seed = 1) noexcept { reseed(seed); }

    /// Starts the sequence of `seed` again.
    void reseed(u64 seed) noexcept;
    /// The seed the sequence started from.
    [[nodiscard]] u64 seed() const noexcept { return m_seed; }

    /// A generator for the stream `id` of this seed: it depends on the seed and the id only, not on how many
    /// numbers this one has produced, so adding a random call somewhere does not change another stream.
    [[nodiscard]] Random stream(u64 id) const noexcept;

    /// The state to save, to continue the sequence from where it is now.
    [[nodiscard]] RandomState state() const noexcept { return {.seed = m_seed, .words = m_words}; }
    /// Continues the sequence of a state that state() gave: the next numbers are the ones it would have
    /// given.
    void setState(const RandomState& state) noexcept {
        m_seed = state.seed;
        m_words = state.words;
    }

    /// The next 64 random bits.
    [[nodiscard]] u64 nextU64() noexcept;
    /// The high 32 bits of nextU64(), which are the better ones.
    [[nodiscard]] u32 nextU32() noexcept { return static_cast<u32>(nextU64() >> 32U); }
    /// 0 up to but not including 1, in steps of 2^-24, so every value is exact in f32.
    [[nodiscard]] f32 nextFloat() noexcept;

    /// A whole number from `min` to `max`, both included, without bias. `min` must not be above `max`.
    [[nodiscard]] i32 range(i32 min, i32 max);
    /// From `min` up to but not including `max`.
    [[nodiscard]] f32 range(f32 min, f32 max) noexcept { return min + (nextFloat() * (max - min)); }
    /// True with the probability `probability` (0 never, 1 always).
    [[nodiscard]] bool chance(f32 probability) noexcept { return nextFloat() < probability; }

    /// A point of the unit disc, evenly, by rejection sampling.
    [[nodiscard]] Vec2 insideUnitCircle() noexcept;
    /// A point on the unit circle: a direction, evenly.
    [[nodiscard]] Vec2 onUnitCircle() noexcept;

    /// Puts `items` in a random order (Fisher-Yates), using only this generator's integers.
    template <class T>
    void shuffle(std::span<T> items) {
        for (usize last = items.size(); last > 1; --last) {
            std::swap(items[last - 1], items[bounded(static_cast<u32>(last))]);
        }
    }

    /// One of `items`, chosen evenly. `items` must not be empty.
    template <class T>
    [[nodiscard]] const T& pick(std::span<const T> items) {
        TESERRA_ASSERT(!items.empty(), "Cannot pick from nothing");
        return items[bounded(static_cast<u32>(items.size()))];
    }

    /// The index of one weight, chosen in proportion to the weights; an entry of 0 is never chosen. The
    /// weights must not be negative, and not all 0.
    [[nodiscard]] usize weighted(std::span<const f32> weights);

private:
    /// 0 up to but not including `bound` (which is above 0), without bias.
    [[nodiscard]] u32 bounded(u32 bound);

    u64 m_seed = 1;
    std::array<u64, 4> m_words{};
};

} // namespace teserra
