// The scene file codecs of the skeleton components (#855, #868): the model of a Skeleton by its asset path,
// the bone and the offset of a BoneAttachment, and the animation of a SkeletalPlayer by name with its clock.
// What the systems write (the pose, the joints, the bone's lookup, the clip made from the name) is not saved.
// Only in a build with the assets module.

#include <teserra/scene/bone_attachment.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/skeleton.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"

#include <string_view>

namespace teserra::scene {

namespace {

using detail::JsonValue;
using detail::JsonWriter;

using namespace detail::members;

} // namespace

// A skeleton is its model; the model's rest pose is what it starts in, and a clip or the game poses it.
template <>
struct SceneCodec<Skeleton> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "model", .files = "glb gltf"}};

    static void write(JsonWriter& json, const Skeleton& value, const Skeleton& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "model", value.model, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, Skeleton& target,
                            const SceneReadContext& context) {
        if (member == "model") {
            return getAsset(value, target.model, context);
        }
        return SceneMember::Unknown;
    }
};

// The joint by name, and where the entity sits on it: a position, a rotation (x, y, z, w) and a scale, each
// written when it is not the identity.
template <>
struct SceneCodec<BoneAttachment> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "bone"}, SceneMemberInfo{.name = "offset"}};

    static void write(JsonWriter& json, const BoneAttachment& value, const BoneAttachment& defaults,
                      const SceneWriteContext& /*context*/) {
        if (value.bone != defaults.bone) {
            json.key("bone").string(value.bone);
        }
        if (same(value.offset.position, defaults.offset.position) &&
            same(value.offset.rotation, defaults.offset.rotation) &&
            same(value.offset.scale, defaults.offset.scale)) {
            return;
        }
        json.key("offset").beginObject(JsonWriter::Layout::Inline);
        put(json, "position", value.offset.position, defaults.offset.position);
        put(json, "rotation", value.offset.rotation, defaults.offset.rotation);
        put(json, "scale", value.offset.scale, defaults.offset.scale);
        json.endObject();
    }

    static SceneMember read(std::string_view member, const JsonValue& value, BoneAttachment& target,
                            const SceneReadContext& /*context*/) {
        if (member == "bone") {
            const std::optional<std::string_view> name = value.asString();
            if (!name) {
                return SceneMember::Bad;
            }
            target.attachTo(std::string(*name));
            return SceneMember::Read;
        }
        if (member == "offset") {
            if (!value.isObject()) {
                return SceneMember::Bad;
            }
            bool ok = true;
            if (const JsonValue position = value["position"]; position.exists()) {
                ok = get(position, target.offset.position) && ok;
            }
            if (const JsonValue rotation = value["rotation"]; rotation.exists()) {
                ok = get(rotation, target.offset.rotation) && ok;
            }
            if (const JsonValue scale = value["scale"]; scale.exists()) {
                ok = get(scale, target.offset.scale) && ok;
            }
            return result(ok);
        }
        return SceneMember::Unknown;
    }
};

void registerSkeletonSceneComponents(SceneSchema& schema) {
    schema.add<Skeleton>();
    schema.add<BoneAttachment>();
    schema.add<SkeletalPlayer>();
}

} // namespace teserra::scene
