// UI widgets (#432): button states and exactly one UiClicked per click or confirm, focus navigation over a
// grid and a list, sliders by key and drag, progress bar trails, and nine-slice corners that keep their size.
// A scrolling list (part of #592) follows the focus, is hovered only where it shows its buttons, and the
// mouse can drag its content.
// Dropdowns (part of #592) open, pick and close with the mouse, the keyboard and the cancel input.
// Modals (part of #592) keep the player inside a dialog or popup, close as asked and give the focus back.
// Drag and drop (part of #592) with the mouse, the keyboard and the gamepad, a ghost, kinds and modals.

#include <teserra/scene/ui_widgets.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// A 720-unit tall screen, one unit per window coordinate.
struct Fixture {
    Fixture() { screen() = {.outputSize = {1280, 720}, .windowSize = {1280, 720}}; }

    UiScreen& screen() { return level.world().resource<UiScreen>(); }

    ecs::Entity button(Vec2 position, Vec2 size = {80.0F, 40.0F}) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, UiRect::anchored({0.0F, 0.0F}, position, size));
        level.add<UiButton>(entity);
        return entity;
    }

    void layout() {
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::PostUpdate);
    }

    // A frame's input: the UI reads it, and this frame's events are gathered.
    void frame() {
        level.run(ecs::Phase::PreUpdate);
        level.world().resource<ecs::Events<UiClicked>>().read(
            clickCursor, [this](const UiClicked& event) { clicks.push_back(event.entity); });
        level.world().resource<ecs::Events<UiValueChanged>>().read(
            valueCursor, [this](const UiValueChanged& event) { values.push_back(event.value); });
        screen().navUp = screen().navDown = screen().navLeft = screen().navRight = screen().confirm = false;
        screen().mousePressed = screen().mouseReleased = false;
    }

    // The window position of a UI point.
    void mouse(Vec2 ui) { screen().mousePosition = {ui.x, 720.0F - ui.y}; }

    ecs::Entity focused() { return level.world().resource<UiFocus>().focused; }
    UiButtonState stateOf(ecs::Entity entity) { return level.world().get<UiButton>(entity).state; }

    Scene level{"widgets"};
    ecs::EventCursor clickCursor;
    ecs::EventCursor valueCursor;
    std::vector<ecs::Entity> clicks;
    std::vector<f32> values;
};

} // namespace

TEST_CASE("UI widgets: a click is a press and release on the same button, sent once", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity first = fixture.button({100.0F, 100.0F});
    const ecs::Entity second = fixture.button({300.0F, 100.0F});
    fixture.layout();

    fixture.mouse({120.0F, 110.0F});
    fixture.frame();
    CHECK(fixture.stateOf(first) == UiButtonState::Hovered);
    CHECK(fixture.focused() == first);

    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
    CHECK(fixture.stateOf(first) == UiButtonState::Pressed);
    CHECK(fixture.clicks.empty());
    fixture.screen().mouseDown = false;
    fixture.screen().mouseReleased = true;
    fixture.frame();
    REQUIRE(fixture.clicks == std::vector<ecs::Entity>{first});
    fixture.frame();
    CHECK(fixture.clicks.size() == 1);

    // Pressed on one, released on the other: no click.
    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
    fixture.mouse({320.0F, 110.0F});
    fixture.screen().mouseDown = false;
    fixture.screen().mouseReleased = true;
    fixture.frame();
    CHECK(fixture.clicks.size() == 1);
    CHECK(fixture.focused() == second);

    // Confirm clicks the focused button; a disabled one cannot be hovered or focused.
    fixture.mouse({0.0F, 0.0F});
    fixture.screen().confirm = true;
    fixture.frame();
    REQUIRE(fixture.clicks.size() == 2);
    CHECK(fixture.clicks[1] == second);
    fixture.level.world().get<UiButton>(second).disabled = true;
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(fixture.clicks.size() == 2);
    CHECK(fixture.stateOf(second) == UiButtonState::Disabled);
    CHECK(fixture.level.world().resource<UiPointer>().overUi == false);
}

TEST_CASE("UI widgets: a label takes the color of its button's state", "[scene][ui]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const UiTextStates colors{.normal = {.r = 0.8F, .g = 0.8F, .b = 0.8F, .a = 1.0F},
                              .hovered = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
                              .pressed = {.r = 0.5F, .g = 0.5F, .b = 0.5F, .a = 1.0F},
                              .focused = {.r = 1.0F, .g = 0.9F, .b = 0.0F, .a = 1.0F},
                              .disabledColor = {.r = 0.3F, .g = 0.3F, .b = 0.3F, .a = 1.0F}};
    const ecs::Entity button = fixture.button({100.0F, 100.0F});
    // A label inside the button, and an icon inside the label: both follow the button.
    const ecs::Entity label = fixture.level.spawn();
    fixture.level.add<Text>(label, Text{.text = "Play"});
    fixture.level.add<UiTextStates>(label, colors);
    setParent(world, label, button);
    const ecs::Entity deeper = fixture.level.spawn();
    fixture.level.add<Text>(deeper, Text{.text = ">"});
    fixture.level.add<UiTextStates>(deeper, colors);
    setParent(world, deeper, label);
    // A button with its text on itself.
    const ecs::Entity own = fixture.button({300.0F, 100.0F});
    fixture.level.add<Text>(own, Text{.text = "Quit"});
    fixture.level.add<UiTextStates>(own, colors);
    // A text with no button anywhere above keeps its color.
    const Color loose{.r = 0.1F, .g = 0.2F, .b = 0.3F, .a = 1.0F};
    const ecs::Entity alone = fixture.level.spawn();
    fixture.level.add<Text>(alone, Text{.text = "Title", .color = loose});
    fixture.level.add<UiTextStates>(alone, colors);
    fixture.layout();

    fixture.mouse({900.0F, 600.0F});
    fixture.frame();
    CHECK(world.get<Text>(label).color == colors.normal);
    CHECK(world.get<Text>(deeper).color == colors.normal);
    CHECK(world.get<Text>(own).color == colors.normal);
    CHECK(world.get<Text>(alone).color == loose);

    fixture.mouse({120.0F, 110.0F});
    fixture.frame();
    CHECK(world.get<Text>(label).color == colors.hovered);
    CHECK(world.get<Text>(deeper).color == colors.hovered);
    CHECK(world.get<Text>(own).color == colors.normal);

    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
    CHECK(world.get<Text>(label).color == colors.pressed);
    fixture.screen().mouseDown = false;
    fixture.screen().mouseReleased = true;
    fixture.mouse({900.0F, 600.0F});
    fixture.frame();
    CHECK(world.get<Text>(label).color == colors.focused); // the hover left the focus on it

    world.get<UiButton>(button).disabled = true;
    world.get<UiButton>(own).disabled = true;
    fixture.frame();
    CHECK(world.get<Text>(label).color == colors.disabledColor);
    CHECK(world.get<Text>(own).color == colors.disabledColor);
    CHECK(world.get<Text>(alone).color == loose);
}

TEST_CASE("UI widgets: navigation reaches every button of a 3x3 grid and a list", "[scene][ui]") {
    Fixture fixture;
    std::array<ecs::Entity, 9> grid{};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            grid[(static_cast<usize>(row) * 3) + static_cast<usize>(column)] = fixture.button(
                {100.0F + (100.0F * static_cast<f32>(column)), 500.0F - (60.0F * static_cast<f32>(row))});
        }
    }
    fixture.layout();
    fixture.screen().navDown = true;
    fixture.frame();
    CHECK(fixture.focused() == grid[0]); // focus starts at the top-left
    std::set<ecs::Entity, decltype([](ecs::Entity a, ecs::Entity b) { return a.index() < b.index(); })>
        reached;
    reached.insert(fixture.focused());
    const auto move = [&](bool UiScreen::* direction) {
        fixture.screen().*direction = true;
        fixture.frame();
        reached.insert(fixture.focused());
    };
    move(&UiScreen::navRight);
    move(&UiScreen::navRight);
    CHECK(fixture.focused() == grid[2]);
    move(&UiScreen::navRight); // nothing further right
    CHECK(fixture.focused() == grid[2]);
    move(&UiScreen::navDown);
    move(&UiScreen::navLeft);
    move(&UiScreen::navLeft);
    move(&UiScreen::navDown);
    move(&UiScreen::navRight);
    move(&UiScreen::navRight);
    CHECK(reached.size() == 9);
    CHECK(fixture.focused() == grid[8]);
    move(&UiScreen::navUp);
    CHECK(fixture.focused() == grid[5]);

    Fixture list;
    std::array<ecs::Entity, 5> items{};
    for (usize i = 0; i < items.size(); ++i) {
        items[i] = list.button({600.0F, 600.0F - (60.0F * static_cast<f32>(i))});
    }
    list.layout();
    list.screen().navDown = true;
    list.frame();
    for (usize i = 1; i < items.size(); ++i) {
        list.screen().navDown = true;
        list.frame();
        CHECK(list.focused() == items[i]);
    }
}

TEST_CASE("UI widgets: a scrolling list follows the focus and its hidden buttons cannot be hovered",
          "[scene][ui][scroll]") {
    Fixture fixture;
    // A list 120 tall at (100, 100) with six buttons of 40: three show at a time.
    const ecs::Entity list = fixture.level.spawn();
    fixture.level.add<UiRect>(list, UiRect::anchored({0.0F, 0.0F}, {100.0F, 100.0F}, {200.0F, 120.0F}));
    fixture.level.add<UiContainer>(list, UiContainer{.kind = UiLayoutKind::Vertical});
    fixture.level.add<UiScroll>(list);
    std::array<ecs::Entity, 6> items{};
    for (ecs::Entity& item : items) {
        item = fixture.level.spawn();
        fixture.level.add<UiRect>(item, UiRect{.size = {0.0F, 40.0F}});
        fixture.level.add<UiButton>(item);
        setParent(fixture.level.world(), item, list);
    }
    fixture.layout();
    const UiScroll& scroll = fixture.level.world().get<UiScroll>(list);

    fixture.screen().navDown = true;
    fixture.frame();
    CHECK(fixture.focused() == items[0]);
    const std::array<f32, 6> offsets{0.0F, 0.0F, 0.0F, 40.0F, 80.0F, 120.0F};
    for (usize i = 1; i < items.size(); ++i) {
        fixture.screen().navDown = true;
        fixture.frame();
        fixture.layout();
        CHECK(fixture.focused() == items[i]);
        CHECK(scroll.offset.y == Approx(offsets[i])); // just enough to show it at the bottom
    }
    fixture.screen().navUp = true;
    fixture.frame();
    fixture.layout();
    CHECK(fixture.focused() == items[4]);
    CHECK(scroll.offset.y == Approx(120.0F)); // already shown

    // Scrolled to the end, the first button sits above the list, where the mouse does not reach it.
    fixture.mouse({150.0F, 330.0F});
    fixture.frame();
    CHECK(fixture.stateOf(items[0]) == UiButtonState::Normal);
    fixture.mouse({150.0F, 110.0F});
    fixture.frame();
    CHECK(fixture.stateOf(items[5]) == UiButtonState::Hovered);
}

TEST_CASE("UI dropdowns: a field opens its list, keeps the focus in it and shows the option picked",
          "[scene][ui][dropdown]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    // A field at (100, 500), its list of three options under it on a higher layer, and a button below.
    const ecs::Entity field = fixture.button({100.0F, 500.0F}, {160.0F, 40.0F});
    fixture.level.add<UiDropdown>(field, UiDropdown{.selected = 1});
    fixture.level.add<Text>(field);
    const ecs::Entity list = fixture.level.spawn();
    UiRect listRect = UiRect::anchored({0.0F, 0.0F}, {100.0F, 380.0F}, {160.0F, 120.0F});
    listRect.layer = 1;
    fixture.level.add<UiRect>(list, listRect);
    fixture.level.add<UiDropdownList>(list, UiDropdownList{.dropdown = field});
    const std::array<const char*, 3> names{"Low", "Medium", "High"};
    std::array<ecs::Entity, 3> options{};
    for (u32 index = 0; index < options.size(); ++index) {
        options[index] = fixture.level.spawn();
        fixture.level.add<UiRect>(
            options[index], UiRect::anchored({0.0F, 0.0F}, {0.0F, 80.0F - (40.0F * static_cast<f32>(index))},
                                             {160.0F, 40.0F}));
        fixture.level.add<UiButton>(options[index]);
        fixture.level.add<UiDropdownOption>(options[index],
                                            UiDropdownOption{.dropdown = field, .index = index});
        fixture.level.add<Text>(options[index], Text{.text = names[index]});
        setParent(world, options[index], list);
    }
    const ecs::Entity below = fixture.button({100.0F, 300.0F}, {160.0F, 40.0F});
    ecs::EventCursor changedCursor;
    std::vector<u32> changes;
    const auto frame = [&] {
        fixture.frame();
        fixture.screen().cancel = false;
        world.resource<ecs::Events<UiDropdownChanged>>().read(changedCursor,
                                                              [&](const UiDropdownChanged& event) {
                                                                  CHECK(event.entity == field);
                                                                  changes.push_back(event.selected);
                                                              });
        fixture.layout();
    };
    const auto click = [&](Vec2 at) {
        fixture.mouse(at);
        fixture.screen().mousePressed = true;
        fixture.screen().mouseDown = true;
        frame();
        fixture.screen().mouseDown = false;
        fixture.screen().mouseReleased = true;
        frame();
    };
    const UiDropdown& dropdown = world.get<UiDropdown>(field);
    fixture.layout();
    frame();
    CHECK(world.get<Text>(field).text == "Medium");
    CHECK_FALSE(world.get<UiRect>(list).visible);

    // Confirm opens it on the selected option; the focus stays among the options.
    world.resource<UiFocus>().focused = field;
    fixture.screen().confirm = true;
    frame();
    CHECK(dropdown.open);
    CHECK(world.get<UiRect>(list).visible);
    CHECK(fixture.focused() == options[1]);
    fixture.screen().navDown = true;
    frame();
    CHECK(fixture.focused() == options[2]);
    fixture.screen().navDown = true;
    frame();
    CHECK(fixture.focused() == options[2]); // not the button below the list
    fixture.screen().confirm = true;
    frame();
    CHECK_FALSE(dropdown.open);
    CHECK(dropdown.selected == 2);
    CHECK(fixture.focused() == field);
    CHECK(changes == std::vector<u32>{2});
    frame();
    CHECK(world.get<Text>(field).text == "High");
    CHECK_FALSE(world.get<UiRect>(list).visible);

    // The mouse: a click on the field opens it, a press outside closes it, a click on an option picks it.
    click({120.0F, 510.0F});
    CHECK(dropdown.open);
    click({600.0F, 600.0F});
    CHECK_FALSE(dropdown.open);
    CHECK(fixture.clicks.size() == 3); // the confirm on the field, the confirm on an option and the field
    click({120.0F, 510.0F});
    REQUIRE(dropdown.open);
    click({120.0F, 470.0F}); // "Low"
    CHECK_FALSE(dropdown.open);
    CHECK(dropdown.selected == 0);
    CHECK(changes == std::vector<u32>{2, 0});
    CHECK(fixture.clicks.back() == options[0]);

    // Cancel closes it and gives the focus back; picking the option already selected sends nothing.
    click({120.0F, 510.0F});
    REQUIRE(dropdown.open);
    fixture.screen().cancel = true;
    frame();
    CHECK_FALSE(dropdown.open);
    CHECK(fixture.focused() == field);
    click({120.0F, 510.0F});
    click({120.0F, 470.0F});
    CHECK(changes.size() == 2);
    CHECK(fixture.stateOf(below) == UiButtonState::Normal);
}

