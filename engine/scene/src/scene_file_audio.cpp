// The scene file codecs of the audio components (#668): the clip of an AudioSource by its asset path and the
// bus by name. Only in a build with the audio module.

#include <teserra/audio/audio_engine.hpp>
#include <teserra/scene/audio_components.hpp>
#include <teserra/scene/scene_file.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"

#include <array>
#include <string_view>

namespace teserra::scene {

namespace {

using detail::JsonValue;
using detail::JsonWriter;

using namespace detail::members;

constexpr std::array<std::string_view, 3> kBusNames{"Master", "Music", "Effects"};

} // namespace

// What a designer sets of a sound: the clip, the bus, the volume and the pitch, whether it loops, plays at
// once and is positioned, and the distances it fades between. The voice that plays it is not saved (it is the
// AudioSourceVoices of the world), so a loaded source starts playing again if `playing` is set.
template <>
struct SceneCodec<AudioSource> {
    using A = AudioSource;
    static constexpr auto kVolume = Plain<A, f32>{"volume", &A::volume};
    static constexpr auto kPitch = Plain<A, f32>{"pitch", &A::pitch};
    static constexpr auto kLoop = Plain<A, bool>{"loop", &A::loop};
    static constexpr auto kPlaying = Plain<A, bool>{"playing", &A::playing};
    static constexpr auto kSpatial = Plain<A, bool>{"spatial", &A::spatial};
    static constexpr auto kMin = Plain<A, f32>{"minDistance", &A::minDistance};
    static constexpr auto kMax = Plain<A, f32>{"maxDistance", &A::maxDistance};

    static void write(JsonWriter& json, const A& value, const A& defaults, const SceneWriteContext& context) {
        putAsset(json, "clip", value.clip, context);
        putEnum(json, "bus", value.bus, defaults.bus, kBusNames);
        putPlain(json, value, defaults, kVolume, kPitch, kLoop, kPlaying, kSpatial, kMin, kMax);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, A& target,
                            const SceneReadContext& context) {
        if (member == "clip") {
            return getAsset(value, target.clip, context);
        }
        if (member == "bus") {
            return result(getEnum(value, target.bus, kBusNames));
        }
        return getPlain(member, value, target, kVolume, kPitch, kLoop, kPlaying, kSpatial, kMin, kMax);
    }
};

void registerAudioSceneComponents(SceneSchema& schema) {
    schema.add<AudioSource>();
    schema.add<AudioListener>();
}

} // namespace teserra::scene
