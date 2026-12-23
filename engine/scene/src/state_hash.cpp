#include <teserra/scene/state_hash.hpp>

#include <teserra/core/random.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/transform.hpp>

#include <bit>
#include <cmath>
#include <limits>

namespace teserra::scene {

namespace {

constexpr u64 kFnvPrime = 0x00000100000001B3ULL;

} // namespace

void StateHash::addBytes(u64 bytes, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        m_value ^= (bytes >> (8U * index)) & 0xFFU;
        m_value *= kFnvPrime;
    }
}

void StateHash::add(f32 value) noexcept {
    if (std::isnan(value)) {
        value = std::numeric_limits<f32>::quiet_NaN();
    } else if (value == 0.0F) {
        value = 0.0F; // -0 hashes as 0
    }
    addBytes(std::bit_cast<u32>(value), 4);
}

void StateHash::add(const Vec2& value) noexcept {
    add(value.x);
    add(value.y);
}

void StateHash::add(const Vec3& value) noexcept {
    add(value.x);
    add(value.y);
    add(value.z);
}

void StateHash::add(const Vec4& value) noexcept {
    add(value.x);
    add(value.y);
    add(value.z);
    add(value.w);
}

void StateHash::add(const Quat& value) noexcept {
    add(value.w);
    add(value.x);
    add(value.y);
    add(value.z);
}

void StateHash::add(const Color& value) noexcept {
    add(value.r);
    add(value.g);
    add(value.b);
    add(value.a);
}

void StateHash::add(std::string_view value) noexcept {
    add(static_cast<u64>(value.size()));
    for (const char c : value) {
        addBytes(static_cast<u8>(c), 1);
    }
}

std::vector<std::string> StateHasher::names() const {
    std::vector<std::string> result;
    result.reserve(m_entries.size());
    for (const Entry& entry : m_entries) {
        result.push_back(entry.name);
    }
    return result;
}

void StateHasher::hash(ecs::World& world, std::vector<u64>& hashes) const {
    for (const Entry& entry : m_entries) {
        hashes.push_back(entry.hash(world));
    }
}

StateHasher StateHasher::builtIn() {
    StateHasher hasher;
    hasher.add<Transform>("Transform", [](StateHash& hash, const Transform& transform) {
        hash.add(transform.position);
        hash.add(transform.rotation);
        hash.add(transform.scale);
    });
    hasher.addResource<Random>("Random", [](StateHash& hash, const Random& random) {
        const RandomState state = random.state();
        hash.add(state.seed);
        for (const u64 word : state.words) {
            hash.add(word);
        }
    });
    hasher.add<RigidBody2D>("RigidBody2D", [](StateHash& hash, const RigidBody2D& body) {
        hash.add(body.linearVelocity);
        hash.add(body.angularVelocity);
    });
    return hasher;
}

std::optional<usize> firstDifference(std::span<const u64> recorded, std::span<const u64> actual) noexcept {
    if (recorded.size() != actual.size()) {
        return std::nullopt;
    }
    for (usize index = 0; index < recorded.size(); ++index) {
        if (recorded[index] != actual[index]) {
            return index;
        }
    }
    return std::nullopt;
}

} // namespace teserra::scene