TEST_CASE("UI widgets: sliders move with left and right and with a drag", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.button({100.0F, 100.0F}, {200.0F, 20.0F});
    fixture.level.add<UiSlider>(entity, UiSlider{.value = 0.5F, .step = 0.25F});
    fixture.layout();
    fixture.level.world().resource<UiFocus>().focused = entity;
    fixture.screen().navRight = true;
    fixture.frame();
    fixture.screen().navRight = true;
    fixture.frame();
    fixture.screen().navRight = true; // already full: no event
    fixture.frame();
    CHECK(fixture.values == std::vector<f32>{0.75F, 1.0F});

    fixture.mouse({150.0F, 110.0F});
    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
    CHECK(fixture.level.world().get<UiSlider>(entity).value == Approx(0.25F));
    fixture.mouse({500.0F, 110.0F}); // dragging past the end, outside the slider
    fixture.frame();
    CHECK(fixture.level.world().get<UiSlider>(entity).value == Approx(1.0F));
}

TEST_CASE("UI widgets: a progress bar's trail holds, then eases down to the value", "[scene][ui]") {
    Scene level("bar");
    const ecs::Entity entity = level.spawn();
    level.add<UiProgressBar>(entity, UiProgressBar{.trailDelay = 0.25F, .trailSpeed = 1.0F});
    const auto step = [&](f32 dt) {
        level.time().advance(dt, dt);
        level.run(ecs::Phase::PostUpdate);
    };
    step(0.1F);
    level.world().get<UiProgressBar>(entity).value = 0.5F;
    step(0.25F);
    CHECK(level.world().get<UiProgressBar>(entity).trail == Approx(1.0F));
    step(0.25F);
    CHECK(level.world().get<UiProgressBar>(entity).trail == Approx(0.75F));
    step(1.0F);
    CHECK(level.world().get<UiProgressBar>(entity).trail == Approx(0.5F));
    level.world().get<UiProgressBar>(entity).value = 0.9F; // rising: no trail
    step(0.1F);
    CHECK(level.world().get<UiProgressBar>(entity).trail == Approx(0.9F));
}

TEST_CASE("UI widgets: nine-slice corners keep their size at any panel size", "[scene][ui]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const std::vector<std::byte> texels(usize{9} * 9 * 4, std::byte{255});
    const auto texture = registry.load<renderer::Texture>(
        "test://panel", [&] { return renderer::Texture::create(*device, {9, 9}, texels); });
    for (const Vec2 size : {Vec2{40.0F, 30.0F}, Vec2{600.0F, 200.0F}}) {
        Scene level("slice");
        level.world().resource<UiScreen>() = {.outputSize = {1280, 720}, .windowSize = {1280, 720}};
        const ecs::Entity panel = level.spawn();
        level.add<UiRect>(panel, UiRect::anchored({0.0F, 0.0F}, {10.0F, 20.0F}, size));
        level.add<SpriteRenderer>(panel, SpriteRenderer{.texture = texture});
        level.add<UiNineSlice>(panel, UiNineSlice{.border = Vec4{3.0F}, .unitsPerTexel = 4.0F});
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::PostUpdate);
        level.world().resource<RenderExtraction>().targetSize = {1280, 720};
        level.run(ecs::Phase::Extract);
        const auto& sprites = level.world().resource<RenderExtraction>().packet.uiSprites;
        REQUIRE(sprites.size() == 9);
        int corners = 0;
        for (const renderer::SpriteDrawItem& piece : sprites) {
            const Vec2 origin = Vec2{piece.world * Vec4{0.0F, 0.0F, 0.0F, 1.0F}};
            const bool cornerX = origin.x == Approx(10.0F) || origin.x == Approx(10.0F + size.x - 12.0F);
            const bool cornerY = origin.y == Approx(20.0F) || origin.y == Approx(20.0F + size.y - 12.0F);
            if (cornerX && cornerY) {
                ++corners;
                CHECK(piece.size.x == Approx(12.0F));
                CHECK(piece.size.y == Approx(12.0F));
                CHECK(piece.uv.max.x - piece.uv.min.x == Approx(3.0F / 9.0F));
                CHECK(piece.uv.max.y - piece.uv.min.y == Approx(3.0F / 9.0F));
            }
        }
        CHECK(corners == 4);
    }
}

// ---- toggles (#710) ---------------------------------------------------------------------------------------

namespace {

// Click the button at `ui` with the mouse: a press and a release on it, over two frames.
void click(Fixture& fixture, Vec2 ui) {
    fixture.mouse(ui);
    fixture.frame();
    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
    fixture.screen().mouseDown = false;
    fixture.screen().mouseReleased = true;
    fixture.frame();
}

std::vector<UiToggled> drain(Fixture& fixture, ecs::EventCursor& cursor) {
    std::vector<UiToggled> events;
    fixture.level.world().resource<ecs::Events<UiToggled>>().read(
        cursor, [&](const UiToggled& event) { events.push_back(event); });
    return events;
}

} // namespace

TEST_CASE("UI buttons: a second click soon after on the same button is a double click", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity one = fixture.button({100.0F, 100.0F});
    const ecs::Entity other = fixture.button({300.0F, 100.0F});
    fixture.layout();
    ecs::EventCursor cursor = fixture.level.world().resource<ecs::Events<UiClicked>>().latest();
    const auto counts = [&] {
        std::vector<std::pair<ecs::Entity, u32>> seen;
        fixture.level.world().resource<ecs::Events<UiClicked>>().read(
            cursor, [&](const UiClicked& event) { seen.emplace_back(event.entity, event.count); });
        return seen;
    };
    const auto wait = [&](f32 seconds) {
        Time& time = fixture.level.world().resource<Time>();
        time.advance(seconds, 1.0F / 60.0F);
        fixture.frame();
        time.advance(0.0F, 1.0F / 60.0F); // the frames of a click take no time
    };

    click(fixture, {120.0F, 110.0F});
    CHECK(counts() == std::vector<std::pair<ecs::Entity, u32>>{{one, 1U}});
    wait(0.1F);
    click(fixture, {120.0F, 110.0F});
    CHECK(counts() == std::vector<std::pair<ecs::Entity, u32>>{{one, 2U}});
    // Too late for a double click: a click of its own.
    wait(0.5F);
    click(fixture, {120.0F, 110.0F});
    CHECK(counts() == std::vector<std::pair<ecs::Entity, u32>>{{one, 1U}});
    // Another button starts a run of its own, and a confirm is never a second click.
    click(fixture, {320.0F, 110.0F});
    CHECK(counts() == std::vector<std::pair<ecs::Entity, u32>>{{other, 1U}});
    fixture.level.world().resource<UiFocus>().focused = other;
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(counts() == std::vector<std::pair<ecs::Entity, u32>>{{other, 1U}});
}

TEST_CASE("UI toggles: a click or confirm flips it and sends the new state once", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity box = fixture.button({100.0F, 100.0F});
    fixture.level.add<UiToggle>(box);
    fixture.layout();
    ecs::EventCursor cursor = fixture.level.world().resource<ecs::Events<UiToggled>>().latest();

    click(fixture, {120.0F, 110.0F});
    CHECK(fixture.level.world().get<UiToggle>(box).on);
    std::vector<UiToggled> events = drain(fixture, cursor);
    REQUIRE(events.size() == 1);
    CHECK(events[0].entity == box);
    CHECK(events[0].on);
    fixture.frame();
    CHECK(drain(fixture, cursor).empty()); // not again on the next frame

    click(fixture, {120.0F, 110.0F});
    CHECK_FALSE(fixture.level.world().get<UiToggle>(box).on);
    events = drain(fixture, cursor);
    REQUIRE(events.size() == 1);
    CHECK_FALSE(events[0].on);

    // The focused toggle flips on confirm, with no mouse.
    fixture.mouse({0.0F, 0.0F});
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(fixture.level.world().get<UiToggle>(box).on);
    CHECK(drain(fixture, cursor).size() == 1);
}

TEST_CASE("UI toggles: a toggle is tinted by its button state and by its on color while on", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity box = fixture.button({100.0F, 100.0F});
    fixture.level.add<SpriteRenderer>(box);
    fixture.level.add<UiToggle>(
        box, UiToggle{.on = false, .onColor = {.r = 0.5F, .g = 1.0F, .b = 1.0F, .a = 1.0F}});
    fixture.layout();
    fixture.mouse({0.0F, 0.0F});
    fixture.frame();
    const Color off = fixture.level.world().get<SpriteRenderer>(box).tint;
    fixture.level.world().get<UiToggle>(box).on = true;
    fixture.frame();
    const Color on = fixture.level.world().get<SpriteRenderer>(box).tint;
    CHECK(on.r == Approx(off.r * 0.5F));
    CHECK(on.g == Approx(off.g));
    CHECK(on.a == Approx(off.a));
}

TEST_CASE("UI toggles: with onReplaces, a toggle that is on is its on color, greyed out when disabled",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity tab = fixture.button({100.0F, 100.0F});
    fixture.level.add<SpriteRenderer>(tab);
    const Color selected{.r = 0.9F, .g = 0.5F, .b = 0.1F, .a = 1.0F};
    fixture.level.add<UiToggle>(tab, UiToggle{.on = true, .onColor = selected, .onReplaces = true});
    fixture.layout();
    fixture.mouse({0.0F, 0.0F});
    fixture.frame();
    CHECK(fixture.level.world().get<SpriteRenderer>(tab).tint == selected);
    fixture.mouse({110.0F, 110.0F}); // hovered, it stays the color of what is selected
    fixture.frame();
    CHECK(fixture.level.world().get<SpriteRenderer>(tab).tint == selected);
    fixture.level.world().get<UiButton>(tab).disabled = true;
    fixture.frame();
    CHECK(fixture.level.world().get<SpriteRenderer>(tab).tint ==
          fixture.level.world().get<UiButton>(tab).disabledColor);
    fixture.level.world().get<UiToggle>(tab).on = false;
    fixture.level.world().get<UiButton>(tab).disabled = false;
    fixture.mouse({0.0F, 0.0F});
    fixture.frame();
    CHECK(fixture.level.world().get<SpriteRenderer>(tab).tint ==
          fixture.level.world().get<UiButton>(tab).normal);
}

TEST_CASE("UI toggles: a mark shows while its toggle is on, in the frame of the click", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity box = fixture.button({100.0F, 100.0F}, {20.0F, 20.0F});
    fixture.level.add<UiToggle>(box);
    const ecs::Entity mark = fixture.level.spawn();
    fixture.level.add<UiRect>(mark, UiRect::filled(2.0F));
    fixture.level.add<UiToggleMark>(mark, UiToggleMark{.toggle = box});
    fixture.layout();
    fixture.frame();
    const auto shown = [&] { return fixture.level.world().get<UiRect>(mark).visible; };
    CHECK_FALSE(shown());

    click(fixture, {110.0F, 110.0F});
    CHECK(fixture.level.world().get<UiToggle>(box).on);
    CHECK(shown());
    click(fixture, {110.0F, 110.0F});
    CHECK_FALSE(shown());

    // A toggle set by the program shows by the next frame; a mark whose toggle is gone hides.
    fixture.level.world().get<UiToggle>(box).on = true;
    fixture.frame();
    CHECK(shown());
    fixture.level.world().destroy(box);
    fixture.frame();
    CHECK_FALSE(shown());
}

TEST_CASE("UI toggles: toggles of a group are radio buttons, exactly one on", "[scene][ui]") {
    Fixture fixture;
    std::array<ecs::Entity, 3> options{};
    for (usize index = 0; index < options.size(); ++index) {
        options[index] = fixture.button({100.0F + (150.0F * static_cast<f32>(index)), 100.0F});
        fixture.level.add<UiToggle>(options[index]);
        fixture.level.add<UiToggleGroup>(options[index], UiToggleGroup{.group = 7});
    }
    const ecs::Entity alone = fixture.button({100.0F, 300.0F}); // a toggle outside the group
    fixture.level.add<UiToggle>(alone);
    fixture.layout();
    ecs::EventCursor cursor = fixture.level.world().resource<ecs::Events<UiToggled>>().latest();
    const auto on = [&](ecs::Entity entity) { return fixture.level.world().get<UiToggle>(entity).on; };

    click(fixture, {120.0F, 110.0F}); // the first
    CHECK(on(options[0]));
    CHECK(drain(fixture, cursor).size() == 1);
    click(fixture, {420.0F, 110.0F}); // the third: the first goes off
    CHECK_FALSE(on(options[0]));
    CHECK(on(options[2]));
    const std::vector<UiToggled> events = drain(fixture, cursor);
    REQUIRE(events.size() == 2); // the third on, the first off
    CHECK(events[0].entity == options[2]);
    CHECK(events[1].entity == options[0]);
    CHECK_FALSE(events[1].on);
    click(fixture, {420.0F, 110.0F}); // a click on the one that is on does nothing
    CHECK(on(options[2]));
    CHECK(drain(fixture, cursor).empty());

    click(fixture, {120.0F, 310.0F}); // the one outside the group flips on its own
    CHECK(on(alone));
    CHECK(on(options[2]));
}

