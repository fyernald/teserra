#include <teserra/core/random.hpp>

namespace teserra {

namespace {

constexpr u64 kGoldenGamma = 0x9E3779B97F4A7C15ULL;

// SplitMix64: advances `state` and returns the next output. Seeds the generator's four words from one number.
u64 splitMix64(u64& state) noexcept {
    state += kGoldenGamma;
    u64 z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

constexpr u64 rotateLeft(u64 value, unsigned count) noexcept {
    return (value << count) | (value >> (64U - count));
}

} // namespace

void Random::reseed(u64 seed) noexcept {
    m_seed = seed;
    u64 sequence = seed;
    for (u64& word : m_words) {
        word = splitMix64(sequence);
    }
}

Random Random::stream(u64 id) const noexcept {
    u64 mixed = m_seed ^ (id * 0xD6E8FEB86659FD93ULL);
    return Random{splitMix64(mixed)};
}

u64 Random::nextU64() noexcept {
    // xoshiro256++.
    const u64 result = rotateLeft(m_words[0] + m_words[3], 23U) + m_words[0];
    const u64 shifted = m_words[1] << 17U;
    m_words[2] ^= m_words[0];
    m_words[3] ^= m_words[1];
    m_words[1] ^= m_words[2];
    m_words[0] ^= m_words[3];
    m_words[2] ^= shifted;
    m_words[3] = rotateLeft(m_words[3], 45U);
    return result;
}

f32 Random::nextFloat() noexcept {
    return static_cast<f32>(nextU32() >> 8U) * (1.0F / 16777216.0F);
}

u32 Random::bounded(u32 bound) {
    TESERRA_ASSERT(bound > 0, "The bound of a random number must be above 0");
    // Lemire's multiply and reject: no modulo bias, and a division only on the rare retry path.
    u64 product = static_cast<u64>(nextU32()) * bound;
    auto low = static_cast<u32>(product);
    if (low < bound) {
        const u32 threshold = (0U - bound) % bound;
        while (low < threshold) {
            product = static_cast<u64>(nextU32()) * bound;
            low = static_cast<u32>(product);
        }
    }
    return static_cast<u32>(product >> 32U);
}

i32 Random::range(i32 min, i32 max) {
    TESERRA_ASSERT(min <= max, "The range {} to {} is empty", min, max);
    // The count of whole numbers, which is 2^32 (so 0 as a u32) only for the full range.
    const u32 count = static_cast<u32>(max) - static_cast<u32>(min) + 1U;
    const u32 offset = count == 0 ? nextU32() : bounded(count);
    return static_cast<i32>(static_cast<u32>(min) + offset);
}

Vec2 Random::insideUnitCircle() noexcept {
    for (;;) {
        const Vec2 point{(nextFloat() * 2.0F) - 1.0F, (nextFloat() * 2.0F) - 1.0F};
        if (point.x * point.x + point.y * point.y <= 1.0F) {
            return point;
        }
    }
}

Vec2 Random::onUnitCircle() noexcept {
    for (;;) {
        const Vec2 point = insideUnitCircle();
        const f32 lengthSquared = point.x * point.x + point.y * point.y;
        if (lengthSquared > 1e-6F) {
            return point / math::length(point);
        }
    }
}

usize Random::weighted(std::span<const f32> weights) {
    f32 total = 0.0F;
    for (const f32 weight : weights) {
        TESERRA_ASSERT(weight >= 0.0F, "A weight must not be negative, got {}", weight);
        total += weight;
    }
    TESERRA_ASSERT(total > 0.0F, "At least one weight must be above 0");
    const f32 target = nextFloat() * total;
    f32 cumulative = 0.0F;
    usize last = 0;
    for (usize index = 0; index < weights.size(); ++index) {
        if (weights[index] <= 0.0F) {
            continue;
        }
        last = index;
        cumulative += weights[index];
        if (target < cumulative) {
            return index;
        }
    }
    return last; // rounding at the very end of the sum
}

} // namespace teserra
