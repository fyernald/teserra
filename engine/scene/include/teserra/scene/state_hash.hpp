#pragma once

// Per-frame state hashes (docs/architecture/ecs.md#determinism, part of #605): a hash of each registered
// component and resource of a scene's world, the same on every platform, so a replay that drifts from its
// recording says at which frame and in which component.
//
//   StateHasher hasher = StateHasher::builtIn();          // Transform, Random and RigidBody2D
//   hasher.add<Health>("Health", [](StateHash& hash, const Health& health) { hash.add(health.points); });
//   std::vector<u64> hashes;
//   hasher.hash(world, hashes);                           // one per name in hasher.names()

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/world.hpp>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// A 64-bit hash of values added one by one (FNV-1a over their little-endian bytes), the same on every
/// platform and compiler. A float is added by its bits, with -0 as 0 and every NaN as one, so equal numbers
/// hash the same.
class StateHash {
public:
    /// Adds one byte, 1 or 0.
    void add(bool value) noexcept { addBytes(value ? 1U : 0U, 1); }
    /// Adds the value's four bytes.
    void add(u32 value) noexcept { addBytes(value, 4); }
    /// Adds the value's four bytes, two's complement.
    void add(i32 value) noexcept { addBytes(static_cast<u32>(value), 4); }
    /// Adds the value's eight bytes.
    void add(u64 value) noexcept { addBytes(value, 8); }
    /// Adds the value's eight bytes, two's complement.
    void add(i64 value) noexcept { addBytes(static_cast<u64>(value), 8); }
    /// Adds the float's bits, with -0 as 0 and every NaN as one.
    void add(f32 value) noexcept;
    /// Adds x, then y.
    void add(const Vec2& value) noexcept;
    /// Adds x, y, then z.
    void add(const Vec3& value) noexcept;
    /// Adds x, y, z, then w.
    void add(const Vec4& value) noexcept;
    /// Adds w, x, y, then z.
    void add(const Quat& value) noexcept;
    /// Adds r, g, b, then a.
    void add(const Color& value) noexcept;
    /// The text's length, then its bytes.
    void add(std::string_view value) noexcept;

    /// The hash of what was added so far.
    [[nodiscard]] u64 value() const noexcept { return m_value; }

private:
    void addBytes(u64 bytes, usize count) noexcept;

    u64 m_value = 0xCBF29CE484222325ULL;
};

/// Which components and resources a scene's state hash covers, and how each is hashed: a function per
/// type that adds the fields that make the simulation (not caches or what a renderer reads). Register the
/// game's own before the run starts, so every frame has the same list.
class StateHasher {
public:
    /// Hashes every T of the world under `name`: each entity that has one, in index order, adds its index
    /// and generation and then what `fields` adds for its T.
    template <typename T>
    void add(std::string_view name, void (*fields)(StateHash&, const T&)) {
        m_entries.push_back({.name = std::string(name), .hash = [fields](ecs::World& world) {
                                 StateHash state;
                                 world.forEachEntity([&](ecs::Entity entity) {
                                     if (const T* component = world.tryGet<T>(entity)) {
                                         state.add(entity.index());
                                         state.add(entity.generation());
                                         fields(state, *component);
                                     }
                                 });
                                 return state.value();
                             }});
    }

    /// Hashes the world's resource T under `name`; a world without it hashes as nothing was added.
    template <typename T>
    void addResource(std::string_view name, void (*fields)(StateHash&, const T&)) {
        m_entries.push_back({.name = std::string(name), .hash = [fields](ecs::World& world) {
                                 StateHash state;
                                 if (const T* resource = world.tryResource<T>()) {
                                     fields(state, *resource);
                                 }
                                 return state.value();
                             }});
    }

    /// The names given to add() and addResource(), in their order: what each hash of hash() covers.
    [[nodiscard]] std::vector<std::string> names() const;
    /// How many components and resources are hashed.
    [[nodiscard]] usize size() const noexcept { return m_entries.size(); }

    /// Appends one hash per registered component or resource of `world` to `hashes`, in the order of names().
    void hash(ecs::World& world, std::vector<u64>& hashes) const;

    /// The engine's own simulation state: every Transform (position, rotation and scale), the scene's
    /// Random (its seed and state) and every RigidBody2D.
    [[nodiscard]] static StateHasher builtIn();

private:
    struct Entry {
        std::string name;
        std::function<u64(ecs::World&)> hash;
    };

    std::vector<Entry> m_entries;
};

/// The index of the first hash that differs between a recorded frame's `recorded` and this run's `actual`,
/// or nothing when they agree. Lists of different lengths (a frame without hashes, or another list of
/// names) are not compared.
[[nodiscard]] std::optional<usize> firstDifference(std::span<const u64> recorded,
                                                   std::span<const u64> actual) noexcept;

} // namespace teserra::scene