// ---- text input (#714) ------------------------------------------------------------------------------------

namespace {

struct TextFixture : Fixture {
    TextFixture() {
        field = button({100.0F, 100.0F}, {200.0F, 30.0F});
        level.add<UiTextInput>(field, UiTextInput{.placeholder = "name"});
        level.add<Text>(field);
        layout();
        level.world().resource<UiFocus>().focused = field;
    }

    UiTextInput& input() { return level.world().get<UiTextInput>(field); }
    std::string shown() { return level.world().get<Text>(field).text; }

    // One frame with `edit` as the keyboard's work; the events of it.
    void type(UiTextEdit edit) {
        screen().edit = std::move(edit);
        frame();
        screen().edit = {};
    }
    void type(std::string text) { type(UiTextEdit{.typed = std::move(text)}); }

    ecs::Entity field;
};

} // namespace

TEST_CASE(
    "UI text input: typed text is inserted at the caret and shown, backspace and delete remove code points",
    "[scene][ui][text_input]") {
    TextFixture fixture;
    fixture.frame();
    CHECK(fixture.shown()
              .empty()); // a focused empty field shows nothing: the placeholder is for one without focus
    fixture.type("abc");
    CHECK(fixture.input().text == "abc");
    CHECK(fixture.input().cursor == 3);
    CHECK(fixture.shown() == "abc");
    fixture.type(UiTextEdit{.left = true});
    fixture.type("X");
    CHECK(fixture.input().text == "abXc"); // at the caret, not at the end
    fixture.type(UiTextEdit{.backspace = true});
    CHECK(fixture.input().text == "abc");
    fixture.type(UiTextEdit{.del = true});
    CHECK(fixture.input().text == "ab");
    fixture.type(UiTextEdit{.del = true});
    CHECK(fixture.input().text == "ab"); // nothing after the caret
    fixture.type(UiTextEdit{.home = true});
    fixture.type(UiTextEdit{.backspace = true});
    CHECK(fixture.input().text == "ab"); // nothing before it
    fixture.type(UiTextEdit{.end = true});
    CHECK(fixture.input().cursor == 2);
}

TEST_CASE("UI text input: the caret moves by code points over multi-byte characters",
          "[scene][ui][text_input]") {
    TextFixture fixture;
    fixture.type("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x99\x82z"); // a, e acute, euro sign, a smiling face, z: 1 + 2
                                                            // + 3 + 4 + 1 bytes
    CHECK(fixture.input().text.size() == 11);
    CHECK(codePointCount(fixture.input().text) == 5);
    fixture.type(UiTextEdit{.left = true});
    CHECK(fixture.input().cursor == 10);
    fixture.type(UiTextEdit{.left = true}); // over the 4-byte face
    CHECK(fixture.input().cursor == 6);
    fixture.type(UiTextEdit{.backspace = true}); // the 3-byte euro sign, whole
    CHECK(fixture.input().text == "a\xC3\xA9\xF0\x9F\x99\x82z");
    fixture.type(UiTextEdit{.right = true}); // over the face
    fixture.type(UiTextEdit{.del = true});   // the z
    CHECK(fixture.input().text == "a\xC3\xA9\xF0\x9F\x99\x82");
    CHECK(previousCodePoint("\xC3\xA9", 2) == 0);
    CHECK(nextCodePoint("\xC3\xA9", 0) == 2);
    CHECK(nextCodePoint("ab", 2) == 2);
    CHECK(previousCodePoint("ab", 0) == 0);
}

TEST_CASE("UI text input: shift extends a selection that typing, delete and the arrows then use",
          "[scene][ui][text_input]") {
    TextFixture fixture;
    fixture.type("hello world");
    fixture.type(UiTextEdit{.left = true, .shift = true});
    fixture.type(UiTextEdit{.left = true, .shift = true});
    CHECK(fixture.input().cursor == 9);
    CHECK(fixture.input().anchor == 11);
    fixture.type("LD"); // replaces the selection
    CHECK(fixture.input().text == "hello worLD");
    fixture.type(UiTextEdit{.selectAll = true});
    CHECK(fixture.input().anchor == 0);
    CHECK(fixture.input().cursor == 11);
    fixture.type(UiTextEdit{.left = true}); // collapses to the low end
    CHECK(fixture.input().cursor == 0);
    CHECK(fixture.input().anchor == 0);
    fixture.type(UiTextEdit{.end = true, .shift = true});
    fixture.type(UiTextEdit{.backspace = true}); // removes the selection, not one character
    CHECK(fixture.input().text.empty());
    fixture.type("xy");
    fixture.type(UiTextEdit{.home = true, .shift = true});
    fixture.type(UiTextEdit{.right = true}); // collapses to the high end
    CHECK(fixture.input().cursor == 2);
}

TEST_CASE("UI text input: copy and cut go out through the screen and paste comes in",
          "[scene][ui][text_input]") {
    TextFixture fixture;
    fixture.type("hello world");
    fixture.type(UiTextEdit{.home = true});
    fixture.type(UiTextEdit{.right = true, .shift = true});
    fixture.type(UiTextEdit{.right = true, .shift = true});
    fixture.type(UiTextEdit{.right = true, .shift = true});
    fixture.type(UiTextEdit{.right = true, .shift = true});
    fixture.type(UiTextEdit{.right = true, .shift = true});
    fixture.screen().edit = UiTextEdit{.copy = true};
    fixture.frame();
    CHECK(fixture.screen().copied == "hello");
    CHECK(fixture.input().text == "hello world"); // copy changes nothing
    fixture.screen().edit = UiTextEdit{.cut = true};
    fixture.frame();
    CHECK(fixture.screen().copied == "hello");
    CHECK(fixture.input().text == " world");
    fixture.screen().edit = {};
    fixture.frame();
    CHECK(fixture.screen().copied.empty()); // nothing to copy the frame after
    fixture.type(UiTextEdit{.end = true});
    fixture.type(UiTextEdit{.paste = true, .pasteText = "!\xC3\xA9"});
    CHECK(fixture.input().text == " world!\xC3\xA9");
    // A copy with nothing selected copies nothing.
    fixture.screen().edit = UiTextEdit{.copy = true};
    fixture.frame();
    CHECK(fixture.screen().copied.empty());
}

TEST_CASE("UI text input: the most characters a field holds, whole code points", "[scene][ui][text_input]") {
    TextFixture fixture;
    fixture.input().maxChars = 4;
    fixture.type("ab\xC3\xA9");
    CHECK(codePointCount(fixture.input().text) == 3);
    fixture.type("cdef"); // room for one more
    CHECK(fixture.input().text == "ab\xC3\xA9"
                                  "c");
    fixture.type(UiTextEdit{.paste = true, .pasteText = "zzz"});
    CHECK(codePointCount(fixture.input().text) == 4);
    fixture.type(UiTextEdit{.backspace = true});
    fixture.type(
        UiTextEdit{.paste = true, .pasteText = "\xC3\xA9\xC3\xA9"}); // two 2-byte characters, room for one
    CHECK(fixture.input().text == "ab\xC3\xA9\xC3\xA9");
}

TEST_CASE("UI text input: changes and submits are events, left and right do not move the focus, and an "
          "unfocused field "
          "shows its placeholder",
          "[scene][ui][text_input]") {
    TextFixture fixture;
    const ecs::Entity other = fixture.button({400.0F, 100.0F});
    fixture.layout();
    ecs::EventCursor changes = fixture.level.world().resource<ecs::Events<UiTextChanged>>().latest();
    ecs::EventCursor submits = fixture.level.world().resource<ecs::Events<UiTextSubmitted>>().latest();
    const auto count = [&](auto& cursor, auto type) {
        usize total = 0;
        fixture.level.world().resource<ecs::Events<decltype(type)>>().read(cursor,
                                                                           [&](const auto&) { ++total; });
        return total;
    };
    fixture.type("a");
    CHECK(count(changes, UiTextChanged{}) == 1);
    fixture.type(UiTextEdit{.left = true}); // moving the caret is not a change
    CHECK(count(changes, UiTextChanged{}) == 0);
    fixture.screen().navRight = true; // the same key: the focus stays on the field
    fixture.type(UiTextEdit{.right = true});
    CHECK(fixture.level.world().resource<UiFocus>().focused == fixture.field);
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(count(submits, UiTextSubmitted{}) == 1);
    // Focus elsewhere: the empty field shows its placeholder again.
    fixture.input().text.clear();
    fixture.input().cursor = fixture.input().anchor = 0;
    fixture.level.world().resource<UiFocus>().focused = other;
    fixture.frame();
    CHECK(fixture.shown() == "name");
}

// ---- tabs (#716) ------------------------------------------------------------------------------------------

TEST_CASE("UI tabs: the panel of the tab that is on shows, and the others hide, in the frame of the click",
          "[scene][ui][tabs]") {
    Fixture fixture;
    constexpr u32 kBar = 3;
    std::array<ecs::Entity, 3> tabs{};
    std::array<ecs::Entity, 3> panels{};
    for (u32 index = 0; index < 3; ++index) {
        tabs[index] = fixture.button({100.0F + (110.0F * static_cast<f32>(index)), 600.0F}, {100.0F, 30.0F});
        fixture.level.add<UiToggle>(tabs[index], UiToggle{.on = index == 0});
        fixture.level.add<UiToggleGroup>(tabs[index], UiToggleGroup{.group = kBar});
        fixture.level.add<UiTabIndex>(tabs[index], UiTabIndex{.index = index});
        panels[index] = fixture.level.spawn();
        fixture.level.add<UiRect>(panels[index], UiRect::filled(20.0F));
        fixture.level.add<UiTabPanel>(panels[index], UiTabPanel{.group = kBar, .index = index});
    }
    fixture.layout();
    fixture.frame();
    const auto shown = [&](u32 index) { return fixture.level.world().get<UiRect>(panels[index]).visible; };
    CHECK(shown(0));
    CHECK_FALSE(shown(1));
    CHECK_FALSE(shown(2));

    click(fixture, {370.0F, 610.0F}); // the third tab
    CHECK_FALSE(shown(0));
    CHECK_FALSE(shown(1));
    CHECK(shown(2));
    click(fixture, {260.0F, 610.0F}); // the second
    CHECK_FALSE(shown(2));
    CHECK(shown(1));
    click(fixture, {260.0F, 610.0F}); // the one that is on stays on: a radio button
    CHECK(shown(1));

    // A panel of another bar is not touched, and one with no tab that is on hides.
    const ecs::Entity stranger = fixture.level.spawn();
    fixture.level.add<UiRect>(stranger, UiRect::filled(0.0F));
    fixture.level.add<UiTabPanel>(stranger, UiTabPanel{.group = 99, .index = 0});
    fixture.frame();
    CHECK_FALSE(fixture.level.world().get<UiRect>(stranger).visible);
}

// ---- tooltips (#592) --------------------------------------------------------------------------------------

namespace {

// A tip of `size` that the tooltip system shows and places.
ecs::Entity tipOf(Fixture& fixture, Vec2 size) {
    const ecs::Entity tip = fixture.level.spawn();
    fixture.level.add<UiRect>(tip, UiRect::anchored({0.5F, 0.5F}, {0.0F, 0.0F}, size));
    return tip;
}

bool shows(Fixture& fixture, ecs::Entity tip) {
    return fixture.level.world().get<UiRect>(tip).visible;
}

} // namespace

TEST_CASE(
    "UI tooltips: the tip shows under its rect once the mouse has rested there, and hides when it leaves",
    "[scene][ui][tooltips]") {
    Fixture fixture;
    const ecs::Entity button = fixture.button({100.0F, 100.0F});
    const ecs::Entity tip = tipOf(fixture, {60.0F, 20.0F});
    fixture.level.add<UiTooltip>(button, UiTooltip{.tip = tip, .delay = 0.5F});
    fixture.level.time().advance(0.3F, 0.3F);
    fixture.layout();

    fixture.mouse({120.0F, 110.0F});
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
    fixture.frame();
    REQUIRE(shows(fixture, tip));
    // Centered under the button, the gap below it, measured from the screen's bottom-left.
    const UiRect& placed = fixture.level.world().get<UiRect>(tip);
    CHECK(placed.anchorMin == Vec2{0.0F});
    CHECK(placed.anchorMax == Vec2{0.0F});
    CHECK(placed.pivot == Vec2{0.0F});
    CHECK(placed.position.x == Approx(110.0F));
    CHECK(placed.position.y == Approx(76.0F));
    CHECK(placed.size == Vec2{60.0F, 20.0F});

    // Moving on the same rect keeps it; leaving hides it, and coming back waits the delay again.
    fixture.mouse({150.0F, 120.0F});
    fixture.frame();
    CHECK(shows(fixture, tip));
    fixture.mouse({600.0F, 600.0F});
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
    fixture.mouse({120.0F, 110.0F});
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
}

TEST_CASE(
    "UI tooltips: a tip with no room under its rect goes over it, inside the screen and its parent rect",
    "[scene][ui][tooltips]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    // At the bottom-right corner: no room under, and centered it would stick out to the right.
    const ecs::Entity corner = fixture.button({1250.0F, 5.0F}, {40.0F, 20.0F});
    const ecs::Entity tip = tipOf(fixture, {100.0F, 30.0F});
    fixture.level.add<UiTooltip>(corner, UiTooltip{.tip = tip, .delay = 0.0F});
    // A tip inside a panel is placed from the panel's corner.
    const ecs::Entity panel = fixture.level.spawn();
    fixture.level.add<UiRect>(panel, UiRect::anchored({0.0F, 0.0F}, {200.0F, 300.0F}, {400.0F, 300.0F}));
    const ecs::Entity inside = tipOf(fixture, {60.0F, 30.0F});
    setParent(world, inside, panel);
    const ecs::Entity middle = fixture.button({300.0F, 400.0F});
    fixture.level.add<UiTooltip>(middle, UiTooltip{.tip = inside, .delay = 0.0F, .gap = 6.0F});
    fixture.layout();

    fixture.mouse({1260.0F, 10.0F});
    fixture.frame();
    REQUIRE(shows(fixture, tip));
    CHECK(world.get<UiRect>(tip).position.x == Approx(1180.0F));
    CHECK(world.get<UiRect>(tip).position.y == Approx(29.0F));
    CHECK_FALSE(shows(fixture, inside));

    fixture.mouse({320.0F, 420.0F});
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
    REQUIRE(shows(fixture, inside));
    fixture.layout();
    const Rect laidOut = world.get<UiResolved>(inside).rect;
    CHECK(laidOut.position.x == Approx(310.0F));
    CHECK(laidOut.position.y == Approx(364.0F));
}

