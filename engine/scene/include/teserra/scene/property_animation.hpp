#pragma once

// Property animation (docs/architecture/ecs.md#property-animation, #695, part of #589): a clip animates
// fields of the components of its own entity by name (`Transform.position`, `SpriteRenderer.tint`, a field of
// a game's own component), with keyframes and easing, from data. The component metadata of the scene schema
// (TESERRA_FIELDS) says where a field is and what it is, so the engine needs to know nothing of the
// component.
//
//   {"version": 1, "duration": 1.0, "loop": true, "tracks": [
//       {"target": "Transform.position", "keys": [
//           {"t": 0, "v": [0, 0, 0], "ease": "QuadOut"}, {"t": 1, "v": [4, 0, 0]}]},
//       {"target": "SpriteRenderer.tint", "keys": [{"t": 0, "v": [1, 1, 1, 1]}, {"t": 1, "v": [1, 0, 0,
//       1]}]}]}
//
//   {"version": 1, "duration": 0.8, "loop": true, "tracks": [...], "events": [{"t": 0.2, "name":
//   "footstep"}]}
//
//   const Result<PropertyClip> clip = parsePropertyClip(text, schema);
//   level.add<AnimationPlayer>(door, AnimationPlayer{std::make_shared<PropertyClip>(*clip)});
//
// The scene registers propertyAnimationSystem (Update); its schema is the AnimationContext resource, which
// the App points at its own (App::sceneSchema()). Fields of type f32, Vec2, Vec3, Vec4 and Color can be
// animated; a key's easing curve (an `Ease` name, Linear when missing) shapes the way to the next key. Needs
// the assets module (JSON and the scene schema).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/easing.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/scene_file.hpp>

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
class World;
} // namespace teserra::ecs

namespace teserra::scene {

inline constexpr i64 kPropertyClipVersion = 1;

/// A key of a track: the value at `time`, and the curve to the next key.
struct PropertyKey {
    f32 time = 0.0F;
    /// One to four floats, as many as the field has.
    std::array<f32, 4> value{};
    Ease ease = Ease::Linear;
};

/// The keys that animate one field.
struct PropertyTrack {
    /// The component's place in the schema, the field's byte offset in it and its type, found when the clip
    /// was read.
    usize entry = 0;
    u32 offset = 0;
    ecs::FieldType type = ecs::FieldType::F32;
    /// The target as written, for messages and a debug view.
    std::string target;
    /// By time, strictly increasing.
    std::vector<PropertyKey> keys;

    /// How many floats the field has.
    [[nodiscard]] u32 width() const noexcept;
};

/// A frame event of a clip: something that happens at a time, such as a footstep or the moment a blow lands.
struct ClipEvent {
    f32 time = 0.0F;
    std::string name;
};

/// Tracks over a duration, shared by the players that play it.
class PropertyClip {
public:
    [[nodiscard]] f32 duration() const noexcept { return m_duration; }
    [[nodiscard]] bool loops() const noexcept { return m_loop; }
    [[nodiscard]] const std::vector<PropertyTrack>& tracks() const noexcept { return m_tracks; }
    /// The events, by time.
    [[nodiscard]] const std::vector<ClipEvent>& events() const noexcept { return m_events; }

