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

} // namespace

// What a designer sets of a sound: the clip, the bus, the volume and the pitch, whether it loops, plays at
// once and is positioned, and the distances it fades between. The voice that plays it is not saved (it is the
// AudioSourceVoices of the world), so a loaded source starts playing again if `playing` is set.
template <>
struct SceneCodec<AudioSource> {
    using A = AudioSource;
    static constexpr std::array kMembers{SceneMemberInfo{.name = "clip", .files = "wav ogg"}};

    static void write(JsonWriter& json, const A& value, const A& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "clip", value.clip, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, A& target,
                            const SceneReadContext& context) {
        if (member == "clip") {
            return getAsset(value, target.clip, context);
        }
        return SceneMember::Unknown;
    }
};

void registerAudioSceneComponents(SceneSchema& schema) {
    schema.add<AudioSource>();
    schema.add<AudioListener>();
}

} // namespace teserra::scene
