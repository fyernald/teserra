// The fields the inspector edits (#1022): a copy of a field read from a component and written back, for every
// kind of value, and an edit of one through the document that undoes; and the panel used with the mouse and
// the keyboard.

#include <teserra/editor/panels/inspector.hpp>

#include <teserra/core/color.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui_theme.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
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
using teserra::editor::test::WindowFrames;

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

namespace {

// The editor's window with the standard panels over the room, and its inspector, showing `id`.
struct InspectorWindow {
    explicit InspectorWindow(u64 id) {
        addStandardActions(window, room.document);
        addStandardPanels(window);
        frames.build(window, room.document);
        inspector = dynamic_cast<InspectorPanel*>(window.findPanel("Inspector"));
        REQUIRE(inspector != nullptr);
        const std::array one{id};
        room.document.select(std::span<const u64>(one));
        frames.settle();
    }
    // The number that the field `part` of `component`'s `field` shows.
    f64 shown(std::string_view component, std::string_view field, usize part = 0) {
        const ecs::Entity entity = inspector->widget(component, field, part);
        REQUIRE_FALSE(entity.isNull());
        return frames.scene.world().get<scene::UiNumberField>(entity).value;
    }

    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    InspectorPanel* inspector = nullptr;
};

} // namespace

TEST_CASE("InspectorPanel: the name and the fields of the selected entity, edited as one step each",
          "[editor][inspector][window]") {
    InspectorWindow fixture(0x14);
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.room.document;
    const ecs::Entity crate = fixture.room.at(0x14);
    REQUIRE(frames.shows(fixture.inspector->nameField()));
    CHECK(frames.scene.world().get<scene::UiTextInput>(fixture.inspector->nameField()).text == "Crate");
    CHECK(fixture.shown("Transform", "position", 0) == 4.0F);

    // A new name, typed and taken with Enter.
    frames.click(fixture.inspector->nameField());
    frames.retype("Box");
    CHECK(document.world().get<scene::Name>(crate).value == "Box");
    CHECK(document.history().size() == 1);

    // A number typed in a field: the position's x.
    frames.click(fixture.inspector->widget("Transform", "position", 0));
    frames.retype("7");
    CHECK(document.world().get<scene::Transform>(crate).position.x == 7.0F);
    CHECK(document.history().size() == 2);

    // A drag of the y sideways changes it frame after frame, and is one step to undo.
    const ecs::Entity y = fixture.inspector->widget("Transform", "position", 1);
    const Rect field = frames.rectOf(y);
    frames.drag(y, field.position + Vec2{field.size.x * 0.5F + 80.0F, field.size.y * 0.5F});
    CHECK(document.world().get<scene::Transform>(crate).position.y > 0.0F);
    CHECK(document.history().size() == 3);
    REQUIRE(undo(document));
    frames.settle();
    CHECK(document.world().get<scene::Transform>(crate).position.y == 0.0F);
    CHECK(fixture.shown("Transform", "position", 1) == 0.0F); // the field follows the undo

    // An undo of the name shows the old one in the field.
    REQUIRE(undo(document));
    REQUIRE(undo(document));
    frames.settle();
    CHECK(frames.scene.world().get<scene::UiTextInput>(fixture.inspector->nameField()).text == "Crate");
}

TEST_CASE("InspectorPanel: components are added from its menu and removed with their button",
          "[editor][inspector][window]") {
    InspectorWindow fixture(0x14);
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.room.document;
    const ecs::Entity crate = fixture.room.at(0x14);

    // The menu lists what the entity lacks.
    frames.click(fixture.inspector->addMenu());
    CHECK(fixture.inspector->addItem("Transform").isNull());
    const ecs::Entity collider = fixture.inspector->addItem("Collider2D");
    REQUIRE(frames.shows(collider));
    frames.click(collider);
    REQUIRE(document.world().has<scene::Collider2D>(crate));
    CHECK(fixture.shown("Collider2D", "size", 0) == document.world().get<scene::Collider2D>(crate).size.x);
    CHECK(fixture.inspector->addItem("Collider2D").isNull());

    // Its button takes it off again; each is a step to undo.
    frames.click(fixture.inspector->removeButton("Collider2D"));
    CHECK_FALSE(document.world().has<scene::Collider2D>(crate));
    CHECK(fixture.inspector->widget("Collider2D", "size").isNull());
    REQUIRE(undo(document));
    frames.settle();
    CHECK(document.world().has<scene::Collider2D>(crate));
    CHECK_FALSE(fixture.inspector->widget("Collider2D", "size").isNull());
    REQUIRE(undo(document));
    frames.settle();
    CHECK_FALSE(document.world().has<scene::Collider2D>(crate));
}

