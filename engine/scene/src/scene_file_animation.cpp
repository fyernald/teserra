// The scene file codecs of the animation components (#866): an AnimationPlayer saves the clip file it plays
// by its asset path and its clock, an Animator the animator file by its asset path and its parameters. What
// the systems make of them (the clip and the definition they read, the state, the fade) is not saved. Only
// in a build with the assets module.

#include <teserra/scene/animator.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/scene_file.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"

#include <string_view>

namespace teserra::scene {

namespace {

using detail::JsonValue;
using detail::JsonWriter;

using namespace detail::members;

} // namespace

// What a designer sets of a clip player: the file it plays and where, how fast and whether it runs. A clip
// that the game gave in code has no file and is not saved, so such a player is only its clock.
template <>
struct SceneCodec<AnimationPlayer> {
    using P = AnimationPlayer;
    static constexpr auto kTime = Plain<P, f32>{"time", &P::time};
    static constexpr auto kSpeed = Plain<P, f32>{"speed", &P::speed};
    static constexpr auto kPlaying = Plain<P, bool>{"playing", &P::playing};

    static void write(JsonWriter& json, const P& value, const P& defaults, const SceneWriteContext& context) {
        putAsset(json, "source", value.source, context);
        putPlain(json, value, defaults, kTime, kSpeed, kPlaying);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, P& target,
                            const SceneReadContext& context) {
        if (member == "source") {
            return getAsset(value, target.source, context);
        }
        return getPlain(member, value, target, kTime, kSpeed, kPlaying);
    }
};

// The animator file and the parameters the designer gave: each a boolean, an integer, a number or a string.
template <>
struct SceneCodec<Animator> {
    static void write(JsonWriter& json, const Animator& value, const Animator& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "source", value.source, context);
        putVariables(json, "parameters", value.parameters);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, Animator& target,
                            const SceneReadContext& context) {
        if (member == "source") {
            return getAsset(value, target.source, context);
        }
        if (member == "parameters") {
            return result(getVariables(value, target.parameters));
        }
        return SceneMember::Unknown;
    }
};

void registerAnimationSceneComponents(SceneSchema& schema) {
    schema.add<AnimationPlayer>();
    schema.add<Animator>();
}

} // namespace teserra::scene