TEST_CASE("UI tooltips: the keyboard focus shows the tip of its button, and a press or confirm hides it",
          "[scene][ui][tooltips]") {
    Fixture fixture;
    const ecs::Entity left = fixture.button({100.0F, 400.0F});
    const ecs::Entity right = fixture.button({300.0F, 400.0F});
    // One tip shared by both buttons.
    const ecs::Entity tip = tipOf(fixture, {60.0F, 20.0F});
    fixture.level.add<UiTooltip>(left, UiTooltip{.tip = tip, .delay = 0.5F});
    fixture.level.add<UiTooltip>(right, UiTooltip{.tip = tip, .delay = 0.5F});
    fixture.level.time().advance(0.6F, 0.6F);
    fixture.mouse({600.0F, 100.0F});
    fixture.layout();
    fixture.frame();

    fixture.screen().navRight = true;
    fixture.frame();
    REQUIRE(fixture.focused() == left);
    CHECK_FALSE(shows(fixture, tip));
    fixture.frame();
    REQUIRE(shows(fixture, tip));
    CHECK(fixture.level.world().get<UiRect>(tip).position.x == Approx(110.0F));

    // Confirm uses the button: the tip goes until the focus moves.
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
    fixture.screen().navRight = true;
    fixture.frame();
    REQUIRE(fixture.focused() == right);
    fixture.frame();
    REQUIRE(shows(fixture, tip));
    CHECK(fixture.level.world().get<UiRect>(tip).position.x == Approx(310.0F));

    // The mouse moving hands the choice back to it: over nothing, no tip.
    fixture.mouse({700.0F, 100.0F});
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));

    // A press on the rect under the mouse hides its tip too.
    fixture.mouse({120.0F, 410.0F});
    fixture.frame();
    fixture.frame();
    REQUIRE(shows(fixture, tip));
    fixture.screen().mousePressed = true;
    fixture.frame();
    CHECK_FALSE(shows(fixture, tip));
}

namespace {

// A hidden panel of `size` at `position` on `layer`, with a UiModal.
ecs::Entity modalOf(Fixture& fixture, Vec2 position, Vec2 size, i16 layer, const UiModal& modal = {}) {
    const ecs::Entity panel = fixture.level.spawn();
    UiRect rect = UiRect::anchored({0.0F, 0.0F}, position, size);
    rect.layer = layer;
    rect.visible = false;
    fixture.level.add<UiRect>(panel, rect);
    fixture.level.add<UiModal>(panel, modal);
    return panel;
}

// A button inside `panel`, `offset` from its bottom-left corner.
ecs::Entity buttonIn(Fixture& fixture, ecs::Entity panel, Vec2 offset) {
    const ecs::Entity entity = fixture.button(offset);
    setParent(fixture.level.world(), entity, panel);
    return entity;
}

// Shows or hides `panel`, and lays it out as the game's frame would.
void setShown(Fixture& fixture, ecs::Entity panel, bool shown) {
    fixture.level.world().get<UiRect>(panel).visible = shown;
    fixture.layout();
}

std::vector<ecs::Entity> dismissed(Fixture& fixture, ecs::EventCursor& cursor) {
    std::vector<ecs::Entity> entities;
    fixture.level.world().resource<ecs::Events<UiModalDismissed>>().read(
        cursor, [&](const UiModalDismissed& event) { entities.push_back(event.entity); });
    return entities;
}

} // namespace

TEST_CASE(
    "UI modals: a dialog keeps the mouse, keyboard and gamepad inside, and gives the focus back when it "
    "closes",
    "[scene][ui][modals]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity opener = fixture.button({100.0F, 100.0F});
    const ecs::Entity behind = fixture.button({100.0F, 300.0F});
    const ecs::Entity tip = tipOf(fixture, {60.0F, 20.0F});
    fixture.level.add<UiTooltip>(behind, UiTooltip{.tip = tip, .delay = 0.0F});
    // The dialog spans x 400 to 800 and y 200 to 500; its buttons sit at (420, 220) and (520, 220).
    const ecs::Entity dialog = modalOf(fixture, {400.0F, 200.0F}, {400.0F, 300.0F}, 1);
    const ecs::Entity ok = buttonIn(fixture, dialog, {20.0F, 20.0F});
    const ecs::Entity cancel = buttonIn(fixture, dialog, {120.0F, 20.0F});
    world.get<UiModal>(dialog).firstFocus = ok;
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    world.resource<UiFocus>().focused = opener;
    fixture.frame();
    CHECK_FALSE(world.resource<UiPointer>().overUi);

    setShown(fixture, dialog, true);
    fixture.frame();
    CHECK(world.get<UiModal>(dialog).shown);
    CHECK(fixture.focused() == ok);
    CHECK(world.resource<UiPointer>().overUi); // the game ignores the mouse everywhere

    // The keyboard and gamepad stay among the dialog's buttons.
    fixture.screen().navRight = true;
    fixture.frame();
    CHECK(fixture.focused() == cancel);
    fixture.screen().navDown = true;
    fixture.frame();
    CHECK(fixture.focused() == cancel); // not the opener below
    fixture.screen().navLeft = true;
    fixture.frame();
    CHECK(fixture.focused() == ok);

    // The mouse reaches nothing behind it: no hover, no click, no tip.
    click(fixture, {120.0F, 310.0F});
    CHECK(fixture.stateOf(behind) == UiButtonState::Normal);
    CHECK(fixture.clicks.empty());
    CHECK_FALSE(shows(fixture, tip));
    CHECK(fixture.focused() == ok);

    // A click inside works; the game hides the dialog and the focus goes back to the opener.
    click(fixture, {440.0F, 230.0F});
    CHECK(fixture.clicks == std::vector<ecs::Entity>{ok});
    setShown(fixture, dialog, false);
    fixture.frame();
    CHECK_FALSE(world.get<UiModal>(dialog).shown);
    CHECK(fixture.focused() == opener);
    fixture.mouse({120.0F, 310.0F});
    fixture.frame();
    CHECK(fixture.stateOf(behind) == UiButtonState::Hovered);
    CHECK(shows(fixture, tip));
}

TEST_CASE("UI modals: cancel or a press outside dismisses a popup, and a dropdown open in it closes first",
          "[scene][ui][modals]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity opener = fixture.button({100.0F, 100.0F});
    const ecs::Entity popup =
        modalOf(fixture, {400.0F, 200.0F}, {200.0F, 200.0F}, 1, UiModal{.closeOnOutsidePress = true});
    const ecs::Entity item = buttonIn(fixture, popup, {20.0F, 20.0F});
    ecs::EventCursor cursor;
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    world.resource<UiFocus>().focused = opener;
    fixture.frame();

    // No first focus: it stays empty until the keyboard moves it, then cancel closes the popup.
    setShown(fixture, popup, true);
    fixture.frame();
    CHECK(fixture.focused().isNull());
    fixture.screen().navDown = true;
    fixture.frame();
    CHECK(fixture.focused() == item);
    fixture.screen().cancel = true;
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK_FALSE(world.get<UiRect>(popup).visible);
    CHECK(fixture.focused() == opener);
    CHECK(dismissed(fixture, cursor) == std::vector<ecs::Entity>{popup});

    // A press inside keeps it; a press outside closes it.
    setShown(fixture, popup, true);
    fixture.frame();
    fixture.mouse({420.0F, 300.0F});
    fixture.screen().mousePressed = true;
    fixture.frame();
    CHECK(world.get<UiRect>(popup).visible);
    fixture.mouse({900.0F, 650.0F});
    fixture.screen().mousePressed = true;
    fixture.frame();
    CHECK_FALSE(world.get<UiRect>(popup).visible);
    CHECK(dismissed(fixture, cursor) == std::vector<ecs::Entity>{popup});

    // While a dropdown in it is open, cancel closes the dropdown and leaves the popup open.
    const ecs::Entity field = buttonIn(fixture, popup, {20.0F, 100.0F});
    fixture.level.add<UiDropdown>(field, UiDropdown{.open = true});
    setShown(fixture, popup, true);
    fixture.frame();
    fixture.screen().cancel = true;
    fixture.frame();
    CHECK_FALSE(world.get<UiDropdown>(field).open);
    CHECK(world.get<UiRect>(popup).visible);
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK_FALSE(world.get<UiRect>(popup).visible);
    CHECK(dismissed(fixture, cursor) == std::vector<ecs::Entity>{popup});

    // A dialog that asks for its own close button ignores cancel.
    world.get<UiModal>(popup).closeOnCancel = false;
    setShown(fixture, popup, true);
    fixture.frame();
    fixture.screen().cancel = true;
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK(world.get<UiRect>(popup).visible);
    CHECK(dismissed(fixture, cursor).empty());
}

TEST_CASE("UI modals: of two open, the one on top is in use until it closes", "[scene][ui][modals]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity dialog = modalOf(fixture, {400.0F, 200.0F}, {400.0F, 300.0F}, 1);
    const ecs::Entity save = buttonIn(fixture, dialog, {20.0F, 20.0F});
    world.get<UiModal>(dialog).firstFocus = save;
    const ecs::Entity confirm = modalOf(fixture, {850.0F, 400.0F}, {200.0F, 100.0F}, 2);
    const ecs::Entity yes = buttonIn(fixture, confirm, {10.0F, 10.0F});
    world.get<UiModal>(confirm).firstFocus = yes;
    ecs::EventCursor cursor;
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    setShown(fixture, dialog, true);
    fixture.frame();
    REQUIRE(fixture.focused() == save);

    setShown(fixture, confirm, true);
    fixture.frame();
    CHECK(fixture.focused() == yes);
    fixture.screen().navLeft = true;
    fixture.frame();
    CHECK(fixture.focused() == yes); // the dialog under it is out of reach
    fixture.mouse({440.0F, 230.0F});
    fixture.frame();
    CHECK(fixture.stateOf(save) == UiButtonState::Normal);

    fixture.screen().cancel = true;
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK(dismissed(fixture, cursor) == std::vector<ecs::Entity>{confirm});
    CHECK(world.get<UiRect>(dialog).visible);
    CHECK(fixture.focused() == save);
    fixture.layout();
    fixture.frame();
    CHECK(fixture.stateOf(save) == UiButtonState::Hovered);
}

namespace {

// A UI rect at `position` that takes the draggables of `accepts`, and no button.
ecs::Entity targetAt(Fixture& fixture, Vec2 position, u32 accepts = ~0U) {
    const ecs::Entity entity = fixture.level.spawn();
    fixture.level.add<UiRect>(entity, UiRect::anchored({0.0F, 0.0F}, position, {80.0F, 40.0F}));
    fixture.level.add<UiDropTarget>(entity, UiDropTarget{.accepts = accepts});
    return entity;
}

// The ghost of a drag: a rect with no parent, over the rest of the UI.
ecs::Entity ghostOf(Fixture& fixture) {
    const ecs::Entity entity = fixture.level.spawn();
    UiRect rect = UiRect::anchored({0.5F, 0.5F}, {0.0F, 0.0F}, {50.0F, 50.0F});
    rect.layer = 5;
    fixture.level.add<UiRect>(entity, rect);
    return entity;
}

template <typename Event>
std::vector<Event> eventsOf(Fixture& fixture, ecs::EventCursor& cursor) {
    std::vector<Event> events;
    fixture.level.world().resource<ecs::Events<Event>>().read(
        cursor, [&](const Event& event) { events.push_back(event); });
    return events;
}

// The drag-and-drop events since the last call, gathered.
struct DragEvents {
    explicit DragEvents(Fixture& gathered)
        : fixture(gathered) {}

    std::vector<ecs::Entity> started() {
        std::vector<ecs::Entity> entities;
        for (const UiDragStarted& event : eventsOf<UiDragStarted>(fixture, startedCursor)) {
            entities.push_back(event.entity);
        }
        return entities;
    }
    // Each drop as the draggable and the target.
    std::vector<std::pair<ecs::Entity, ecs::Entity>> dropped() {
        std::vector<std::pair<ecs::Entity, ecs::Entity>> drops;
        for (const UiDropped& event : eventsOf<UiDropped>(fixture, droppedCursor)) {
            drops.emplace_back(event.entity, event.target);
        }
        return drops;
    }
    std::vector<ecs::Entity> cancelled() {
        std::vector<ecs::Entity> entities;
        for (const UiDragCancelled& event : eventsOf<UiDragCancelled>(fixture, cancelledCursor)) {
            entities.push_back(event.entity);
        }
        return entities;
    }

    Fixture& fixture;
    ecs::EventCursor startedCursor;
    ecs::EventCursor droppedCursor;
    ecs::EventCursor cancelledCursor;
};

// Presses the mouse at `ui`, for a frame.
void press(Fixture& fixture, Vec2 ui) {
    fixture.mouse(ui);
    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
}

// Moves the held mouse to `ui`, for a frame.
void moveTo(Fixture& fixture, Vec2 ui) {
    fixture.mouse(ui);
    fixture.frame();
}

// Releases the mouse where it is, for a frame.
void release(Fixture& fixture) {
    fixture.screen().mouseDown = false;
    fixture.screen().mouseReleased = true;
    fixture.frame();
}

const UiDragState& dragOf(Fixture& fixture) {
    return fixture.level.world().resource<UiDragState>();
}

} // namespace

