#pragma once

// What a clip file says, as data to change and write back (docs/architecture/ecs.md#property-animation,
// #1034): what the editor's timeline edits. A clip is read with parsePropertyClip(), which checks every
// target against the schema; PropertyClipDef::of() takes what it read, the edits below change it, and
// writePropertyClip() gives the file's text, which parsePropertyClip() reads to the same clip.
//
//   PropertyClipDef def = PropertyClipDef::of(*parsePropertyClip(text, schema));
//   setKey(def.tracks[0], PropertyKey{.time = 0.5F, .value = {2, 0, 0, 0}, .ease = Ease::QuadOut});
//   write(path, writePropertyClip(def));

#include <teserra/core/easing.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/scene_file.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// The keys of one field, as a clip file lists them.
struct ClipTrackDef {
    /// The field: `Component.field`.
    std::string target{};
    /// How many floats the field has: 1 to 4.
    u32 width = 1;
    /// By time, strictly increasing.
    std::vector<PropertyKey> keys{};

    /// Whether the two hold the same keys for the same field.
    friend bool operator==(const ClipTrackDef&, const ClipTrackDef&) = default;
};

/// A clip as a clip file says it.
struct PropertyClipDef {
    /// Seconds; not before the last key or event.
    f32 duration = 1.0F;
    /// Whether it starts over at its end.
    bool loop = false;
    /// The tracks, each one field.
    std::vector<ClipTrackDef> tracks{};
    /// The events, by time.
    std::vector<ClipEvent> events{};

    /// What `clip` holds.
    [[nodiscard]] static PropertyClipDef of(const PropertyClip& clip);
    /// The track of `target`, or nullptr.
    [[nodiscard]] ClipTrackDef* find(std::string_view target) noexcept;
    /// The time of the last key or event: what `duration` may not be shorter than.
    [[nodiscard]] f32 lastTime() const noexcept;
};

/// A field that a clip can animate, found in a schema by its target.
struct ClipField {
    /// The component's place in the schema.
    usize entry = 0;
    /// The byte offset of the field in the component.
    u32 offset = 0;
    /// How many floats it has: 1 to 4.
    u32 width = 1;
};

/// The field `target` (`Component.field`) of `schema`, if it is one a clip animates: f32, Vec2, Vec3, Vec4 or
/// Color.
[[nodiscard]] std::optional<ClipField> findClipField(const SceneSchema& schema, std::string_view target);
/// The targets of the fields a clip can animate on `entity`, by component in the schema's order: what a
/// timeline offers to add a track for.
[[nodiscard]] std::vector<std::string> clipTargets(ecs::World& world, const SceneSchema& schema,
                                                   ecs::Entity entity);
/// The value of `field` on `entity` now, its unused floats 0; nothing when the entity lacks the component.
[[nodiscard]] std::optional<std::array<f32, 4>> readClipField(ecs::World& world, const SceneSchema& schema,
                                                              ecs::Entity entity, const ClipField& field);
/// Sets `field` on `entity` to `value`, if the entity has the component.
void writeClipField(ecs::World& world, const SceneSchema& schema, ecs::Entity entity, const ClipField& field,
                    const std::array<f32, 4>& value);

/// Keys this close in time are at the same time (a tenth of a millisecond).
inline constexpr f32 kSameKeyTime = 1.0e-4F;

/// Puts `key` in `track` in the order of time, in place of a key at the same time (kSameKeyTime); returns its
/// index. A negative time is 0.
usize setKey(ClipTrackDef& track, PropertyKey key);
/// Moves key `index` of `track` to `time` (0 or more), keeping the keys in order; returns its new index, or
/// nothing (and moves nothing) when another key is at that time or `index` is not a key.
std::optional<usize> moveKey(ClipTrackDef& track, usize index, f32 time);
/// The text of `def` as a clip file (version 1). A track without keys is left out, as a file holds none.
[[nodiscard]] std::string writePropertyClip(const PropertyClipDef& def);

} // namespace teserra::scene
