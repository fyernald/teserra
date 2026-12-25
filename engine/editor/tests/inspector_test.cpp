// The fields the inspector edits (#1022): a copy of a field read from a component and written back, for every
// kind of value, and an edit of one through the document that undoes.

#include <teserra/editor/panels/inspector.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/transform.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <string>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::undo;

namespace {

template <typename T>
const ecs::FieldDescriptor& fieldOf(std::string_view name) {
    const auto& fields = ecs::componentMeta<T>().fields;
    const auto found = std::ranges::find(fields, name, &ecs::FieldDescriptor::name);
    REQUIRE(found != fields.end());
    return *found;
}

} // namespace

TEST_CASE("FieldValue: reads a field of a component and writes it back", "[editor][inspector]") {
    scene::Transform transform{.position = {1.0F, 2.0F, 3.0F}};
    const ecs::FieldDescriptor& position = fieldOf<scene::Transform>("position");
    FieldValue value;
    value.read(position, &transform);
    Vec3 copy{0.0F};
    std::memcpy(&copy, value.bytes.data(), sizeof(copy));
    CHECK(copy == Vec3{1.0F, 2.0F, 3.0F});
    copy.y = 7.0F;
    std::memcpy(value.bytes.data(), &copy, sizeof(copy));
    value.write(position, &transform);
    CHECK(transform.position == Vec3{1.0F, 7.0F, 3.0F});
    CHECK(transform.scale == Vec3{1.0F}); // the next field is untouched

    scene::Name name{.value = "Door"};
    const ecs::FieldDescriptor& text = fieldOf<scene::Name>("value");
    value.read(text, &name);
    CHECK(value.text == "Door");
    value.text = "Gate";
    value.write(text, &name);
    CHECK(name.value == "Gate");

    scene::RigidBody2D body{.type = physics::BodyType::Kinematic};
    const ecs::FieldDescriptor& type = fieldOf<scene::RigidBody2D>("type");
    value.read(type, &body);
    const std::array<std::byte, 1> dynamic{static_cast<std::byte>(physics::BodyType::Dynamic)};
    std::copy(dynamic.begin(), dynamic.end(), value.bytes.begin());
    value.write(type, &body);
    CHECK(body.type == physics::BodyType::Dynamic);
}

TEST_CASE("FieldValue: an edit of a field through the document undoes to the same file",
          "[editor][inspector]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity crate = room.at(0x14);
    const ecs::FieldDescriptor& position = fieldOf<scene::Transform>("position");
    FieldValue value;
    value.read(position, &room.document.world().get<scene::Transform>(crate));
    const Vec3 moved{9.0F, 0.0F, 0.0F};
    std::memcpy(value.bytes.data(), &moved, sizeof(moved));
    const std::array touched{crate};
    REQUIRE(room.document
                .change("Edit Transform position", touched,
                        [&](ecs::World& world) -> Result<void> {
                            value.write(position, &world.get<scene::Transform>(crate));
                            return {};
                        })
                .has_value());
    CHECK(room.document.world().get<scene::Transform>(crate).position == moved);
    REQUIRE(undo(room.document));
    CHECK(room.file() == original);
}