TEST_CASE("UI drag and drop: the mouse picks up past the threshold, drops on a target that takes it, and a "
          "click stays a click",
          "[scene][ui][drag]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity item = fixture.button({100.0F, 100.0F});
    fixture.level.add<UiDraggable>(item, UiDraggable{.kinds = 1U, .threshold = 4.0F});
    const ecs::Entity icon = fixture.button({10.0F, 10.0F}, {20.0F, 20.0F});
    setParent(world, icon, item);
    const ecs::Entity bag = targetAt(fixture, {400.0F, 100.0F}, 1U);
    targetAt(fixture, {600.0F, 100.0F}, 2U); // armor: another kind
    DragEvents events{fixture};
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    fixture.frame();

    // A press on the icon inside picks up the item once the mouse has moved four units with it held.
    press(fixture, {120.0F, 120.0F});
    moveTo(fixture, {122.0F, 120.0F});
    CHECK(events.started().empty());
    CHECK(dragOf(fixture).source.isNull());
    moveTo(fixture, {130.0F, 120.0F});
    CHECK(events.started() == std::vector<ecs::Entity>{item});
    CHECK(dragOf(fixture).source == item);
    CHECK_FALSE(dragOf(fixture).keyboard);
    CHECK(world.get<UiRect>(item).position.x == Approx(110.0F)); // no ghost: it follows the mouse itself
    CHECK(world.get<UiRect>(item).position.y == Approx(100.0F));
    CHECK(world.resource<UiPointer>().overUi);

    // Over a target of another kind nothing would take it; over the bag it would land there.
    moveTo(fixture, {620.0F, 110.0F});
    CHECK(dragOf(fixture).target.isNull());
    moveTo(fixture, {420.0F, 110.0F});
    CHECK(dragOf(fixture).target == bag);
    CHECK(world.get<UiRect>(item).position.x == Approx(400.0F));

    release(fixture);
    CHECK(events.dropped() == std::vector<std::pair<ecs::Entity, ecs::Entity>>{{item, bag}});
    CHECK(events.cancelled().empty());
    CHECK(dragOf(fixture).source.isNull());
    CHECK(world.get<UiRect>(item).position.x == Approx(100.0F)); // back in its place
    CHECK(world.get<UiRect>(item).position.y == Approx(100.0F));
    CHECK(fixture.clicks.empty());

    // Let go where nothing takes it: cancelled, and back in its place.
    press(fixture, {110.0F, 110.0F});
    moveTo(fixture, {620.0F, 110.0F});
    release(fixture);
    CHECK(events.started() == std::vector<ecs::Entity>{item});
    CHECK(events.cancelled() == std::vector<ecs::Entity>{item});
    CHECK(events.dropped().empty());
    CHECK(world.get<UiRect>(item).position.x == Approx(100.0F));

    // A press and release without moving is a click, not a drag.
    fixture.frame();
    click(fixture, {150.0F, 110.0F});
    CHECK(fixture.clicks == std::vector<ecs::Entity>{item});
    CHECK(events.started().empty());
}

TEST_CASE("UI drag and drop: a ghost follows the mouse in place of the rect, one ghost serves several, and "
          "cancel puts it back",
          "[scene][ui][drag]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity ghost = ghostOf(fixture);
    const ecs::Entity first = fixture.button({100.0F, 100.0F});
    const ecs::Entity second = fixture.button({100.0F, 300.0F});
    fixture.level.add<UiDraggable>(first, UiDraggable{.ghost = ghost});
    fixture.level.add<UiDraggable>(second, UiDraggable{.ghost = ghost});
    DragEvents events{fixture};
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    fixture.frame();
    CHECK_FALSE(shows(fixture, ghost)); // hidden while no drag is on

    press(fixture, {110.0F, 110.0F});
    moveTo(fixture, {190.0F, 150.0F});
    REQUIRE(events.started() == std::vector<ecs::Entity>{first});
    CHECK(shows(fixture, ghost));
    // Where the item was, moved as the mouse did: its corner (100, 100) plus (80, 40).
    const UiRect& placed = world.get<UiRect>(ghost);
    CHECK(placed.anchorMin == Vec2{0.0F});
    CHECK(placed.pivot == Vec2{0.0F});
    CHECK(placed.position.x == Approx(180.0F));
    CHECK(placed.position.y == Approx(140.0F));
    CHECK(world.get<UiRect>(first).position.x == Approx(100.0F)); // the item stays
    moveTo(fixture, {290.0F, 150.0F});
    CHECK(world.get<UiRect>(ghost).position.x == Approx(280.0F));

    // Cancel puts it back, and the mouse still held picks nothing up again.
    fixture.screen().cancel = true;
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK(events.cancelled() == std::vector<ecs::Entity>{first});
    CHECK_FALSE(shows(fixture, ghost));
    moveTo(fixture, {390.0F, 150.0F});
    CHECK(events.started().empty());
    release(fixture);
    CHECK(events.dropped().empty());
    CHECK(events.cancelled().empty());

    // The same ghost shows for the other item, from where that one is.
    press(fixture, {110.0F, 310.0F});
    moveTo(fixture, {120.0F, 310.0F});
    REQUIRE(events.started() == std::vector<ecs::Entity>{second});
    CHECK(shows(fixture, ghost));
    CHECK(world.get<UiRect>(ghost).position.x == Approx(110.0F));
    CHECK(world.get<UiRect>(ghost).position.y == Approx(300.0F));
    release(fixture);
    CHECK(events.cancelled() == std::vector<ecs::Entity>{second});
    CHECK_FALSE(shows(fixture, ghost));
}

TEST_CASE(
    "UI drag and drop: the keyboard and gamepad pick up with confirm, move with the focus and drop with "
    "confirm",
    "[scene][ui][drag]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity ghost = ghostOf(fixture);
    // Three slots in a row, x 100, 200 and 300; the last takes another kind.
    std::array<ecs::Entity, 3> slots{};
    for (std::size_t index = 0; index < slots.size(); ++index) {
        slots[index] = fixture.button({100.0F + (100.0F * static_cast<f32>(index)), 100.0F});
        fixture.level.add<UiDraggable>(slots[index], UiDraggable{.ghost = ghost});
        fixture.level.add<UiDropTarget>(slots[index], UiDropTarget{.accepts = index == 2 ? 2U : 1U});
    }
    DragEvents events{fixture};
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    world.resource<UiFocus>().focused = slots[0];
    fixture.frame();

    // Confirm picks the slot up instead of clicking it; the ghost sits on it.
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(events.started() == std::vector<ecs::Entity>{slots[0]});
    CHECK(dragOf(fixture).keyboard);
    CHECK(dragOf(fixture).target.isNull()); // not on itself
    CHECK(shows(fixture, ghost));
    CHECK(world.get<UiRect>(ghost).position.x == Approx(100.0F));

    // The focus moves it; the ghost goes over the focused slot.
    fixture.screen().navRight = true;
    fixture.frame();
    CHECK(fixture.focused() == slots[1]);
    CHECK(dragOf(fixture).target == slots[1]);
    CHECK(world.get<UiRect>(ghost).position.x == Approx(200.0F));
    fixture.screen().navRight = true;
    fixture.frame();
    CHECK(fixture.focused() == slots[2]);
    CHECK(dragOf(fixture).target.isNull()); // another kind

    // Confirm where nothing takes it does nothing; confirm on a slot that takes it drops it there.
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(dragOf(fixture).source == slots[0]);
    fixture.screen().navLeft = true;
    fixture.frame();
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(events.dropped() == std::vector<std::pair<ecs::Entity, ecs::Entity>>{{slots[0], slots[1]}});
    CHECK_FALSE(shows(fixture, ghost));
    CHECK(fixture.clicks.empty());

    // Confirm on the slot picked up puts it back, and so does cancel.
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(events.started() == std::vector<ecs::Entity>{slots[1]});
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(events.cancelled() == std::vector<ecs::Entity>{slots[1]});
    fixture.screen().confirm = true;
    fixture.frame();
    fixture.screen().cancel = true;
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK(events.started() == std::vector<ecs::Entity>{slots[1]});
    CHECK(events.cancelled() == std::vector<ecs::Entity>{slots[1]});
    CHECK(dragOf(fixture).source.isNull());
    CHECK(fixture.clicks.empty());
}

TEST_CASE("UI drag and drop: inside a modal only its targets take a drop, cancel puts the drag back first, "
          "and a disabled button stays",
          "[scene][ui][drag]") {
    Fixture fixture;
    ecs::World& world = fixture.level.world();
    // The dialog spans x 400 to 800 and y 200 to 500, with an item at (420, 220) and a target at (600, 220).
    const ecs::Entity dialog = modalOf(fixture, {400.0F, 200.0F}, {400.0F, 300.0F}, 1);
    const ecs::Entity item = buttonIn(fixture, dialog, {20.0F, 20.0F});
    fixture.level.add<UiDraggable>(item);
    const ecs::Entity inside = targetAt(fixture, {200.0F, 20.0F});
    setParent(world, inside, dialog);
    targetAt(fixture, {100.0F, 100.0F}); // outside the dialog
    const ecs::Entity locked = fixture.button({100.0F, 600.0F});
    fixture.level.add<UiDraggable>(locked);
    world.get<UiButton>(locked).disabled = true;
    DragEvents events{fixture};
    fixture.mouse({900.0F, 650.0F});
    fixture.layout();
    fixture.frame();

    // A disabled button is not picked up.
    press(fixture, {110.0F, 610.0F});
    moveTo(fixture, {200.0F, 610.0F});
    release(fixture);
    CHECK(events.started().empty());

    // A drag that is on when a modal opens over it is put back.
    world.get<UiButton>(locked).disabled = false;
    fixture.layout();
    press(fixture, {110.0F, 610.0F});
    moveTo(fixture, {200.0F, 610.0F});
    REQUIRE(events.started() == std::vector<ecs::Entity>{locked});
    setShown(fixture, dialog, true);
    fixture.frame();
    CHECK(events.cancelled() == std::vector<ecs::Entity>{locked});
    release(fixture);
    CHECK(world.get<UiRect>(locked).position.x == Approx(100.0F));

    // Inside the dialog the target outside is out of reach and the one inside takes it.
    press(fixture, {430.0F, 230.0F});
    moveTo(fixture, {120.0F, 110.0F});
    REQUIRE(events.started() == std::vector<ecs::Entity>{item});
    CHECK(dragOf(fixture).target.isNull());
    moveTo(fixture, {610.0F, 230.0F});
    CHECK(dragOf(fixture).target == inside);

    // Cancel puts the drag back and leaves the dialog open; the next one closes it.
    fixture.screen().cancel = true;
    fixture.frame();
    CHECK(events.cancelled() == std::vector<ecs::Entity>{item});
    CHECK(world.get<UiRect>(dialog).visible);
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK_FALSE(world.get<UiRect>(dialog).visible);
    release(fixture);
    CHECK(events.dropped().empty());
}

// ---- scroll bars (#592) -----------------------------------------------------------------------------------

namespace {

// A vertical list of five rows of 60 units in a 400 x 200 view (300 of content, 100 to scroll) with a bar
// 20 wide and 200 long at its right: the track is a button, the thumb a plain rect.
struct BarFixture : Fixture {
    explicit BarFixture(bool vertical = true) {
        list = level.spawn();
        level.add<UiRect>(list, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {400.0F, 200.0F}));
        level.add<UiContainer>(list, UiContainer{.kind = UiLayoutKind::Vertical});
        level.add<UiScroll>(list, UiScroll{.horizontal = !vertical, .vertical = vertical});
        for (int index = 0; index < 5; ++index) {
            const ecs::Entity row = level.spawn();
            level.add<UiRect>(row, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {400.0F, 60.0F}));
            setParent(level.world(), row, list);
        }
        track = level.spawn();
        level.add<UiRect>(track, UiRect::anchored({0.0F, 0.0F}, {500.0F, 0.0F}, {20.0F, 200.0F}));
        level.add<UiButton>(track);
        thumb = level.spawn();
        level.add<UiRect>(thumb, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {20.0F, 10.0F}));
        setParent(level.world(), thumb, track);
        level.add<UiScrollBar>(track, UiScrollBar{.scroll = list, .thumb = thumb});
        layout();
        frame(); // the thumb takes its place
        layout();
    }

    UiScroll& scroll() { return level.world().get<UiScroll>(list); }
    Rect thumbRect() { return level.world().get<UiResolved>(thumb).rect; }
    void press() {
        screen().mousePressed = true;
        screen().mouseDown = true;
        frame();
        screen().mouseDown = true;
    }
    void release() {
        screen().mouseDown = false;
        screen().mouseReleased = true;
        frame();
        layout();
    }

    ecs::Entity list{};
    ecs::Entity track{};
    ecs::Entity thumb{};
};

} // namespace

TEST_CASE("UI scroll bars: the thumb shows how much of the content the view shows and where it is",
          "[scene][ui][scroll]") {
    BarFixture fixture;
    // The view shows 200 of 300: a thumb of two thirds of the 200-unit track, at the top.
    CHECK(fixture.thumbRect().size.y == Approx(200.0F * 200.0F / 300.0F));
    CHECK(fixture.thumbRect().position.y + fixture.thumbRect().size.y ==
          Approx(200.0F)); // top edge of the track
    CHECK(fixture.thumbRect().size.x == Approx(20.0F));

    fixture.scroll().offset.y = 100.0F; // the end
    fixture.frame();
    fixture.layout();
    CHECK(fixture.thumbRect().position.y == Approx(0.0F));
    fixture.scroll().offset.y = 50.0F; // half way: the thumb is half way along the room it has
    fixture.frame();
    fixture.layout();
    const f32 room = 200.0F - fixture.thumbRect().size.y;
    CHECK(fixture.thumbRect().position.y == Approx(room * 0.5F));
}