TEST_CASE("InspectorPanel: more than one entity selected shows how many, and no fields",
          "[editor][inspector][window]") {
    InspectorWindow fixture(0x15); // the lamp, with a component this build does not know
    WindowFrames& frames = fixture.frames;
    CHECK(frames.shows(fixture.inspector->nameField()));
    const std::array two{u64{0x11}, u64{0x14}};
    fixture.room.document.select(std::span<const u64>(two));
    frames.settle();
    CHECK(fixture.inspector->nameField().isNull());
    CHECK(fixture.inspector->widget("Transform", "position").isNull());
    fixture.room.document.select(std::span<const u64>{});
    frames.settle();
    CHECK(fixture.inspector->nameField().isNull());
}

TEST_CASE(
    "InspectorPanel: another entity with the same components keeps the rows and shows its values at once",
    "[editor][inspector][window]") {
    InspectorWindow fixture(0x12); // the handle: a Transform and a Collider, as the crate
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.room.document;
    const ecs::Entity x = fixture.inspector->widget("Transform", "position", 0);
    const ecs::Entity name = fixture.inspector->nameField();
    const usize widgets = frames.scene.world().entityCount();
    CHECK(frames.textOf(x) == "0.500");

    const std::array crate{u64{0x14}};
    document.select(std::span<const u64>(crate));
    frames.frame(); // one frame: what it draws is what the next ones draw
    CHECK(fixture.inspector->widget("Transform", "position", 0) == x);
    CHECK(fixture.inspector->nameField() == name);
    CHECK(frames.scene.world().entityCount() == widgets); // nothing made, nothing destroyed
    CHECK(frames.textOf(x) == "4.000");
    CHECK(frames.textOf(name) == "Crate");

    // Other components make the rows again, whose numbers show in the frame they are made.
    const std::array camera{u64{0x13}};
    document.select(std::span<const u64>(camera));
    frames.frame();
    const ecs::Entity cameraX = fixture.inspector->widget("Transform", "position", 0);
    REQUIRE_FALSE(cameraX.isNull());
    CHECK(frames.textOf(cameraX) == "0.000");
    CHECK(frames.textOf(fixture.inspector->nameField()) == "Camera");
}

TEST_CASE("InspectorPanel: the numbers of a vector lie apart, inside the panel, and are cut at their field",
          "[editor][inspector][window]") {
    InspectorWindow fixture(0x14);
    ecs::World& world = fixture.frames.scene.world();
    const Rect panel = world.get<scene::UiResolved>(fixture.inspector->nameField()).rect;
    f32 end = panel.position.x;
    for (usize part = 0; part < 3; ++part) {
        const ecs::Entity number = fixture.inspector->widget("Transform", "position", part);
        const scene::UiResolved& place = world.get<scene::UiResolved>(number);
        CHECK(place.rect.position.x >= end);
        CHECK(place.rect.size.x >= 48.0F); // room for "-0.000" and the padding
        CHECK(place.clipped);
        CHECK(place.clip.size.x <= place.rect.size.x);
        end = place.rect.position.x + place.rect.size.x;
    }
    CHECK(end <= panel.position.x + panel.size.x + 0.5F);
}

TEST_CASE("InspectorPanel: a 32-bit whole number shows and is typed exactly", "[editor][inspector][window]") {
    InspectorWindow fixture(0x14);
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.room.document;
    const ecs::Entity mask = fixture.inspector->widget("Collider", "mask");
    REQUIRE_FALSE(mask.isNull());
    CHECK(frames.textOf(mask) == "4294967295"); // all of its bits, not one more

    frames.scrollTo(mask);
    frames.click(mask);
    frames.retype("4294967294");
    CHECK(document.world().get<scene::Collider>(fixture.room.at(0x14)).mask == 0xFFFFFFFEU);
    CHECK(frames.textOf(mask) == "4294967294");
}

