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
#include <teserra/core/curve.hpp>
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

/// The "version" a clip file must have.
inline constexpr i64 kPropertyClipVersion = 1;

/// A key of a track: the value at `time`, one to four floats as many as the field has, and the curve to the
/// next key.
using PropertyKey = CurveKey<std::array<f32, 4>>;

/// The keys that animate one field.
struct PropertyTrack {
    /// The component's place in the schema, the field's byte offset in it and its type, found when the clip
    /// was read.
    usize entry = 0;
    /// The byte offset of the field in the component.
    u32 offset = 0;
    /// The type of the field.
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
    /// When it happens, in seconds into the clip.
    f32 time = 0.0F;
    /// What happens: the name that AnimationEvent carries.
    std::string name;
};

/// Tracks over a duration, shared by the players that play it.
class PropertyClip {
public:
    /// The length of the clip in seconds.
    [[nodiscard]] f32 duration() const noexcept { return m_duration; }
    /// Whether the clip starts over at its end.
    [[nodiscard]] bool loops() const noexcept { return m_loop; }
    /// The tracks, each animating one field.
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

/// The text of a clip file as an asset (`*.tclip`), so that the registry reloads it when the file changes
/// and `version()` tells that it did. An AnimationPlayer with a `source` plays what the file says, read
/// against the App's schema, and plays the new clip when the file changes, from where it was.
struct ClipFile {
    /// The text of the file, JSON.
    std::string json;
};

/// Loads clip files (`.tclip`; `.json` too, the name of files made before docs/adr/0039) as ClipFile assets.
/// Registered by registerSceneAssetLoaders().
class ClipFileLoader final : public assets::AssetLoader<ClipFile> {
public:
    /// The name of the asset type, "ClipFile".
    [[nodiscard]] std::string_view typeName() const override { return "ClipFile"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<ClipFile> load(assets::AssetLoadContext& context,
                                        std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the text in place; a file that is not JSON leaves the old one.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      ClipFile& asset) override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"tclip", "json"};
};

/// Reads a clip file against `schema`. Errors name the track: not JSON or not version 1, no tracks, a target
/// that is not `Component.field`, a component the schema lacks, a field the component lacks or that is not
/// f32, Vec2, Vec3, Vec4 or Color, no keys, keys that do not increase in time, a value of the wrong size, an
/// unknown ease, a `duration` shorter than the last key; a clip event without a name or a time inside the
/// clip.
[[nodiscard]] Result<PropertyClip> parsePropertyClip(std::string_view json, const SceneSchema& schema);

/// Plays a clip on its entity.
struct AnimationPlayer {
    /// The clip to play.
    std::shared_ptr<const PropertyClip> clip{};
    /// A clip file to play instead of `clip`: the system reads it against the schema when it is ready and
    /// again when the file changes (hot reload), keeping the time. A file that does not read leaves the clip
    /// as it was.
    assets::Asset<ClipFile> source{};
    /// Seconds into the clip.
    f32 time = 0.0F;
    /// Multiplies the scene's game time; negative plays backwards.
    f32 speed = 1.0F;
    /// Whether the clip advances.
    bool playing = true;

    /// Starts the clip over: from its beginning, or from its end when `speed` is negative.
    void play() noexcept {
        time = speed < 0.0F && clip != nullptr ? clip->duration() : 0.0F;
        playing = true;
        started = false;
    }
    /// Stops the clip where it is.
    void pause() noexcept { playing = false; }
    /// Goes on from where pause() stopped.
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
    /// Seconds into `blendFrom`.
    f32 blendFromTime = 0.0F;
    /// The speed `blendFrom` plays at.
    f32 blendFromSpeed = 1.0F;
    /// How long the fade takes; 0 for none.
    f32 blendSeconds = 0.0F;
    /// How much of the fade is done, in seconds.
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
    /// For the system: whether the clip began, so that its events at time 0 go off once.
    bool started = false;
    /// For the system: the version of `source` that `clip` was read from.
    u32 sourceVersion = 0;
    /// For the system: whether `clip` was read from `source` yet.
    bool sourceRead = false;
};

/// Sent when a clip passes one of its events, once per pass (also with a long frame or a high speed, and
/// across the loop point). The name is the clip's own, so a steady frame sends events without allocating
/// whatever their length; the event keeps its clip alive, so the name stays valid as long as the event (and
/// any copy of it) does. Copy the text, std::string(name), to keep it longer.
struct AnimationEvent {
    /// The entity of the player.
    ecs::Entity entity{};
    /// The name of the clip event.
    std::string_view name;
    /// The clip that sent it (a PropertyClip or a SkeletalClip), which holds the name.
    std::shared_ptr<const void> clip;
};

/// Sent when a clip that does not loop reaches its end (or its start, playing backwards).
struct ClipFinished {
    /// The entity of the player.
    ecs::Entity entity{};
};

/// The schema the animation system reads fields through: a resource of every scene, which the App points at
/// its own. Null: no clip plays.
struct AnimationContext {
    /// The schema to read and write fields through; null plays no clip.
    const SceneSchema* schema = nullptr;
};

/// The name the property animation system is registered under, to order a game's systems around it.
inline constexpr std::string_view kPropertyAnimationSystemName = "teserra.property_animation";

/// Advances every AnimationPlayer by the scene's game time and writes its clip into the entity's components.
/// Run by the scene in Update, alone on the main thread (it writes fields of any component).
void propertyAnimationSystem(ecs::SystemContext& context, ecs::World& world);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::AnimationPlayer, "AnimationPlayer");
TESERRA_FIELDS(teserra::scene::AnimationPlayer, time, speed, playing);
