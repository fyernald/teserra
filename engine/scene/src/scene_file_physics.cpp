// The scene file codec of Collider2D (#974): the points of a polygon or a chain, next to its plain fields.

#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene_file.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"

#include <string_view>

namespace teserra::scene {

template <>
struct SceneCodec<Collider2D> {
    static void write(detail::JsonWriter& json, const Collider2D& value, const Collider2D& /*defaults*/,
                      const SceneWriteContext& /*context*/) {
        detail::members::putPoints(json, "points", value.points);
    }

    static SceneMember read(std::string_view member, const detail::JsonValue& value, Collider2D& target,
                            const SceneReadContext& /*context*/) {
        return member == "points" ? detail::members::result(detail::members::getPoints(value, target.points))
                                  : SceneMember::Unknown;
    }
};

void registerPhysicsSceneComponents(SceneSchema& schema) {
    schema.add<RigidBody2D>();
    schema.add<Collider2D>();
    schema.add<Joint2D>();
}

} // namespace teserra::scene
