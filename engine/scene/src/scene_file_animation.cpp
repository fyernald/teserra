// The scene file codecs of the animation components (#866): an AnimationPlayer saves the clip file it plays
// by its asset path and its clock, an Animator the animator file by its asset path and its parameters. What
// the systems make of them (the clip and the definition they read, the state, the fade) is not saved. State
// machines (#606): a StateMachineSource saves its file by path, and a StateMachine the name of the state it
// is in, which it enters again once it has the file's definition. Only in a build with the assets module.

#include <teserra/scene/animator.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/state_machine_file.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"
#include "variable_json.hpp"

#include <string>
#include <string_view>
#include <variant>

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
        if (value.parameters.size() == 0) {
            return;
        }
        json.key("parameters").beginObject(JsonWriter::Layout::Inline);
        value.parameters.forEach([&json](const std::string& name, const Variables::Value& held) {
            json.key(name);
            std::visit(
                [&json](const auto& parameter) {
                    using T = std::decay_t<decltype(parameter)>;
                    if constexpr (std::is_same_v<T, bool>) {
                        json.boolean(parameter);
                    } else if constexpr (std::is_same_v<T, i32>) {
                        json.integer(parameter);
                    } else if constexpr (std::is_same_v<T, f32>) {
                        json.number(static_cast<f64>(parameter));
                    } else {
                        json.string(parameter);
                    }
                },
                held);
        });
        json.endObject();
    }

    static SceneMember read(std::string_view member, const JsonValue& value, Animator& target,
                            const SceneReadContext& context) {
        if (member == "source") {
            return getAsset(value, target.source, context);
        }
        if (member == "parameters") {
            if (!value.isObject()) {
                return SceneMember::Bad;
            }
            bool ok = true;
            value.forEachMember([&](std::string_view name, const JsonValue& parameter) {
                if (const std::optional<Variables::Value> held = detail::variableFromJson(parameter)) {
                    target.parameters.setValue(name, *held);
                } else {
                    ok = false;
                }
            });
            return result(ok);
        }
        return SceneMember::Unknown;
    }
};

// A state machine is made from its source's file (or the game's code), so it saves only the name of the state
// it is in: a loaded machine enters that state, through its onEnter, once it has a definition with it. The
// time in the state is not saved.
template <>
struct SceneCodec<StateMachine> {
    static void write(JsonWriter& json, const StateMachine& value, const StateMachine& /*defaults*/,
                      const SceneWriteContext& /*context*/) {
        const std::string_view state = value.state() != kAnyState ? value.stateName() : value.pendingState();
        if (!state.empty()) {
            json.key("state").string(state);
        }
    }

    static SceneMember read(std::string_view member, const JsonValue& value, StateMachine& target,
                            const SceneReadContext& /*context*/) {
        if (member != "state") {
            return SceneMember::Unknown;
        }
        const std::optional<std::string_view> state = value.asString();
        if (!state || state->empty()) {
            return SceneMember::Bad;
        }
        target.resumeIn(*state);
        return SceneMember::Read;
    }
};

// The file of a state machine; which version of it was read is the system's.
template <>
struct SceneCodec<StateMachineSource> {
    static void write(JsonWriter& json, const StateMachineSource& value,
                      const StateMachineSource& /*defaults*/, const SceneWriteContext& context) {
        putAsset(json, "file", value.file, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, StateMachineSource& target,
                            const SceneReadContext& context) {
        if (member == "file") {
            return getAsset(value, target.file, context);
        }
        return SceneMember::Unknown;
    }
};

void registerAnimationSceneComponents(SceneSchema& schema) {
    schema.add<AnimationPlayer>();
    schema.add<Animator>();
    schema.add<StateMachine>();
    schema.add<StateMachineSource>();
}

} // namespace teserra::scene