TEST_CASE(
    "UI scroll bars: dragging the thumb scrolls, and a press elsewhere on the track takes hold of its middle",
    "[scene][ui][scroll]") {
    BarFixture fixture;
    const f32 length = 200.0F * 200.0F / 300.0F; // about 133
    const f32 room = 200.0F - length;
    fixture.mouse({510.0F, 190.0F}); // on the thumb, 10 units from its top edge
    fixture.frame();
    fixture.press();
    CHECK(fixture.scroll().offset.y == Approx(0.0F));
    fixture.mouse({510.0F, 190.0F - (room * 0.5F)}); // half the room down
    fixture.frame();
    CHECK(fixture.scroll().offset.y == Approx(50.0F).margin(0.01F));
    fixture.mouse({510.0F, -500.0F}); // far past the end, off the track: clamped
    fixture.frame();
    CHECK(fixture.scroll().offset.y == Approx(100.0F));
    fixture.release();
    fixture.mouse({510.0F, 190.0F});
    fixture.frame(); // not dragging any more
    CHECK(fixture.scroll().offset.y == Approx(100.0F));

    // A press on the track away from the thumb takes hold of its middle: with the thumb at the end, a press
    // near the top of the track brings it to the start, and one on the thumb keeps where it was held.
    fixture.scroll().offset.y = 100.0F;
    fixture.frame();
    fixture.layout();
    fixture.mouse({510.0F, 190.0F}); // 10 units from the top, above the thumb
    fixture.frame();
    fixture.press();
    CHECK(fixture.scroll().offset.y == Approx(0.0F));
    fixture.release();
}

TEST_CASE(
    "UI scroll bars: a horizontal bar follows the horizontal scroll, and one can hide when nothing scrolls",
    "[scene][ui][scroll]") {
    BarFixture fixture(false);
    // A horizontal scroll with content as wide as the view has nothing to scroll: the thumb fills the track.
    fixture.level.world().get<UiScrollBar>(fixture.track).vertical = false;
    fixture.frame();
    fixture.layout();
    CHECK(fixture.thumbRect().size.x == Approx(20.0F)); // the track is 20 wide
    CHECK(fixture.thumbRect().position.x == Approx(500.0F));

    fixture.level.world().get<UiScrollBar>(fixture.track).hideWhenFits = true;
    fixture.frame();
    CHECK_FALSE(fixture.level.world().get<UiRect>(fixture.track).visible);
}

namespace {

// A list 120 tall at (100, 100) whose content the mouse drags, with six buttons of 40: three show at a time.
struct DragList {
    explicit DragList(Fixture& fixture) {
        list = fixture.level.spawn();
        fixture.level.add<UiRect>(list, UiRect::anchored({0.0F, 0.0F}, {100.0F, 100.0F}, {200.0F, 120.0F}));
        fixture.level.add<UiContainer>(list, UiContainer{.kind = UiLayoutKind::Vertical});
        fixture.level.add<UiScroll>(list, UiScroll{.dragContent = true});
        for (ecs::Entity& item : items) {
            item = fixture.level.spawn();
            fixture.level.add<UiRect>(item, UiRect{.size = {0.0F, 40.0F}});
            fixture.level.add<UiButton>(item);
            setParent(fixture.level.world(), item, list);
        }
    }

    ecs::Entity list;
    std::array<ecs::Entity, 6> items{};
};

} // namespace

TEST_CASE("UI widgets: the mouse drags a list's content, and a drag clicks nothing", "[scene][ui][scroll]") {
    Fixture fixture;
    const DragList drag{fixture};
    fixture.layout();
    const UiScroll& scroll = fixture.level.world().get<UiScroll>(drag.list);

    // A move shorter than the threshold is still a click.
    press(fixture, {150.0F, 200.0F});
    moveTo(fixture, {150.0F, 205.0F});
    release(fixture);
    fixture.layout();
    CHECK(fixture.clicks == std::vector<ecs::Entity>{drag.items[0]});
    CHECK(scroll.offset.y == 0.0F);

    // Up by 50 moves the content up by 50; the button pressed is not pressed any more, nor hovered.
    press(fixture, {150.0F, 200.0F});
    moveTo(fixture, {150.0F, 250.0F});
    CHECK(scroll.offset.y == Approx(50.0F));
    CHECK(fixture.level.world().resource<UiScrollDrag>().dragging);
    CHECK(fixture.level.world().resource<UiPointer>().overUi);
    moveTo(fixture, {150.0F, 210.0F});
    CHECK(scroll.offset.y == Approx(10.0F));
    for (const ecs::Entity item : drag.items) {
        CHECK(fixture.stateOf(item) != UiButtonState::Hovered);
        CHECK(fixture.stateOf(item) != UiButtonState::Pressed);
    }
    moveTo(fixture, {150.0F, 500.0F});
    CHECK(scroll.offset.y == Approx(120.0F)); // no further than the end
    // Sideways does not move a list that only scrolls up and down.
    moveTo(fixture, {400.0F, 500.0F});
    CHECK(scroll.offset == Vec2{0.0F, 120.0F});
    release(fixture);
    fixture.layout();
    CHECK(fixture.clicks.size() == 1);
    CHECK_FALSE(fixture.level.world().resource<UiScrollDrag>().dragging);

    // Down from the end brings the start back into view.
    press(fixture, {150.0F, 110.0F});
    moveTo(fixture, {150.0F, 60.0F});
    CHECK(scroll.offset.y == Approx(70.0F));
    release(fixture);
    fixture.layout();
    CHECK(fixture.clicks.size() == 1);

    SECTION("a list without dragContent is not dragged") {
        fixture.level.world().get<UiScroll>(drag.list).dragContent = false;
        press(fixture, {150.0F, 200.0F});
        moveTo(fixture, {150.0F, 120.0F});
        CHECK(scroll.offset.y == Approx(70.0F));
        release(fixture);
        fixture.layout();
    }
}

TEST_CASE("UI widgets: a slider or a draggable in a dragged list moves itself, not the content",
          "[scene][ui][scroll]") {
    Fixture fixture;
    const DragList drag{fixture};
    fixture.level.add<UiSlider>(drag.items[1]);
    fixture.level.add<UiDraggable>(drag.items[2]);
    fixture.layout();
    const UiScroll& scroll = fixture.level.world().get<UiScroll>(drag.list);

    press(fixture, {120.0F, 160.0F}); // the slider
    moveTo(fixture, {280.0F, 200.0F});
    CHECK(scroll.offset.y == 0.0F);
    CHECK(fixture.level.world().get<UiSlider>(drag.items[1]).value == Approx(0.9F));
    release(fixture);
    fixture.layout();

    press(fixture, {150.0F, 120.0F}); // the draggable
    moveTo(fixture, {150.0F, 170.0F});
    CHECK(scroll.offset.y == 0.0F);
    CHECK(fixture.level.world().resource<UiDragState>().source == drag.items[2]);
    release(fixture);
    fixture.layout();
}

namespace {

// A number field at (100, 100), 120 by 30, in a tool's window: the focus moves on presses only.
struct NumberFixture : Fixture {
    NumberFixture() {
        level.world().resource<UiSettings>().focusOnPress = true;
        field = button({100.0F, 100.0F}, {120.0F, 30.0F});
        level.add<UiTextInput>(field);
        level.add<Text>(field);
        level.add<UiNumberField>(field,
                                 UiNumberField{.value = 1.5F, .step = 0.5F, .min = -10.0F, .max = 10.0F});
        layout();
        frame();
    }

    UiNumberField& number() { return level.world().get<UiNumberField>(field); }
    UiTextInput& input() { return level.world().get<UiTextInput>(field); }
    void press() {
        screen().mousePressed = true;
        screen().mouseDown = true;
        frame();
    }
    void release() {
        screen().mouseDown = false;
        screen().mouseReleased = true;
        frame();
    }
    void type(std::string text) {
        screen().edit.typed = std::move(text);
        frame();
        screen().edit.typed.clear();
    }

    ecs::Entity field{};
};

} // namespace

TEST_CASE("UI number fields: the text shows the value, and a drag sideways changes it by steps",
          "[scene][ui][number_field]") {
    NumberFixture fixture;
    CHECK(fixture.input().text == "1.50");
    CHECK(fixture.level.world().get<Text>(fixture.field).text == "1.50");

    fixture.mouse({150.0F, 110.0F});
    fixture.frame();
    fixture.press();
    fixture.mouse({152.0F, 110.0F}); // within the threshold: still a press
    fixture.frame();
    CHECK_FALSE(fixture.number().dragging);
    fixture.mouse({180.0F, 110.0F}); // 30 units at 0.1 a unit: +3
    fixture.frame();
    CHECK(fixture.number().dragging);
    CHECK(fixture.number().value == Approx(4.5F));
    fixture.mouse({163.0F, 110.0F}); // 13 units: +1.3, rounded to the step of 0.5
    fixture.frame();
    CHECK(fixture.number().value == Approx(3.0F));
    fixture.mouse({1000.0F, 110.0F}); // far: the largest value
    fixture.frame();
    CHECK(fixture.number().value == Approx(10.0F));
    CHECK(fixture.input().text == "10.00");
    fixture.release();
    // The drag leaves no field to type in, and every change was sent.
    CHECK(fixture.focused().isNull());
    CHECK_FALSE(fixture.number().editing);
    CHECK(fixture.values == std::vector<f32>{4.5F, 3.0F, 10.0F});
}

TEST_CASE("UI number fields: a value that rounds to zero shows no minus", "[scene][ui][number_field]") {
    NumberFixture fixture;
    fixture.number().value = -0.001F; // a turn of -0.06 degrees, shown with two decimals
    fixture.frame();
    CHECK(fixture.input().text == "0.00");
    fixture.number().value = -0.25F;
    fixture.frame();
    CHECK(fixture.input().text == "-0.25");
}

TEST_CASE("UI number fields: a click types a new number, taken on Enter or when the focus leaves",
          "[scene][ui][number_field]") {
    NumberFixture fixture;
    fixture.mouse({150.0F, 110.0F});
    fixture.frame();
    fixture.press();
    fixture.release();
    REQUIRE(fixture.focused() == fixture.field);
    CHECK(fixture.number().editing);
    CHECK(fixture.input().anchor == 0); // the text selected, so typing replaces it
    CHECK(fixture.input().cursor == fixture.input().text.size());

    fixture.type("-2.3");
    CHECK(fixture.input().text == "-2.3");
    CHECK(fixture.number().value == Approx(1.5F)); // not taken yet
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(fixture.number().value == Approx(-2.5F)); // rounded to the step
    CHECK(fixture.input().text == "-2.50");
    CHECK(fixture.focused().isNull());

    // A press elsewhere takes the focus away, and the typed number with it.
    fixture.mouse({150.0F, 110.0F});
    fixture.frame();
    fixture.press();
    fixture.release();
    fixture.type("7");
    fixture.mouse({600.0F, 600.0F});
    fixture.frame();
    fixture.press();
    CHECK(fixture.number().value == Approx(7.0F));
    CHECK(fixture.values == std::vector<f32>{-2.5F, 7.0F});
}

TEST_CASE("UI number fields: Escape and text that is not a number keep the value",
          "[scene][ui][number_field]") {
    NumberFixture fixture;
    fixture.mouse({150.0F, 110.0F});
    fixture.frame();
    fixture.press();
    fixture.release();
    fixture.type("8");
    fixture.screen().cancel = true;
    fixture.frame();
    fixture.screen().cancel = false;
    CHECK(fixture.number().value == Approx(1.5F));
    CHECK(fixture.input().text == "1.50");
    CHECK(fixture.focused().isNull());

    fixture.press();
    fixture.release();
    for (const char* text : {"abc", "", "1.5x", "inf"}) {
        fixture.input().text = text;
        fixture.screen().confirm = true;
        fixture.frame();
        CHECK(fixture.number().value == Approx(1.5F));
        fixture.press();
        fixture.release();
    }
    fixture.input().text = " +4 ";
    fixture.screen().confirm = true;
    fixture.frame();
    CHECK(fixture.number().value == Approx(4.0F));
}

TEST_CASE("UI settings: with focusOnPress the mouse moves the focus only when it presses",
          "[scene][ui][number_field]") {
    Fixture fixture;
    const ecs::Entity first = fixture.button({100.0F, 100.0F});
    const ecs::Entity second = fixture.button({300.0F, 100.0F});
    fixture.layout();
    fixture.mouse({120.0F, 110.0F});
    fixture.frame();
    CHECK(fixture.focused() == first); // a game's menu: entering a button focuses it

    fixture.level.world().resource<UiSettings>().focusOnPress = true;
    fixture.mouse({320.0F, 110.0F});
    fixture.frame();
    CHECK(fixture.focused() == first); // only hovered
    CHECK(fixture.stateOf(second) == UiButtonState::Hovered);
    fixture.screen().mousePressed = true;
    fixture.screen().mouseDown = true;
    fixture.frame();
    CHECK(fixture.focused() == second);
    fixture.screen().mouseDown = false;
    fixture.mouse({700.0F, 600.0F});
    fixture.screen().mousePressed = true;
    fixture.frame();
    CHECK(fixture.focused().isNull()); // a press on nothing takes it away
}

namespace {

// A row 600 wide at the origin, 10 units of padding left and right and 4 of spacing, split by a bar 8 wide
// between a left pane and a right one: 600 - 20 - 8 - 8 = 564 units of room for the panes.
struct SplitFixture : Fixture {
    explicit SplitFixture(UiLayoutKind kind = UiLayoutKind::Horizontal) {
        const bool horizontal = kind == UiLayoutKind::Horizontal;
        row = level.spawn();
        level.add<UiRect>(row, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {600.0F, 600.0F}));
        level.add<UiContainer>(row, UiContainer{.kind = kind,
                                                .spacing = 4.0F,
                                                .padding = horizontal ? Vec4{10.0F, 0.0F, 10.0F, 0.0F}
                                                                      : Vec4{0.0F, 10.0F, 0.0F, 10.0F}});
        left = pane(100.0F);
        bar = level.spawn();
        level.add<UiRect>(bar, UiRect{.size = horizontal ? Vec2{8.0F, 0.0F} : Vec2{0.0F, 8.0F}});
        level.add<UiButton>(bar);
        setParent(level.world(), bar, row);
        right = pane(100.0F);
        level.add<UiSplitter>(bar, UiSplitter{.first = left, .second = right, .fraction = 0.25F});
        layout();
        frame(); // the panes take their sizes from the fraction
        layout();
    }

