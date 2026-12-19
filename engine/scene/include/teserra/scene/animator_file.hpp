#pragma once

// Animators from JSON (docs/architecture/ecs.md#animator, part of #589): a designer edits the states and the
// transitions, the game supplies the clips. The clips are named in the file and looked up in the
// AnimatorClips that the game fills, from clip files or code.
//
//   {"version": 1,
//    "states": [{"name": "idle", "clip": "idle"},
//               {"name": "run", "clip": "run", "speed": 1.5},
//               {"name": "attack", "clip": "attack"}],
//    "transitions": [
//        {"from": "idle", "to": "run", "blendSeconds": 0.15,
//         "when": [{"var": "speed", "op": ">", "value": 0.1}]},
//        {"from": "run", "to": "idle", "blendSeconds": 0.15,
//         "when": [{"var": "speed", "op": "<=", "value": 0.1}]},
//        {"from": "*", "to": "attack",
//         "when": [{"var": "attack", "op": "==", "value": true, "consume": true}]},
//        {"from": "attack", "to": "idle", "waitForEnd": true, "blendSeconds": 0.1}]}
//
//   AnimatorClips clips{{"idle", idleClip}, {"run", runClip}, {"attack", attackClip}};
//   const Result<AnimatorDef> def = parseAnimatorDef(text, clips);
//   level.add<Animator>(hero, Animator{std::make_shared<AnimatorDef>(std::move(*def))});
//
// A state plays a property clip (`"clip"`), a skeletal clip (`"skeletalClip"`, looked up in the SkeletalClips
// the game fills from its glTF models) or both:
//
//   {"name": "walk", "skeletalClip": "walk"}
//
// The first state is the one an animator starts in. A transition from "*" leaves every state. A condition is
// a comparison of a parameter, as in dialogue files; "consume" makes it a trigger. Needs the assets module
// (JSON).
//
// As an asset, the file reloads while the game runs and an Animator with a `source` follows it. The clips it
// names come from the AnimatorContext of the scene, which the game fills before the file loads:
//
//   static AnimatorClips clips{{"idle", idleClip}, {"run", runClip}};
//   scene.world().resource<AnimatorContext>().clips = &clips;
//   const auto file = app.assets().load<AnimatorFile>("assets://hero.tanimator");
//   level.add<Animator>(hero, Animator{.source = file});

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/animator.hpp>
#include <teserra/scene/property_animation.hpp>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace teserra::scene {

/// The version of animator files this engine reads.
inline constexpr i64 kAnimatorFileVersion = 1;

/// The `from` of a transition in an animator file that leaves every state (kAnyAnimatorState).
inline constexpr std::string_view kAnyAnimatorStateName = "*";

/// The clips an animator file may name, by the name the file gives them.
using AnimatorClips = std::map<std::string, std::shared_ptr<const PropertyClip>, std::less<>>;

/// The skeletal clips an animator file may name in a state's `skeletalClip`, by the name the file gives them.
using SkeletalClips = std::map<std::string, std::shared_ptr<const SkeletalClip>, std::less<>>;

/// The clips that the animator files of a scene may name: a resource of every scene, which the game points at
/// tables of its own (they must outlive the scene) and fills before the files load. A table that is null
/// has no clips, and a state that names one then does not read.
struct AnimatorContext {
    /// The property clips, by the name a file gives them.
    const AnimatorClips* clips = nullptr;
    /// The skeletal clips, by the name a file gives them.
    const SkeletalClips* skeletalClips = nullptr;
};

/// Loads animator files (`.tanimator`) as AnimatorFile assets: the text, which must be a JSON object. The
/// file is read into an AnimatorDef by the animator system, against the AnimatorContext, so that a clip
/// the game fills later is found. Registered by registerSceneAssetLoaders().
class AnimatorFileLoader final : public assets::AssetLoader<AnimatorFile> {
public:
    /// The name of the asset type in logs.
    [[nodiscard]] std::string_view typeName() const override { return "AnimatorFile"; }
    /// The file extensions it loads: `tanimator`.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    /// Keeps the text of an animator file; an error for text that is not a JSON object.
    [[nodiscard]] Result<AnimatorFile> load(assets::AssetLoadContext& context,
                                            std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the text in place; a file that is not JSON leaves the old one.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      AnimatorFile& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tanimator"};
};

/// Reads an animator file. Errors name the state or the transition (`states[1]`, `transitions[2].when[0]`):
/// not a JSON object of version 1, no states, a state without a name, two states with the same name or one
/// called "*", a state with neither a `clip` nor a `skeletalClip`, a clip that is not in `clips` or a
/// skeletal clip that is not in `skeletalClips`, a speed that is not a number, a transition whose `from` or
/// `to` names no state, a condition that is not a comparison of a parameter (`var`, `op`, `value`), a
/// consumed condition whose value is not a boolean, a `blendSeconds` that is not 0 or more, a `waitForEnd`
/// that is not a boolean.
[[nodiscard]] Result<AnimatorDef> parseAnimatorDef(std::string_view json, const AnimatorClips& clips,
                                                   const SkeletalClips& skeletalClips = {});

} // namespace teserra::scene
