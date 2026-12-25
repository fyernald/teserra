// The scene file codecs of the physics components (#974): the points of a polygon or a chain and the tiles
// that are ground (#979), next to the plain fields.

#include <teserra/scene/character_controller.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene_file.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::scene {

template <>
struct SceneCodec<Collider2D> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "points"}};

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

// The tiles as the names of their shapes, "one-way " before those that are, "" for one that does not collide.
template <>
struct SceneCodec<TilemapCollider2D> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "tiles"}};

    static constexpr std::string_view kOneWay = "one-way ";

    static void write(detail::JsonWriter& json, const TilemapCollider2D& value,
                      const TilemapCollider2D& /*defaults*/, const SceneWriteContext& /*context*/) {
        if (value.tiles.empty()) {
            return;
        }
        json.key("tiles").beginArray(detail::JsonWriter::Layout::Inline);
        for (const TileCollision& tile : value.tiles) {
            std::string name;
            if (tile.solid) {
                name = tile.oneWay ? kOneWay : "";
                name += tileShapeName(tile.shape);
            }
            json.string(name);
        }
        json.endArray();
    }

    static SceneMember read(std::string_view member, const detail::JsonValue& value,
                            TilemapCollider2D& target, const SceneReadContext& /*context*/) {
        if (member != "tiles") {
            return SceneMember::Unknown;
        }
        std::vector<TileCollision> tiles;
        bool ok = value.isArray();
        if (ok) {
            value.forEach([&](const detail::JsonValue& entry) {
                std::string_view name = entry.asString().value_or("?");
                TileCollision tile{.solid = !name.empty()};
                if (tile.solid) {
                    tile.oneWay = name.starts_with(kOneWay);
                    name.remove_prefix(tile.oneWay ? kOneWay.size() : 0);
                    const std::optional<TileShape> shape = tileShapeNamed(name);
                    ok = ok && shape.has_value();
                    tile.shape = shape.value_or(TileShape::Full);
                }
                tiles.push_back(tile);
            });
        }
        if (ok) {
            target.tiles = std::move(tiles);
        }
        return detail::members::result(ok);
    }
};

void registerPhysicsSceneComponents(SceneSchema& schema) {
    schema.add<RigidBody2D>();
    schema.add<Collider2D>();
    schema.add<Joint2D>();
    schema.add<TilemapCollider2D>();
    schema.add<CharacterController2D>();
}

} // namespace teserra::scene