    ecs::Entity pane(f32 size) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, UiRect{.size = {size, size}});
        setParent(level.world(), entity, row);
        return entity;
    }

    UiSplitter& splitter() { return level.world().get<UiSplitter>(bar); }
    Rect rectOf(ecs::Entity entity) { return level.world().get<UiResolved>(entity).rect; }
    void press() {
        screen().mousePressed = true;
        screen().mouseDown = true;
        frame();
    }
    void release() {
        screen().mouseDown = false;
        screen().mouseReleased = true;
        frame();
    }

    ecs::Entity row{};
    ecs::Entity left{};
    ecs::Entity bar{};
    ecs::Entity right{};
};

} // namespace

TEST_CASE("UI splitters: the panes share the room by the fraction, and keep it when it grows",
          "[scene][ui][splitter]") {
    SplitFixture fixture;
    CHECK(fixture.rectOf(fixture.left).size.x == Approx(564.0F * 0.25F));
    CHECK(fixture.rectOf(fixture.right).size.x == Approx(564.0F * 0.75F));
    CHECK(fixture.rectOf(fixture.bar).position.x == Approx(10.0F + 141.0F + 4.0F));

    // The container grows: the bar stays at a quarter of the room.
    fixture.level.world().get<UiRect>(fixture.row).size.x = 1000.0F;
    fixture.layout();
    fixture.frame();
    fixture.layout();
    CHECK(fixture.rectOf(fixture.left).size.x == Approx(964.0F * 0.25F));
    CHECK(fixture.rectOf(fixture.right).size.x == Approx(964.0F * 0.75F));
}

TEST_CASE("UI splitters: dragging the bar moves it, within the smallest sizes of the panes",
          "[scene][ui][splitter]") {
    SplitFixture fixture;
    UiSplitter& splitter = fixture.splitter();
    splitter.minFirst = 50.0F;
    splitter.minSecond = 100.0F;
    const f32 barX = fixture.rectOf(fixture.bar).position.x;
    fixture.mouse({barX + 2.0F, 300.0F}); // on the bar, 2 units from its left edge
    fixture.frame();
    fixture.press();
    CHECK(splitter.dragging);
    fixture.mouse({barX + 2.0F + 141.0F, 300.0F}); // a quarter of the room to the right: half and half
    fixture.frame();
    fixture.layout();
    CHECK(splitter.fraction == Approx(0.5F));
    CHECK(fixture.rectOf(fixture.left).size.x == Approx(282.0F));
    CHECK(fixture.rectOf(fixture.bar).position.x == Approx(barX + 141.0F));

    fixture.mouse({590.0F, 300.0F}); // too far: the right pane keeps 100
    fixture.frame();
    fixture.layout();
    CHECK(fixture.rectOf(fixture.right).size.x == Approx(100.0F));
    fixture.mouse({0.0F, 300.0F}); // too far the other way: the left pane keeps 50
    fixture.frame();
    fixture.layout();
    CHECK(fixture.rectOf(fixture.left).size.x == Approx(50.0F));

    fixture.release();
    CHECK_FALSE(splitter.dragging);
    fixture.mouse({300.0F, 300.0F});
    fixture.frame(); // the mouse moves on without the bar
    fixture.layout();
    CHECK(fixture.rectOf(fixture.left).size.x == Approx(50.0F));
}

TEST_CASE("UI splitters: a column splits its height, the first pane on top", "[scene][ui][splitter]") {
    SplitFixture fixture(UiLayoutKind::Vertical);
    CHECK(fixture.rectOf(fixture.left).size.y == Approx(564.0F * 0.25F));
    // The first pane is the top one: its top is the container's, inside the padding.
    const Rect top = fixture.rectOf(fixture.left);
    CHECK(top.position.y + top.size.y == Approx(590.0F));
    const f32 barTop = fixture.rectOf(fixture.bar).position.y + 8.0F;
    fixture.mouse({300.0F, barTop - 1.0F});
    fixture.frame();
    fixture.press();
    fixture.mouse({300.0F, barTop - 1.0F - 141.0F}); // down a quarter of the room
    fixture.frame();
    fixture.layout();
    CHECK(fixture.splitter().fraction == Approx(0.5F));
    fixture.release();
}

namespace {

// A tree 300 by 400 at the origin, rows 20 high: Room (Door (Handle), Crate), then Lamp.
struct TreeFixture : Fixture {
    TreeFixture() {
        tree = level.spawn();
        level.add<UiRect>(tree, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {300.0F, 400.0F}));
        level.add<UiContainer>(tree, UiContainer{.kind = UiLayoutKind::Vertical});
        level.add<UiTree>(tree, UiTree{.indent = 10.0F});
        level.add<UiDropTarget>(tree, UiDropTarget{.accepts = kUiTreeRowKind});
        row(1, 0);
        row(2, 1);
        row(3, 2);
        row(4, 1);
        row(5, 0);
        level.world().view<UiTreeRow>().each([&](ecs::Entity, UiTreeRow&) {});
        settle();
    }

    void row(u64 id, u64 parent) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, UiRect{.size = {0.0F, 20.0F}});
        level.add<UiButton>(entity);
        level.add<UiToggle>(entity);
        level.add<UiContainer>(entity, UiContainer{.kind = UiLayoutKind::Horizontal});
        level.add<UiTreeRow>(entity, UiTreeRow{.tree = tree, .id = id, .parent = parent});
        level.add<UiDraggable>(entity, UiDraggable{.kinds = kUiTreeRowKind});
        level.add<UiDropTarget>(entity, UiDropTarget{.accepts = kUiTreeRowKind});
        setParent(level.world(), entity, tree);
        const ecs::Entity arrow = level.spawn();
        level.add<UiRect>(arrow, UiRect{.size = {16.0F, 20.0F}});
        level.add<UiButton>(arrow);
        level.add<UiToggle>(arrow);
        level.add<UiTreeArrow>(arrow, UiTreeArrow{.row = entity});
        setParent(level.world(), arrow, entity);
        rows.emplace_back(id, entity);
        arrows.emplace_back(id, arrow);
    }

    // A frame, and the tree's events of it.
    void step() {
        frame();
        level.world().resource<ecs::Events<UiTreeDropped>>().read(
            droppedCursor, [this](const UiTreeDropped& event) { dropped.push_back(event); });
        level.world().resource<ecs::Events<UiTreeSelected>>().read(
            selectedCursor, [this](const UiTreeSelected&) { ++selections; });
    }
    void settle() {
        for (int round = 0; round < 2; ++round) {
            step();
            layout();
        }
    }
    ecs::Entity rowOf(u64 id) {
        return std::ranges::find(rows, id, &std::pair<u64, ecs::Entity>::first)->second;
    }
    ecs::Entity arrowOf(u64 id) {
        return std::ranges::find(arrows, id, &std::pair<u64, ecs::Entity>::first)->second;
    }
    Rect rectOf(ecs::Entity entity) { return level.world().get<UiResolved>(entity).rect; }
    bool shown(u64 id) { return level.world().get<UiResolved>(rowOf(id)).visible; }
    UiTree& state() { return level.world().get<UiTree>(tree); }
    // Clicks the middle of `entity`, with the keys of `control` and `shift` held.
    void click(ecs::Entity entity, bool control = false, bool shift = false) {
        const Rect rect = rectOf(entity);
        mouse(rect.position + (rect.size * 0.5F));
        step();
        screen().control = control;
        screen().shift = shift;
        screen().mousePressed = true;
        screen().mouseDown = true;
        step();
        screen().mouseDown = false;
        screen().mouseReleased = true;
        step();
        screen().control = screen().shift = false;
        settle();
    }
    // Drags row `id` and lets go at `to`.
    void drag(u64 id, Vec2 to) {
        const Rect rect = rectOf(rowOf(id));
        const Vec2 from = rect.position + Vec2{200.0F, 10.0F};
        mouse(from);
        step();
        screen().mousePressed = true;
        screen().mouseDown = true;
        step();
        mouse(from + Vec2{0.0F, -8.0F});
        step();
        mouse(to);
        step();
        screen().mouseDown = false;
        screen().mouseReleased = true;
        step();
        settle();
    }

    ecs::Entity tree{};
    std::vector<std::pair<u64, ecs::Entity>> rows;
    std::vector<std::pair<u64, ecs::Entity>> arrows;
    ecs::EventCursor droppedCursor;
    ecs::EventCursor selectedCursor;
    std::vector<UiTreeDropped> dropped;
    int selections = 0;
};

} // namespace

TEST_CASE("UI trees: rows are indented by depth, and arrows show on rows with children",
          "[scene][ui][tree]") {
    TreeFixture fixture;
    CHECK(fixture.level.world().get<UiTreeRow>(fixture.rowOf(3)).depth == 2);
    CHECK(fixture.level.world().get<UiContainer>(fixture.rowOf(3)).padding.x == Approx(20.0F));
    CHECK(fixture.level.world().get<UiContainer>(fixture.rowOf(5)).padding.x == Approx(0.0F));
    CHECK(fixture.rectOf(fixture.arrowOf(2)).position.x == Approx(10.0F)); // the arrow of Door, indented
    CHECK(fixture.level.world().get<UiTreeRow>(fixture.rowOf(1)).hasChildren);
    CHECK_FALSE(fixture.level.world().get<UiTreeRow>(fixture.rowOf(4)).hasChildren);
    CHECK(fixture.level.world().get<UiResolved>(fixture.arrowOf(1)).visible);
    CHECK_FALSE(fixture.level.world().get<UiResolved>(fixture.arrowOf(3)).visible);
    // Top to bottom in the order of the rows.
    CHECK(fixture.rectOf(fixture.rowOf(1)).position.y == Approx(380.0F));
    CHECK(fixture.rectOf(fixture.rowOf(5)).position.y == Approx(300.0F));
}

TEST_CASE("UI widgets: what a game changes in Update shows in that frame, before the layout",
          "[scene][ui][tree]") {
    TreeFixture fixture;
    ecs::World& world = fixture.level.world();
    // A row made in Update under a row with no children, the selection set, a toggle turned on and a number
    // set: one PostUpdate shows them all as the next PreUpdate would.
    fixture.row(6, 4);
    fixture.state().selected.assign(1, 6);
    const ecs::Entity box = fixture.button({600.0F, 600.0F});
    fixture.level.add<UiToggle>(box, UiToggle{.on = true,
                                              .onColor = Color{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F},
                                              .onReplaces = true});
    fixture.level.add<SpriteRenderer>(box);
    const ecs::Entity mark = fixture.level.spawn();
    fixture.level.add<UiRect>(mark, UiRect{.visible = false});
    fixture.level.add<UiToggleMark>(mark, UiToggleMark{.toggle = box});
    const ecs::Entity field = fixture.level.spawn();
    fixture.level.add<UiRect>(field, UiRect::anchored({0.0F, 0.0F}, {600.0F, 500.0F}, {80.0F, 20.0F}));
    fixture.level.add<UiButton>(field);
    fixture.level.add<UiTextInput>(field);
    fixture.level.add<Text>(field);
    fixture.level.add<UiNumberField>(field, UiNumberField{.value = 2.5F, .decimals = 1});
    // A dropdown with another option chosen, and a button greyed out.
    const ecs::Entity dropdown = fixture.button({600.0F, 400.0F});
    fixture.level.add<UiDropdown>(dropdown, UiDropdown{.selected = 1});
    fixture.level.add<Text>(dropdown, Text{.text = "First"});
    for (const auto& [index, words] : {std::pair{0U, "First"}, std::pair{1U, "Second"}}) {
        const ecs::Entity option = fixture.level.spawn();
        fixture.level.add<UiRect>(option, UiRect{.visible = false});
        fixture.level.add<Text>(option, Text{.text = words});
        fixture.level.add<UiDropdownOption>(option, UiDropdownOption{.dropdown = dropdown, .index = index});
    }
    const ecs::Entity greyed = fixture.button({600.0F, 300.0F});
    fixture.level.add<SpriteRenderer>(greyed);
    fixture.level.run(ecs::Phase::PreUpdate);
    world.get<UiButton>(greyed).disabled = true;
    fixture.level.run(ecs::Phase::PostUpdate);

    const ecs::Entity row = fixture.rowOf(6);
    CHECK(world.get<UiContainer>(row).padding.x == Approx(20.0F));
    CHECK(world.get<UiToggle>(row).on);
    CHECK_FALSE(world.get<UiRect>(fixture.arrowOf(6)).visible);
    CHECK(world.get<UiRect>(fixture.arrowOf(4)).visible); // row 4 has a child now
    CHECK(world.get<UiResolved>(row).rect.position.y <
          world.get<UiResolved>(fixture.rowOf(4)).rect.position.y);
    CHECK(world.get<SpriteRenderer>(box).tint.g == Approx(0.0F));
    CHECK(world.get<UiRect>(mark).visible);
    CHECK(world.get<Text>(field).text == "2.5");
    CHECK(world.get<Text>(dropdown).text == "Second");
    CHECK(world.get<UiButton>(greyed).state == UiButtonState::Disabled);
    CHECK(world.get<SpriteRenderer>(greyed).tint == uiButtonTint(world.get<UiButton>(greyed), nullptr));
}

TEST_CASE("UI trees: an arrow closes a row, hiding everything under it, and opens it again",
          "[scene][ui][tree]") {
    TreeFixture fixture;
    fixture.click(fixture.arrowOf(1));
    CHECK_FALSE(fixture.level.world().get<UiTreeRow>(fixture.rowOf(1)).expanded);
    CHECK_FALSE(fixture.level.world().get<UiToggle>(fixture.arrowOf(1)).on);
    for (const u64 id : {2U, 3U, 4U}) {
        CHECK_FALSE(fixture.shown(id));
    }
    CHECK(fixture.shown(5));
    CHECK(fixture.rectOf(fixture.rowOf(5)).position.y == Approx(360.0F)); // right under Room now
    CHECK(fixture.state().selected.empty());                              // the arrow does not select its row
    fixture.click(fixture.arrowOf(1));
    for (const u64 id : {2U, 3U, 4U}) {
        CHECK(fixture.shown(id));
    }
    // A closed row inside an open one keeps its own children hidden.
    fixture.click(fixture.arrowOf(2));
    CHECK_FALSE(fixture.shown(3));
    CHECK(fixture.shown(4));
}