TEST_CASE("InspectorPanel: a color is a patch of it, its sRGB code and its alpha, each kept in range",
          "[editor][inspector][window]") {
    InspectorWindow fixture(0x14);
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.room.document;
    const ecs::Entity crate = fixture.room.at(0x14);
    REQUIRE(addComponent(document, crate, "SpriteRenderer").has_value());
    frames.settle();
    const ecs::Entity swatch = fixture.inspector->widget("SpriteRenderer", "tint", 0);
    const ecs::Entity code = fixture.inspector->widget("SpriteRenderer", "tint", 1);
    const ecs::Entity alpha = fixture.inspector->widget("SpriteRenderer", "tint", 3);
    REQUIRE_FALSE(swatch.isNull());
    REQUIRE_FALSE(code.isNull());
    REQUIRE_FALSE(alpha.isNull());
    CHECK(fixture.inspector->widget("SpriteRenderer", "tint", 2).isNull()); // no number per channel
    CHECK(frames.textOf(code) == "#ffffff");
    const auto tint = [&] { return document.world().get<scene::SpriteRenderer>(crate).tint; };

    frames.scrollTo(code);
    frames.click(code);
    frames.retype("#E8C170");
    const Color wood = colorFromHex("#e8c170").value_or(Color{});
    CHECK(tint() == Color{.r = wood.r, .g = wood.g, .b = wood.b, .a = 1.0F});
    CHECK(frames.textOf(code) == "#e8c170");
    CHECK(frames.scene.world().get<scene::SpriteRenderer>(swatch).tint == wood); // the patch shows it
    frames.click(swatch); // the code field lets go of the keys
    REQUIRE(undo(document));
    frames.settle();
    CHECK(frames.textOf(code) == "#ffffff");
    CHECK(tint().r == 1.0F);

    // A code that is not a color changes nothing, and the field shows the color again.
    frames.click(code);
    frames.retype("#zz");
    CHECK(tint().r == 1.0F);
    CHECK(frames.textOf(code) == "#ffffff");

    // Alpha is a number from 0 to 1: more than 1 is 1.
    frames.click(alpha);
    frames.retype("0.5");
    CHECK(tint().a == 0.5F);
    frames.click(alpha);
    frames.retype("1.45");
    CHECK(tint().a == 1.0F);
    CHECK(tint().r == 1.0F); // red, green and blue as they were
}

TEST_CASE("InspectorPanel: a component's header folds its fields, for every entity until it is unfolded; "
          "the axes of a vector are tagged",
          "[editor][inspector][window]") {
    InspectorWindow fixture(0x14);
    WindowFrames& frames = fixture.frames;
    InspectorPanel& inspector = *fixture.inspector;
    const ecs::Entity header = inspector.header("Collider");
    REQUIRE_FALSE(header.isNull());
    CHECK(frames.shows(inspector.fieldsOf("Collider")));
    const ecs::Entity mask = inspector.widget("Collider", "mask");
    frames.scrollTo(mask);
    CHECK(frames.shows(mask));

    frames.click(header);
    CHECK_FALSE(frames.shows(inspector.fieldsOf("Collider")));
    CHECK_FALSE(frames.shows(mask));
    CHECK(frames.shows(inspector.fieldsOf("Transform"))); // the others stay as they were

    // Another entity with a collider shows it folded too.
    const std::array handle{u64{0x12}};
    fixture.room.document.select(std::span<const u64>(handle));
    frames.settle();
    REQUIRE_FALSE(inspector.header("Collider").isNull());
    CHECK_FALSE(frames.shows(inspector.fieldsOf("Collider")));
    frames.click(inspector.header("Collider"));
    CHECK(frames.shows(inspector.fieldsOf("Collider")));

    // The position's three numbers each follow a tag of its axis.
    usize tags = 0;
    frames.scene.world().view<const scene::UiStyle>().each([&](ecs::Entity, const scene::UiStyle& style) {
        if (style.styleClass == styles::kAxisX || style.styleClass == styles::kAxisY ||
            style.styleClass == styles::kAxisZ) {
            ++tags;
        }
    });
    CHECK(tags >= 9); // position, rotation and scale
}