    /// Writes the values at `time` (clamped to the clip, or wrapped for a clip that loops) into the
    /// components of `entity`; a component the entity lacks is skipped. Returns how many tracks wrote a
    /// value.
    /// With a `weight` under 1 the value moves only that share of the way from what the field holds to the
    /// clip's: the second of two clips applied in turn is blended into the first.
    u32 apply(ecs::World& world, const SceneSchema& schema, ecs::Entity entity, f32 time,
              f32 weight = 1.0F) const;
    /// The value of a track at `time`: the first key before it, the last key after it, between two keys
    /// eased.
    [[nodiscard]] static std::array<f32, 4> sample(const PropertyTrack& track, f32 time) noexcept;

private:
    friend Result<PropertyClip> parsePropertyClip(std::string_view json, const SceneSchema& schema);
    f32 m_duration = 0.0F;
    bool m_loop = false;
    std::vector<PropertyTrack> m_tracks;
    std::vector<ClipEvent> m_events;
};

/// The text of a clip file as an asset (`*.clip.json`), so that the registry reloads it when the file changes
/// and `version()` tells that it did. An AnimationPlayer with a `source` plays what the file says, read
/// against the App's schema, and plays the new clip when the file changes, from where it was.
struct ClipFile {
    std::string json;
};

/// Loads clip files as ClipFile assets (the extension is "json": a loader is chosen by the type that is asked
/// for and the extension). Registered by registerSceneAssetLoaders().
class ClipFileLoader final : public assets::AssetLoader<ClipFile> {
public:
    [[nodiscard]] std::string_view typeName() const override { return "ClipFile"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<ClipFile> load(assets::AssetLoadContext& context,
                                        std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the text in place; a file that is not JSON leaves the old one.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      ClipFile& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"json"};
};

/// Reads a clip file against `schema`. Errors name the track: not JSON or not version 1, no tracks, a target
/// that is not `Component.field`, a component the schema lacks, a field the component lacks or that is not
/// f32, Vec2, Vec3, Vec4 or Color, no keys, keys that do not increase in time, a value of the wrong size, an
/// unknown ease, a `duration` shorter than the last key; a clip event without a name or a time inside the
/// clip.
[[nodiscard]] Result<PropertyClip> parsePropertyClip(std::string_view json, const SceneSchema& schema);

/// Plays a clip on its entity.
struct AnimationPlayer {
    std::shared_ptr<const PropertyClip> clip{};
    /// A clip file to play instead of `clip`: the system reads it against the schema when it is ready and
    /// again when the file changes (hot reload), keeping the time. A file that does not read leaves the clip
    /// as it was.
    assets::Asset<ClipFile> source{};
    /// Seconds into the clip.
    f32 time = 0.0F;
    /// Multiplies the scene's game time; negative plays backwards.
    f32 speed = 1.0F;
    bool playing = true;

    void play() noexcept {
        time = speed < 0.0F && clip != nullptr ? clip->duration() : 0.0F;
        playing = true;
        started = false;
    }
    void pause() noexcept { playing = false; }
    void resume() noexcept { playing = true; }
    /// Jumps to `seconds` (the next update shows it, even paused).
    void seek(f32 seconds) noexcept {
        time = seconds;
        dirty = true;
    }

    /// A clip that is fading out while `clip` fades in (a state change of an Animator): it plays on at its
    /// own pace for `blendSeconds`, and `clip` is mixed in over it. Set by the Animator, or by a game that
    /// blends by hand.
    std::shared_ptr<const PropertyClip> blendFrom{};
    f32 blendFromTime = 0.0F;
    f32 blendFromSpeed = 1.0F;
    f32 blendSeconds = 0.0F;
    f32 blendElapsed = 0.0F;

    /// Fades into `next` over `seconds` from the clip that plays now, starting `next` from its beginning.
    void crossfadeTo(std::shared_ptr<const PropertyClip> next, f32 seconds) {
        blendFrom = seconds > 0.0F ? clip : nullptr;
        blendFromTime = time;
        blendFromSpeed = speed;
        blendSeconds = seconds;
        blendElapsed = 0.0F;
        clip = std::move(next);
        play();
    }

    /// For the system: a seek that was not shown yet, whether the clip began (its events at time 0 go off
    /// once), and the version of `source` that `clip` was read from.
    bool dirty = true;
    bool started = false;
    u32 sourceVersion = 0;
    bool sourceRead = false;
};

/// Sent when a clip passes one of its events, once per pass (also with a long frame or a high speed, and
/// across the loop point).
struct AnimationEvent {
    ecs::Entity entity{};
    std::string name;
};

/// Sent when a clip that does not loop reaches its end (or its start, playing backwards).
struct ClipFinished {
    ecs::Entity entity{};
};

/// The schema the animation system reads fields through: a resource of every scene, which the App points at
/// its own. Null: no clip plays.
struct AnimationContext {
    const SceneSchema* schema = nullptr;
};

inline constexpr std::string_view kPropertyAnimationSystemName = "teserra.property_animation";

/// Advances every AnimationPlayer by the scene's game time and writes its clip into the entity's components.
/// Run by the scene in Update, alone on the main thread (it writes fields of any component).
void propertyAnimationSystem(ecs::SystemContext& context, ecs::World& world);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::AnimationPlayer, "AnimationPlayer");