TEST_CASE("UI trees: a click selects one row, Control adds and takes out, Shift selects a run",
          "[scene][ui][tree]") {
    TreeFixture fixture;
    fixture.click(fixture.rowOf(2));
    CHECK(fixture.state().selected == std::vector<u64>{2});
    CHECK(fixture.level.world().get<UiToggle>(fixture.rowOf(2)).on);
    CHECK(fixture.selections == 1);
    fixture.click(fixture.rowOf(5), true);
    CHECK(fixture.state().selected == std::vector<u64>{2, 5});
    fixture.click(fixture.rowOf(2), true);
    CHECK(fixture.state().selected == std::vector<u64>{5});
    CHECK_FALSE(fixture.level.world().get<UiToggle>(fixture.rowOf(2)).on);
    // From the last one clicked (Door, by Control) to Lamp, the hidden Handle left out.
    fixture.click(fixture.arrowOf(2));
    fixture.click(fixture.rowOf(5), false, true);
    CHECK(fixture.state().selected == std::vector<u64>{2, 4, 5});
    fixture.click(fixture.rowOf(4));
    CHECK(fixture.state().selected == std::vector<u64>{4});
    // A tree of single selection ignores the keys.
    fixture.state().multiple = false;
    fixture.click(fixture.rowOf(1), true);
    CHECK(fixture.state().selected == std::vector<u64>{1});
    // An item whose row goes is no longer selected.
    fixture.level.world().destroy(fixture.rowOf(1));
    fixture.settle();
    CHECK(fixture.state().selected.empty());
}

TEST_CASE("UI trees: a steady frame of a tree, and of a scene without one, allocates nothing",
          "[scene][ui][tree][allocation]") {
    TreeFixture fixture;
    fixture.click(fixture.rowOf(2)); // the lists have held the rows once
    const test::AllocationCounter counter;
    fixture.level.run(ecs::Phase::PreUpdate);
    CHECK(counter.count() == 0);

    Scene empty{"empty"};
    empty.run(ecs::Phase::PreUpdate);
    const test::AllocationCounter quiet;
    empty.run(ecs::Phase::PreUpdate);
    CHECK(quiet.count() == 0);
}

TEST_CASE("UI trees: a row dropped on another goes before, into or after it by where it lands",
          "[scene][ui][tree]") {
    TreeFixture fixture;
    const Rect lamp = fixture.rectOf(fixture.rowOf(5));
    fixture.drag(4, lamp.position + Vec2{100.0F, 10.0F}); // the middle
    REQUIRE(fixture.dropped.size() == 1);
    CHECK(fixture.dropped[0].item == 4);
    CHECK(fixture.dropped[0].target == 5);
    CHECK(fixture.dropped[0].place == UiTreePlace::Into);
    fixture.drag(4, lamp.position + Vec2{100.0F, 18.0F}); // its top quarter
    CHECK(fixture.dropped.back().place == UiTreePlace::Before);
    fixture.drag(4, lamp.position + Vec2{100.0F, 2.0F}); // its bottom quarter
    CHECK(fixture.dropped.back().place == UiTreePlace::After);
    fixture.drag(3, {150.0F, 100.0F}); // the empty part of the tree: to the top, last
    CHECK(fixture.dropped.back().item == 3);
    CHECK(fixture.dropped.back().target == 0);
    // The tree itself changes nothing: the program moves the items and the rows.
    CHECK(fixture.level.world().get<UiTreeRow>(fixture.rowOf(4)).parent == 1);
}

namespace {

// A menu bar along the top, File (New, Open, Save disabled) and Edit (Undo, Redo), and a panel whose right
// press opens a context menu (Rename, Delete), with a row inside it and a button outside it all.
struct MenuFixture : Fixture {
    MenuFixture() {
        bar = level.spawn();
        file = title({0.0F, 680.0F});
        edit = title({100.0F, 680.0F});
        fileList = list(file, {0.0F, 560.0F}, {{1, false}, {2, false}, {3, true}});
        editList = list(edit, {100.0F, 600.0F}, {{10, false}, {11, false}});
        context = level.spawn();
        level.add<UiMenu>(context);
        contextList = list(context, {0.0F, 0.0F}, {{20, false}, {21, false}});
        panel = level.spawn();
        UiRect panelRect = UiRect::anchored({0.0F, 0.0F}, {400.0F, 100.0F}, {200.0F, 200.0F});
        panelRect.blocksInput = true;
        level.add<UiRect>(panel, panelRect);
        level.add<UiContextMenu>(panel, UiContextMenu{.menu = context});
        row = level.spawn();
        UiRect rowRect = UiRect::anchored({0.0F, 0.0F}, {10.0F, 10.0F}, {100.0F, 30.0F});
        rowRect.blocksInput = true;
        level.add<UiRect>(row, rowRect);
        level.add<UiButton>(row);
        setParent(level.world(), row, panel);
        outside = button({900.0F, 100.0F});
        layout();
        step();
    }

    ecs::Entity title(Vec2 at) {
        const ecs::Entity entity = button(at);
        level.add<UiMenu>(entity, UiMenu{.bar = bar});
        level.add<UiToggle>(entity);
        return entity;
    }
    // A list of `menu` at `at`, its items 160 by 40 from the top, of commands `commands` (and whether each is
    // disabled).
    ecs::Entity list(ecs::Entity menu, Vec2 at, std::initializer_list<std::pair<u32, bool>> commands) {
        const ecs::Entity entity = level.spawn();
        UiRect rect = UiRect::anchored({0.0F, 0.0F}, at, {160.0F, 40.0F * static_cast<f32>(commands.size())});
        rect.layer = 1;
        level.add<UiRect>(entity, rect);
        level.add<UiContainer>(entity, UiContainer{.kind = UiLayoutKind::Vertical});
        level.add<UiMenuList>(entity, UiMenuList{.menu = menu});
        for (const auto& [command, disabled] : commands) {
            const ecs::Entity item = level.spawn();
            level.add<UiRect>(item, UiRect{.size = {160.0F, 40.0F}});
            level.add<UiButton>(item, UiButton{.disabled = disabled});
            level.add<UiMenuItem>(item, UiMenuItem{.menu = menu, .command = command});
            setParent(level.world(), item, entity);
            items.emplace_back(command, item);
        }
        return entity;
    }

    // A frame and the menus' events of it; a frame's keys go up after it.
    void step() {
        frame();
        screen().cancel = screen().mouseSecondaryPressed = false;
        level.world().resource<ecs::Events<UiMenuChosen>>().read(
            chosenCursor, [this](const UiMenuChosen& event) { chosen.push_back(event); });
        layout();
    }
    void press(Vec2 at, bool secondary = false) {
        mouse(at);
        step();
        if (secondary) {
            screen().mouseSecondaryPressed = true;
            step();
            return;
        }
        screen().mousePressed = true;
        screen().mouseDown = true;
        step();
        screen().mouseDown = false;
        screen().mouseReleased = true;
        step();
    }
    Vec2 middle(ecs::Entity entity) {
        const Rect rect = level.world().get<UiResolved>(entity).rect;
        return rect.position + (rect.size * 0.5F);
    }
    ecs::Entity item(u32 command) {
        return std::ranges::find(items, command, &std::pair<u32, ecs::Entity>::first)->second;
    }
    bool open(ecs::Entity menu) { return level.world().get<UiMenu>(menu).open; }
    bool shows(ecs::Entity list) { return level.world().get<UiResolved>(list).visible; }

    ecs::Entity bar{};
    ecs::Entity file{};
    ecs::Entity edit{};
    ecs::Entity context{};
    ecs::Entity fileList{};
    ecs::Entity editList{};
    ecs::Entity contextList{};
    ecs::Entity panel{};
    ecs::Entity row{};
    ecs::Entity outside{};
    std::vector<std::pair<u32, ecs::Entity>> items;
    ecs::EventCursor chosenCursor;
    std::vector<UiMenuChosen> chosen;
};

} // namespace

TEST_CASE("UI menus: a title opens its list, an item is chosen and closes it, and a second click closes it",
          "[scene][ui][menu]") {
    MenuFixture fixture;
    CHECK_FALSE(fixture.shows(fixture.fileList));
    fixture.press(fixture.middle(fixture.file));
    CHECK(fixture.open(fixture.file));
    CHECK(fixture.shows(fixture.fileList));
    CHECK(fixture.level.world().get<UiToggle>(fixture.file).on);
    CHECK(fixture.focused() == fixture.item(1));
    fixture.press(fixture.middle(fixture.item(2)));
    REQUIRE(fixture.chosen.size() == 1);
    CHECK(fixture.chosen[0].menu == fixture.file);
    CHECK(fixture.chosen[0].command == 2);
    CHECK(fixture.chosen[0].source.isNull());
    CHECK_FALSE(fixture.open(fixture.file));
    CHECK_FALSE(fixture.shows(fixture.fileList));
    CHECK_FALSE(fixture.level.world().get<UiToggle>(fixture.file).on);
    CHECK(fixture.focused() == fixture.file);
    // A disabled item is not chosen, and the menu stays open.
    fixture.press(fixture.middle(fixture.file));
    fixture.press(fixture.middle(fixture.item(3)));
    CHECK(fixture.chosen.size() == 1);
    CHECK(fixture.open(fixture.file));
    // The title again closes it, choosing nothing.
    fixture.press(fixture.middle(fixture.file));
    CHECK_FALSE(fixture.open(fixture.file));
    CHECK(fixture.chosen.size() == 1);
}

TEST_CASE("UI menus: cancel and a press outside close a menu, and the buttons under its list stay untouched",
          "[scene][ui][menu]") {
    MenuFixture fixture;
    fixture.press(fixture.middle(fixture.file));
    fixture.screen().cancel = true;
    fixture.step();
    CHECK_FALSE(fixture.open(fixture.file));
    CHECK(fixture.focused() == fixture.file);
    fixture.press(fixture.middle(fixture.file));
    fixture.press(fixture.middle(fixture.outside));
    CHECK_FALSE(fixture.open(fixture.file));
    CHECK(fixture.chosen.empty());
    // While a list is open, the keyboard moves the focus only among its items.
    fixture.press(fixture.middle(fixture.file));
    fixture.mouse({1200.0F, 20.0F});
    fixture.step();
    for (int move = 0; move < 4; ++move) {
        fixture.screen().navDown = true;
        fixture.step();
        CHECK((fixture.focused() == fixture.item(1) || fixture.focused() == fixture.item(2)));
    }
    fixture.screen().confirm = true;
    fixture.step();
    fixture.step();
    REQUIRE(fixture.chosen.size() == 1);
    CHECK((fixture.chosen[0].command == 1 || fixture.chosen[0].command == 2));
}

TEST_CASE("UI menus: on a bar, the mouse on another title and left and right move to the menu beside",
          "[scene][ui][menu]") {
    MenuFixture fixture;
    fixture.press(fixture.middle(fixture.file));
    fixture.mouse(fixture.middle(fixture.edit));
    fixture.step();
    CHECK(fixture.open(fixture.edit));
    CHECK_FALSE(fixture.open(fixture.file));
    CHECK(fixture.focused() == fixture.item(10));
    // The keys move on while the mouse rests on Edit, and wrap around.
    fixture.screen().navRight = true;
    fixture.step();
    CHECK(fixture.open(fixture.file));
    fixture.step();
    CHECK(fixture.open(fixture.file)); // a mouse that did not move opens nothing
    fixture.screen().navLeft = true;
    fixture.step();
    CHECK(fixture.open(fixture.edit));
    // A menu of its own does not take part, and with all closed the mouse opens nothing.
    fixture.screen().cancel = true;
    fixture.step();
    fixture.mouse(fixture.middle(fixture.file));
    fixture.step();
    CHECK_FALSE(fixture.open(fixture.file));
    CHECK_FALSE(fixture.open(fixture.context));
}

TEST_CASE("UI menus: a steady frame with a menu open, and with none, allocates nothing",
          "[scene][ui][menu][allocation]") {
    MenuFixture fixture;
    fixture.press(fixture.middle(fixture.file));
    REQUIRE(fixture.open(fixture.file));
    fixture.level.run(ecs::Phase::PreUpdate); // the lists have held the titles once
    const test::AllocationCounter open;
    fixture.level.run(ecs::Phase::PreUpdate);
    CHECK(open.count() == 0);
    fixture.press(fixture.middle(fixture.file));
    REQUIRE_FALSE(fixture.open(fixture.file));
    const test::AllocationCounter closed;
    fixture.level.run(ecs::Phase::PreUpdate);
    CHECK(closed.count() == 0);
}

TEST_CASE("UI menus: a right press opens a context menu at the mouse, from the rect that holds it",
          "[scene][ui][menu]") {
    MenuFixture fixture;
    fixture.press(fixture.middle(fixture.file));
    const Vec2 at = fixture.middle(fixture.row);
    fixture.press(at, true);
    CHECK_FALSE(fixture.open(fixture.file)); // it closes the other menus
    REQUIRE(fixture.open(fixture.context));
    CHECK(fixture.level.world().get<UiMenu>(fixture.context).source == fixture.panel);
    const Rect list = fixture.level.world().get<UiResolved>(fixture.contextList).rect;
    CHECK(list.position.x == Approx(at.x));
    CHECK(list.position.y + list.size.y == Approx(at.y));
    fixture.press(fixture.middle(fixture.item(21)));
    REQUIRE(fixture.chosen.size() == 1);
    CHECK(fixture.chosen[0].menu == fixture.context);
    CHECK(fixture.chosen[0].command == 21);
    CHECK(fixture.chosen[0].source == fixture.panel);
    CHECK_FALSE(fixture.open(fixture.context));
    // Near the bottom right corner it opens upward and leftward, inside the screen.
    fixture.level.world().get<UiRect>(fixture.panel).position = {1180.0F, 0.0F};
    fixture.layout();
    fixture.press({1270.0F, 10.0F}, true);
    REQUIRE(fixture.open(fixture.context));
    const Rect moved = fixture.level.world().get<UiResolved>(fixture.contextList).rect;
    CHECK(moved.position.x == Approx(1280.0F - 160.0F));
    CHECK(moved.position.y == Approx(10.0F));
    // A right press anywhere else closes it, and one where no rect has a context menu opens none.
    fixture.press({900.0F, 600.0F}, true);
    CHECK_FALSE(fixture.open(fixture.context));
    CHECK(fixture.chosen.size() == 1);
}
