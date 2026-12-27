// The editor's window (#1022), on the engine's own UI in a scene without a window or a GPU, used as a person
// uses it: the menus and toolbars that run actions, the shortcuts, the docked panels where the design has
// them, the questions about unsaved work, and the camera of the viewport.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/file_prompts.hpp>
#include <teserra/editor/panels/inspector.hpp>
#include <teserra/editor/panels/outliner.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/editor/play_session.hpp>
#include <teserra/editor/scene_files.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_dock.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::selected;
using teserra::editor::test::WindowFrames;

namespace {

std::string textOf(teserra::test::MemoryFileSystem& files, const std::string& path) {
    const Result<std::vector<std::byte>> bytes = files.readFile(path);
    REQUIRE(bytes.has_value());
    std::string text;
    for (const std::byte byte : *bytes) {
        text.push_back(static_cast<char>(byte));
    }
    return text;
}

// The index of the menu `title` in the window's menu bar.
usize menuIndex(EditorWindow& window, std::string_view title) {
    const auto found = std::ranges::find(window.menus(), title, &Menu::title);
    REQUIRE(found != window.menus().end());
    return static_cast<usize>(found - window.menus().begin());
}

// Whether `button` is greyed out.
bool disabled(WindowFrames& frames, ecs::Entity button) {
    return frames.scene.world().get<scene::UiButton>(button).disabled;
}

} // namespace

TEST_CASE("Actions: found by id, run only while enabled, with their shortcut's text", "[editor][window]") {
    Actions actions;
    int runs = 0;
    bool enabled = false;
    actions.add({.id = "test.run",
                 .label = "Run",
                 .shortcut = {.key = platform::Key::S, .ctrl = true, .shift = true},
                 .run = [&] { ++runs; },
                 .enabled = [&] { return enabled; }});
    REQUIRE(actions.find("test.run") != nullptr);
    CHECK(actions.find("test.none") == nullptr);
    CHECK_FALSE(actions.run("test.run"));
    enabled = true;
    CHECK(actions.run("test.run"));
    CHECK_FALSE(actions.run("test.none"));
    CHECK(runs == 1);
    CHECK(shortcutText(actions.find("test.run")->shortcut) == "Ctrl+Shift+S");
    CHECK(shortcutText({}).empty());
}

TEST_CASE("loadEditorTheme: the built-in theme reads, with a style for every class the window uses",
          "[editor][window][theme]") {
    const Result<scene::UiTheme> theme = scene::UiTheme::parse(editorThemeText());
    REQUIRE(theme.has_value());
    for (const std::string_view style : {styles::kWindow,
                                         styles::kMenuBar,
                                         styles::kMenuTitle,
                                         styles::kMenuList,
                                         styles::kMenuItem,
                                         styles::kToolbar,
                                         styles::kToolButton,
                                         styles::kStatusBar,
                                         styles::kPanel,
                                         styles::kView,
                                         styles::kText,
                                         styles::kTextMuted,
                                         styles::kTextWarning,
                                         styles::kTextError,
                                         styles::kButton,
                                         styles::kIconButton,
                                         styles::kIcon,
                                         styles::kIconMuted,
                                         styles::kIconAccent,
                                         styles::kToolLabel,
                                         styles::kButtonPrimary,
                                         styles::kField,
                                         styles::kCheck,
                                         styles::kRow,
                                         styles::kArrow,
                                         styles::kHeader,
                                         styles::kDialog,
                                         styles::kMeter,
                                         styles::kMeterTrack,
                                         std::string_view("dock.area"),
                                         std::string_view("dock.tabs"),
                                         std::string_view("dock.tab"),
                                         std::string_view("dock.bar"),
                                         std::string_view("dock.zone"),
                                         std::string_view("dock.ghost")}) {
        INFO(style);
        CHECK(theme->hasStyle(style));
    }
    for (const std::string_view token : {"accent", "textMuted", "axisX", "axisY", "axisZ"}) {
        INFO(token);
        CHECK(theme->color(token).has_value());
    }
    // Loaded into a registry, it is the asset the window's scene keeps, ready at once.
    assets::AssetRegistry registry;
    const assets::Asset<scene::UiTheme> loaded = loadEditorTheme(registry);
    CHECK(loaded.isReady());
    CHECK_FALSE(loaded.isFallback());
}

TEST_CASE("loadEditorTheme: the text is Roboto, the icons Lucide's, and the shapes rounded",
          "[editor][window][theme]") {
    const Result<scene::UiTheme> theme = scene::UiTheme::parse(editorThemeText());
    REQUIRE(theme.has_value());
    CHECK(theme->style(styles::kText).fontPath == kEditorFontPath);
    CHECK(theme->style(styles::kRow).fontPath == kEditorFontPath);
    for (const std::string_view icons :
         {styles::kIcon, styles::kIconMuted, styles::kIconAccent, styles::kIconButton, styles::kArrow}) {
        INFO(icons);
        CHECK(theme->style(icons).fontPath == kEditorIconFontPath);
    }
    for (const std::string_view rounded :
         {styles::kButton, styles::kIconButton, styles::kToolButton, styles::kField, styles::kRow,
          styles::kPanel, styles::kMenuList, std::string_view("dock.area"), std::string_view("dock.tab")}) {
        INFO(rounded);
        const std::optional<scene::UiStyleSprite> sprite = theme->style(rounded).sprite;
        REQUIRE(sprite.has_value());
        CHECK(sprite.value_or(scene::UiStyleSprite{}).path == kRoundedTexturePath);
        CHECK(sprite.value_or(scene::UiStyleSprite{}).slice.has_value());
    }
    // A plain rect and the scene's picture stay square.
    CHECK_FALSE(theme->style(styles::kView).sprite.has_value());
}

TEST_CASE("iconText: every icon is one glyph of the icon font, each its own", "[editor][window][theme]") {
    CHECK(iconText(Icon::None).empty());
    CHECK(iconCodepoint(Icon::None) == 0U);
    std::vector<char32_t> seen;
    for (u32 index = 1; index <= static_cast<u32>(Icon::Focus); ++index) {
        const auto icon = static_cast<Icon>(index);
        INFO(index);
        const char32_t codepoint = iconCodepoint(icon);
        CHECK(codepoint >= 0xE000U);
        CHECK(codepoint <= 0xF8FFU); // the Private Use Area, where Lucide keeps its icons
        CHECK(std::ranges::find(seen, codepoint) == seen.end());
        seen.push_back(codepoint);
        // Its UTF-8: three bytes that decode back to the codepoint.
        const std::string_view text = iconText(icon);
        REQUIRE(text.size() == 3);
        const auto byte = [&](usize at) { return static_cast<u32>(static_cast<unsigned char>(text[at])); };
        CHECK(((byte(0) & 0x0FU) << 12U | (byte(1) & 0x3FU) << 6U | (byte(2) & 0x3FU)) == codepoint);
    }
}

TEST_CASE("EditorWindow: two toolbars, the commands as icons with tips, then the kind of scene with words",
          "[editor][window]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    REQUIRE(window.toolbars().size() == 2);
    CHECK_FALSE(window.toolbars()[0].labels);
    CHECK(window.toolbars()[1].labels);
    frames.build(window, room.document);
    ecs::World& world = frames.scene.world();

    // The first row shows the undo's icon alone, and its label as a tip; the second shows words.
    const ecs::Entity undo = window.toolButton("edit.undo");
    REQUIRE(world.has<scene::UiTooltip>(undo));
    const ecs::Entity mode2d = window.toolButton("view.2d");
    const ecs::Entity mode3d = window.toolButton("view.3d");
    CHECK(frames.rectOf(mode2d).position.y < frames.rectOf(undo).position.y); // the row under it, y up
    CHECK(world.get<scene::UiToggle>(mode2d).on);
    CHECK(world.get<scene::UiButton>(mode3d).disabled); // no 3D editor yet
    usize words = 0;
    world.view<const scene::UiStyle, const scene::Text>().each([&](ecs::Entity, const scene::UiStyle& style,
                                                                   const scene::Text& text) {
        if (style.styleClass == styles::kToolLabel && (text.text == "2D" || text.text == "Reset layout")) {
            ++words;
        }
    });
    CHECK(words == 2);
    // Reset layout sits at the right end of its row.
    CHECK(frames.rectOf(window.toolButton("window.resetLayout")).position.x > 1200.0F);
}

TEST_CASE("OutlinerPanel: a row shows the icon of its kind, and a group a folder", "[editor][outliner]") {
    CHECK(kindIcon("Camera") == Icon::Camera);
    CHECK(kindIcon("Sprite") == Icon::Sprite);
    CHECK(kindIcon("Prefab") == Icon::Prefab);
    CHECK(kindIcon("Something new") == Icon::Entity);
    CHECK(componentIcon("SpriteRenderer") == Icon::Sprite);
    CHECK(componentIcon("Transform") == Icon::Move);
    CHECK(componentIcon("CameraFollow") == Icon::Component);

    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    auto* outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
    REQUIRE(outliner != nullptr);
    // The icons a row shows: the Room is a group, the Camera (which only follows the Door) an entity.
    const auto iconsOf = [&](u64 id) {
        std::vector<std::string> icons;
        const scene::Children* children =
            frames.scene.world().tryGet<scene::Children>(outliner->rowEntity(id));
        REQUIRE(children != nullptr);
        for (const ecs::Entity child : children->entities) {
            const scene::UiStyle* style = frames.scene.world().tryGet<scene::UiStyle>(child);
            if (style != nullptr && style->styleClass == styles::kIconMuted) {
                icons.push_back(frames.textOf(child));
            }
        }
        return icons;
    };
    CHECK(iconsOf(0x10) == std::vector<std::string>{std::string(iconText(Icon::Folder))});
    CHECK(iconsOf(0x13) == std::vector<std::string>{std::string(iconText(Icon::Entity))});
}

TEST_CASE("OutlinerPanel: the rows of one depth line up, with children or not", "[editor][outliner]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    auto* outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
    REQUIRE(outliner != nullptr);
    // Where the kind icon of a row starts.
    const auto iconLeft = [&](u64 id) {
        const scene::Children* children =
            frames.scene.world().tryGet<scene::Children>(outliner->rowEntity(id));
        REQUIRE(children != nullptr);
        ecs::Entity icon{};
        for (const ecs::Entity child : children->entities) {
            const scene::UiStyle* style = frames.scene.world().tryGet<scene::UiStyle>(child);
            if (style != nullptr && style->styleClass == styles::kIconMuted) {
                icon = child;
            }
        }
        REQUIRE_FALSE(icon.isNull()); // the row has its icon
        return frames.rectOf(icon).position.x;
    };
    // The Room has children and the Camera none; the Door has the Handle under it and the Crate nothing.
    CHECK(iconLeft(0x10) == Catch::Approx(iconLeft(0x13)));
    CHECK(iconLeft(0x11) == Catch::Approx(iconLeft(0x14)));
    CHECK(iconLeft(0x11) > iconLeft(0x10)); // a child is further in than its parent
    CHECK(iconLeft(0x12) > iconLeft(0x11));
}

TEST_CASE("UiBuilder: a check is a square in the middle of its place, its mark shown while it is on",
          "[editor][window]") {
    WindowFrames frames;
    EditorWindow window;
    RoomDocument room;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    ecs::World& world = frames.scene.world();
    usize checks = 0;
    world.view<const scene::UiStyle, const scene::UiToggle>().each(
        [&](ecs::Entity entity, const scene::UiStyle& style, const scene::UiToggle& toggle) {
            if (style.styleClass != styles::kCheck || frames.rectOf(entity).size.x <= 0.0F) {
                return;
            }
            const Rect box = frames.rectOf(entity);
            CHECK(box.size.x == Catch::Approx(box.size.y));
            // Centered in the height of the row it is in.
            const Rect place = frames.rectOf(world.get<scene::Parent>(entity).entity);
            CHECK(box.position.y - place.position.y ==
                  Catch::Approx(place.position.y + place.size.y - (box.position.y + box.size.y)));
            world.view<const scene::UiToggleMark, const scene::UiRect>().each(
                [&](ecs::Entity, const scene::UiToggleMark& mark, const scene::UiRect& rect) {
                    if (mark.toggle == entity) {
                        CHECK(rect.visible == toggle.on);
                    }
                });
            ++checks;
        });
    CHECK(checks >= 3); // the viewport's Snap, Pixels and Grid
}

TEST_CASE("fieldLabel: a member's name in words", "[editor][inspector]") {
    CHECK(fieldLabel("position") == "Position");
    CHECK(fieldLabel("flickerRate") == "Flicker rate");
    CHECK(fieldLabel("shadowSoftness") == "Shadow softness");
    CHECK(fieldLabel("ySortLayers") == "Y sort layers");
    CHECK(fieldLabel("Visible") == "Visible");
    CHECK(fieldLabel("").empty());
}

TEST_CASE("componentLabel: a component's name in words, its letters as they are", "[editor][inspector]") {
    CHECK(componentLabel("Transform") == "Transform");
    CHECK(componentLabel("SpriteRenderer") == "Sprite Renderer");
    CHECK(componentLabel("PointLight2D") == "Point Light 2D");
    CHECK(componentLabel("UIText") == "UI Text");
    CHECK(componentLabel("Tilemap3D") == "Tilemap 3D");
    CHECK(componentLabel("").empty());
}

TEST_CASE("loadEditorTheme: the theme's colors are the colors the window shows", "[editor][window][theme]") {
    assets::AssetRegistry registry; // outlives the window's scene, which keeps the theme
    const assets::Asset<scene::UiTheme> theme = loadEditorTheme(registry);
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    REQUIRE(theme.isReady());
    frames.build(window, room.document, {.theme = theme});
    auto* outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    REQUIRE(outliner != nullptr);
    REQUIRE(viewport != nullptr);
    frames.click(outliner->rowEntity(0x11));
    REQUIRE(selected(room.document) == std::vector<u64>{0x11});
    frames.hover(window.statusText()); // the mouse over nothing that changes color
    frames.settle();

    ecs::World& world = frames.scene.world();
    const auto token = [&](std::string_view name) {
        const std::optional<Color> color = theme.get().color(name);
        REQUIRE(color.has_value());
        return color.value_or(Color{});
    };
    const auto tintOf = [&](ecs::Entity entity) {
        REQUIRE(world.has<scene::SpriteRenderer>(entity));
        return world.get<scene::SpriteRenderer>(entity).tint;
    };
    const auto same = [](Color a, Color b) {
        return a.r == Catch::Approx(b.r).margin(1e-4) && a.g == Catch::Approx(b.g).margin(1e-4) &&
               a.b == Catch::Approx(b.b).margin(1e-4) && a.a == Catch::Approx(b.a).margin(1e-4);
    };

    // The scene shows in its own colors.
    CHECK(same(tintOf(viewport->view()), Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}));
    // What is on shows the theme's color for it, not that color multiplied by the state's.
    CHECK(same(tintOf(outliner->rowEntity(0x11)), token("selection")));
    CHECK(same(tintOf(window.toolButton("tool.move")),
               token("selection"))); // the tool the viewport starts with
    usize checksOn = 0;
    usize tabsShown = 0;
    world.view<const scene::UiStyle, const scene::UiToggle>().each(
        [&](ecs::Entity entity, const scene::UiStyle& style, const scene::UiToggle& toggle) {
            if (!toggle.on || world.get<scene::UiButton>(entity).disabled) {
                return; // a disabled one is greyed out, on or not
            }
            INFO(style.styleClass);
            if (style.styleClass == styles::kCheck) {
                // A ticked box keeps the box's color and shows its check in the accent color.
                CHECK(same(tintOf(entity), token("field")));
                bool marked = false;
                world.view<const scene::UiToggleMark, const scene::UiRect, const scene::Text>().each(
                    [&](ecs::Entity, const scene::UiToggleMark& mark, const scene::UiRect& rect,
                        const scene::Text& text) {
                        if (mark.toggle == entity) {
                            marked = rect.visible && same(text.color, token("accent"));
                        }
                    });
                CHECK(marked);
                ++checksOn;
            } else if (style.styleClass == "dock.tab") {
                CHECK(same(tintOf(entity), token("panel")));
                ++tabsShown;
            }
        });
    CHECK(checksOn > 0);  // the viewport's Pixels
    CHECK(tabsShown > 0); // one tab of each area
    // A component's header is a plain row, tinted, with its words on it.
    usize headers = 0;
    world.view<const scene::UiStyle>().each([&](ecs::Entity entity, const scene::UiStyle& style) {
        if (style.styleClass == styles::kHeader) {
            CHECK(same(tintOf(entity), token("bar")));
            ++headers;
        }
    });
    CHECK(headers > 0); // the Door's Transform
    // The words of a tab sit in its middle, and a field's start in from its edge.
    world.view<const scene::UiDockTab, const scene::Text>().each(
        [&](ecs::Entity, const scene::UiDockTab&, const scene::Text& text) {
            CHECK(text.pivot == Vec2{0.5F});
        });
    auto* inspector = dynamic_cast<InspectorPanel*>(window.findPanel("Inspector"));
    REQUIRE(inspector != nullptr);
    REQUIRE(world.has<scene::UiTextPadding>(inspector->nameField()));
    CHECK(world.get<scene::UiTextPadding>(inspector->nameField()).padding.x > 0.0F);
}

TEST_CASE("loadEditorTheme: what the window makes while it is used has its look in the frame it is made",
          "[editor][window][theme]") {
    assets::AssetRegistry registry; // outlives the window's scene, which keeps the theme
    const assets::Asset<scene::UiTheme> theme = loadEditorTheme(registry);
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document, {.theme = theme});
    auto* outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    REQUIRE(outliner != nullptr);
    REQUIRE(viewport != nullptr);

    // The sprites of the window still white, the default of a new sprite; the scene's pictures (the
    // viewport's and the game's) are meant to be.
    const auto whites = [&] {
        std::vector<std::string> found;
        frames.scene.world().view<const scene::UiStyle, const scene::SpriteRenderer>().each(
            [&](ecs::Entity, const scene::UiStyle& style, const scene::SpriteRenderer& sprite) {
                const Color& tint = sprite.tint;
                if (style.styleClass != styles::kView && tint.r == 1.0F && tint.g == 1.0F && tint.b == 1.0F &&
                    tint.a == 1.0F) {
                    found.push_back(style.styleClass);
                }
            });
        return found;
    };
    CHECK(whites().empty());
    // A click on a row rebuilds the inspector in the window's update, after the theme's first pass: what it
    // makes is styled before the frame is drawn, with no frame of white.
    for (const u64 id : {u64{0x14}, u64{0x11}, u64{0x12}}) {
        frames.hover(outliner->rowEntity(id));
        frames.press();
        REQUIRE(selected(room.document) == std::vector<u64>{id});
        INFO(id);
        CHECK(whites().empty());
    }
}

TEST_CASE("EditorWindow: the default layout docks every panel where the design has it", "[editor][window]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);

    // The menu bar on top, then the toolbar, the dock, and the status bar at the bottom.
    const Rect file = frames.rectOf(window.menuTitle(0));
    CHECK(file.position.y + file.size.y == Catch::Approx(900.0F));
    const Rect undo = frames.rectOf(window.toolButton("edit.undo"));
    CHECK(undo.position.y + undo.size.y <= file.position.y);
    CHECK(frames.rectOf(window.statusText()).position.y < 30.0F);

    const Rect outliner = frames.rectOf(window.panelRoot("Outliner"));
    const Rect viewport = frames.rectOf(window.panelRoot("Viewport"));
    const Rect inspector = frames.rectOf(window.panelRoot("Inspector"));
    const Rect console = frames.rectOf(window.panelRoot("Console"));
    CHECK(outliner.position.x < viewport.position.x);
    CHECK(viewport.position.x < inspector.position.x);
    CHECK(console.position.y < viewport.position.y); // under it, y up
    CHECK(console.position.x == Catch::Approx(viewport.position.x).margin(2.0F));
    CHECK(viewport.size.x > outliner.size.x);
    CHECK(frames.textOf(window.statusText()) == "room.tscene saved");

    // The layout as text brings the panels back where they were after a change.
    const std::string saved = window.saveLayout();
    scene::DockLayout moved = window.layout();
    const std::optional<scene::DockLayout::NodeId> left = moved.areaOf("Outliner");
    REQUIRE(left.has_value());
    REQUIRE(moved.dockTab("Inspector", left.value_or(moved.root())));
    REQUIRE(moved.activate("Inspector"));
    REQUIRE(window.loadLayout(moved.write()));
    frames.settle();
    CHECK(frames.rectOf(window.panelRoot("Inspector")).position.x == Catch::Approx(outliner.position.x));
    CHECK_FALSE(window.loadLayout("not a layout"));
    REQUIRE(window.loadLayout(saved));
    frames.settle();
    CHECK(frames.rectOf(window.panelRoot("Inspector")).position.x == Catch::Approx(inspector.position.x));
}

TEST_CASE("EditorWindow: menus and toolbar buttons run their actions, greyed out when they cannot",
          "[editor][window]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    const ecs::Entity undo = window.toolButton("edit.undo");
    CHECK(disabled(frames, undo));

    // Create > Entity, from the menu bar: a click on the title opens its list, a click on the item runs it.
    const usize create = menuIndex(window, "Create");
    frames.click(window.menuTitle(create));
    const ecs::Entity entity = window.menuItem(create, "create.entity");
    REQUIRE(frames.shows(entity));
    frames.click(entity);
    CHECK_FALSE(frames.shows(entity)); // the menu closed
    REQUIRE(room.document.selection().size() == 1);
    CHECK(room.document.history().size() == 1);
    CHECK_FALSE(disabled(frames, undo));
    CHECK(frames.textOf(window.statusText()) == "room.tscene, not saved");

    // The toolbar's Undo takes it back, and is greyed out again.
    frames.click(undo);
    CHECK(room.document.selection().empty());
    CHECK(disabled(frames, undo));

    // A disabled item runs nothing: Edit > Delete without a selection.
    const usize edit = menuIndex(window, "Edit");
    frames.click(window.menuTitle(edit));
    frames.click(window.menuItem(edit, "edit.delete"));
    CHECK(room.document.history().size() == 1);

    // The tools are buttons that show which one is on.
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    REQUIRE(viewport != nullptr);
    CHECK(viewport->tool() == ViewTool::Move);
    const ecs::Entity rotate = window.toolButton("tool.rotate");
    frames.click(rotate);
    CHECK(viewport->tool() == ViewTool::Rotate);
    CHECK(frames.scene.world().get<scene::UiToggle>(rotate).on);
    CHECK_FALSE(frames.scene.world().get<scene::UiToggle>(window.toolButton("tool.move")).on);
}

TEST_CASE("EditorWindow: shortcuts run actions, but not while a text field has the keyboard",
          "[editor][window]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    frames.holding(platform::Key::LeftControl,
                   [&] { frames.holding(platform::Key::LeftShift, [&] { frames.key(platform::Key::N); }); });
    CHECK(room.document.history().size() == 1);
    frames.key(platform::Key::E);
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    REQUIRE(viewport != nullptr);
    CHECK(viewport->tool() == ViewTool::Rotate);
    // Ctrl+Z needs the Ctrl: a plain Z does nothing, nor does Ctrl+Shift+Z.
    frames.key(platform::Key::Z);
    CHECK(room.document.canUndo());
    frames.holding(platform::Key::LeftControl, [&] { frames.key(platform::Key::Z); });
    CHECK_FALSE(room.document.canUndo());

    // Typing a W in the inspector's name field types it, and does not pick the move tool.
    const std::vector<u64> door{0x11};
    room.document.select(std::span<const u64>(door));
    frames.settle();
    auto* inspector = window.findPanel("Inspector");
    REQUIRE(inspector != nullptr);
    frames.click(dynamic_cast<InspectorPanel*>(inspector)->nameField());
    frames.key(platform::Key::W);
    CHECK(viewport->tool() == ViewTool::Rotate);
}

TEST_CASE("FilePrompts: unsaved changes are asked about before they are lost", "[editor][window][files]") {
    RoomDocument room;
    WindowFrames frames;
    teserra::test::MemoryFileSystem disk;
    disk.addTextFile("/game/room.tscene", teserra::editor::test::kRoom);
    SceneFiles files(room.document, disk);
    REQUIRE(files.open("/game/room.tscene").has_value());
    FilePrompts prompts(files, "/game");
    EditorWindow window;
    addStandardActions(window, room.document);
    addFileActions(window, prompts);
    window.addOverlay(prompts);
    CHECK(window.menus().front().title == "File");
    CHECK_FALSE(window.actions().canRun("file.quit")); // no App updates this window
    frames.build(window, room.document);
    CHECK_FALSE(frames.shows(prompts.dialog()));

    // Nothing to lose: a new scene at once.
    CHECK(window.actions().run("file.new"));
    frames.settle();
    CHECK_FALSE(prompts.isAsking());
    CHECK_FALSE(frames.shows(prompts.dialog()));
    CHECK(room.document.path().empty());

    // Changes: the question, shown until it is answered; Cancel keeps everything.
    REQUIRE(files.open("/game/room.tscene").has_value());
    CHECK(window.actions().run("create.entity"));
    CHECK(window.actions().run("file.new"));
    frames.settle();
    CHECK(prompts.isAsking());
    REQUIRE(frames.shows(prompts.dialog()));
    frames.click(prompts.dialogButton(2)); // Cancel
    CHECK_FALSE(prompts.isAsking());
    CHECK_FALSE(frames.shows(prompts.dialog()));
    CHECK(room.document.path() == "/game/room.tscene");

    // While it asks, the window behind it takes no clicks; Escape is Cancel too.
    CHECK(window.actions().run("file.new"));
    frames.settle();
    frames.key(platform::Key::Escape);
    frames.settle();
    CHECK_FALSE(prompts.isAsking());

    // Save writes the file, then the new scene comes.
    CHECK(window.actions().run("file.new"));
    frames.settle();
    frames.click(prompts.dialogButton(0)); // Save
    CHECK_FALSE(room.document.modified());
    CHECK(room.document.path().empty());
    CHECK(textOf(disk, "/game/room.tscene").find("Entity") != std::string::npos);

    // Don't save drops the work; the scene opens as it was saved.
    prompts.openScene("/game/room.tscene");
    frames.settle();
    CHECK_FALSE(prompts.isAsking());
    CHECK(window.actions().run("create.entity"));
    const usize withNew = room.document.world().entityCount();
    prompts.openScene("/game/room.tscene");
    frames.settle();
    frames.click(prompts.dialogButton(1)); // Don't save
    CHECK(room.document.world().entityCount() == withNew - 1);
    CHECK_FALSE(room.document.modified());

    // A scene without a file asks for a name first: the dialog, whose Save needs a name.
    files.newScene();
    CHECK(window.actions().run("create.entity"));
    CHECK(window.actions().run("file.save"));
    frames.settle();
    CHECK(prompts.isAsking());
    REQUIRE_FALSE(prompts.nameField().isNull());
    CHECK(disabled(frames, prompts.dialogButton(1)));
    frames.click(prompts.nameField());
    frames.type("hall");
    frames.settle();
    CHECK_FALSE(disabled(frames, prompts.dialogButton(1)));
    frames.key(platform::Key::Enter);
    frames.settle();
    CHECK_FALSE(prompts.isAsking());
    CHECK(room.document.path() == "/game/hall.tscene");
    CHECK(textOf(disk, "/game/hall.tscene").find("Entity") != std::string::npos);
}

TEST_CASE("FilePrompts: an autosave newer than its file is offered back on open", "[editor][window][files]") {
    RoomDocument room;
    WindowFrames frames;
    teserra::test::MemoryFileSystem disk;
    disk.addTextFile("/game/room.tscene", teserra::editor::test::kRoom);
    disk.addTextFile("/game/room.tscene.autosave", teserra::editor::test::kRoom);
    SceneFiles files(room.document, disk);
    files.newScene();
    FilePrompts prompts(files, "/game");
    EditorWindow window;
    window.addOverlay(prompts);
    frames.build(window, room.document);
    prompts.openScene("/game/room.tscene");
    frames.settle();
    CHECK(prompts.isAsking());
    REQUIRE(frames.shows(prompts.dialog()));
    // Escape does not throw the work away: only one of the two buttons answers.
    frames.key(platform::Key::Escape);
    frames.settle();
    CHECK(prompts.isAsking());
    CHECK(frames.shows(prompts.dialog()));
    frames.click(prompts.dialogButton(0)); // Recover it
    CHECK_FALSE(prompts.isAsking());
    CHECK(room.document.path() == "/game/room.tscene");
    CHECK(room.document.modified()); // the recovered work is not saved yet
}

TEST_CASE("ViewCamera: pixels and world points, panning and zooming around the mouse", "[editor][viewport]") {
    ViewCamera camera{.center = {10.0F, 5.0F}, .height = 10.0F};
    const Vec2 view{200.0F, 100.0F}; // 10 units high: 20 wide
    CHECK(camera.toWorld({100.0F, 50.0F}, view) == Vec2{10.0F, 5.0F});
    CHECK(camera.toWorld({0.0F, 0.0F}, view) == Vec2{0.0F, 10.0F}); // the top-left corner, y up
    CHECK(camera.toPixel({20.0F, 0.0F}, view) == Vec2{200.0F, 100.0F});

    camera.pan({10.0F, -10.0F}, view); // the mouse moved right and up: the world follows it, 0.1 a pixel
    CHECK(camera.center.x == Catch::Approx(9.0F));
    CHECK(camera.center.y == Catch::Approx(4.0F));

    const Vec2 mouse{150.0F, 25.0F};
    const Vec2 under = camera.toWorld(mouse, view);
    camera.zoom(2.0F, mouse, view);
    CHECK(camera.height < 10.0F);
    const Vec2 after = camera.toWorld(mouse, view);
    CHECK(after.x == Catch::Approx(under.x));
    CHECK(after.y == Catch::Approx(under.y));
    camera.zoom(-1000.0F, mouse, view);
    CHECK(camera.height == ViewCamera::kMaxHeight);

    const scene::ToolView tool = camera.toolView();
    CHECK(std::get<renderer::Orthographic>(tool.camera.projection).height == ViewCamera::kMaxHeight);
    CHECK(tool.world[3].x == Catch::Approx(camera.center.x));
}

TEST_CASE("gridStep: one, two or five of a power of ten, lines far enough apart", "[editor][viewport]") {
    CHECK(gridStep(10.0F, 1000.0F) == Catch::Approx(0.2F)); // 12 px is 0.12 units
    CHECK(gridStep(100.0F, 1000.0F) == Catch::Approx(2.0F));
    CHECK(gridStep(1000.0F, 1000.0F) == Catch::Approx(20.0F));
    CHECK(gridStep(4.0F, 1000.0F) == Catch::Approx(0.05F));
    CHECK(gridStep(0.0F, 1000.0F) == 1.0F);
}

TEST_CASE("EditorWindow: Play runs a copy that the panels show and edit, and Stop brings the scene back",
          "[editor][window][play]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    auto* outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
    REQUIRE(viewport != nullptr);
    REQUIRE(outliner != nullptr);
    REQUIRE(window.playSession() != nullptr);
    const auto nameShown = [&](u64 id) {
        for (const ecs::Entity child :
             frames.scene.world().get<scene::Children>(outliner->rowEntity(id)).entities) {
            if (frames.scene.world().has<scene::Text>(child) && frames.textOf(child) == "Box") {
                return std::string("Box");
            }
        }
        return std::string("Crate");
    };
    CHECK_FALSE(frames.shows(viewport->playingFrame()));
    CHECK(frames.scene.world().get<scene::UiButton>(window.toolButton("play.stop")).disabled);

    // Play: the copy plays, the frame and the bar say so, and the panels show the copy.
    frames.click(window.toolButton("play.play"));
    CHECK(window.isPlaying());
    CHECK(window.playSession()->running());
    CHECK(frames.shows(viewport->playingFrame()));
    REQUIRE(frames.shows(viewport->playingBar()));
    Document& copy = window.shownDocument(room.document);
    REQUIRE(&copy != &room.document);
    REQUIRE(rename(copy, copy.entity(0x14), "Box").has_value());
    frames.settle();
    CHECK(nameShown(0x14) == "Box");
    // The edits go to the copy, with its own history: Undo takes the copy's name back.
    REQUIRE(window.actions().run("edit.undo"));
    frames.settle();
    CHECK(copy.world().get<scene::Name>(copy.entity(0x14)).value == "Crate");
    REQUIRE(rename(copy, copy.entity(0x14), "Box").has_value());

    // Pause holds it, and the bar says so.
    frames.click(window.toolButton("play.pause"));
    CHECK(window.playSession()->state() == PlayState::Paused);
    CHECK(frames.shows(viewport->playingFrame()));

    // Stop: the scene is what it was, with no history, and the panels show it again.
    frames.click(window.toolButton("play.stop"));
    CHECK_FALSE(window.isPlaying());
    CHECK(&window.shownDocument(room.document) == &room.document);
    CHECK(room.document.world().get<scene::Name>(room.at(0x14)).value == "Crate");
    CHECK_FALSE(room.document.canUndo());
    CHECK(nameShown(0x14) == "Crate");
    CHECK_FALSE(frames.shows(viewport->playingFrame()));
    CHECK_FALSE(frames.shows(viewport->playingBar()));
}

TEST_CASE(
    "EditorWindow: the speed of the game from the toolbar, shown on its button, and tabs that leave the "
    "game playing",
    "[editor][window][play]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    PlaySession& play = *window.playSession();
    const ecs::Entity speed = window.toolButton("play.speed");
    REQUIRE_FALSE(speed.isNull());
    const auto shownSpeed = [&] {
        for (const ecs::Entity child : frames.scene.world().get<scene::Children>(speed).entities) {
            if (frames.scene.world().has<scene::Text>(child)) {
                return frames.textOf(child);
            }
        }
        return std::string();
    };
    frames.settle();
    CHECK(shownSpeed() == "1x");

    frames.click(window.toolButton("play.faster"));
    frames.click(window.toolButton("play.faster"));
    CHECK(play.speed() == 3.0F);
    CHECK(shownSpeed() == "3x");
    frames.click(window.toolButton("play.faster"));
    CHECK(play.speed() == 4.0F);
    CHECK(frames.scene.world().get<scene::UiButton>(window.toolButton("play.faster")).disabled);
    frames.click(speed); // back to real time in one click
    CHECK(play.speed() == 1.0F);
    frames.click(window.toolButton("play.slower"));
    CHECK(shownSpeed() == "0.5x");

    // Played at that speed; the window's own scene keeps real time.
    frames.click(window.toolButton("play.play"));
    REQUIRE(window.isPlaying());
    CHECK(window.shownDocument(room.document).scene().time().timeScale() == 0.5F);
    CHECK(frames.scene.time().timeScale() == 1.0F);

    // The Game tab shown and the viewport shown again: the game goes on playing all the while.
    scene::DockLayout layout = window.layout();
    REQUIRE(layout.activate("Game"));
    REQUIRE(window.loadLayout(layout.write()));
    frames.settle();
    CHECK(play.state() == PlayState::Playing);
    REQUIRE(layout.activate("Viewport"));
    REQUIRE(window.loadLayout(layout.write()));
    frames.settle();
    CHECK(play.state() == PlayState::Playing);
    CHECK(window.shownDocument(room.document).scene().time().timeScale() == 0.5F);
}

TEST_CASE("ViewCamera::frame and framedBounds: the selection fills the view, or the whole scene without one",
          "[editor][viewport]") {
    ViewCamera camera{};
    const Vec2 view{200.0F, 100.0F}; // twice as wide as high
    camera.frame(Aabb{.min = {0.0F, 0.0F, 0.0F}, .max = {4.0F, 1.0F, 0.0F}}, view, 1.0F);
    CHECK(camera.center == Vec2{2.0F, 0.5F});
    CHECK(camera.height == Catch::Approx(2.0F)); // 4 wide in a view twice as wide as high
    camera.frame(Aabb{.min = {0.0F, 0.0F, 0.0F}, .max = {1.0F, 3.0F, 0.0F}}, view);
    CHECK(camera.height == Catch::Approx(3.75F)); // the height, with the margin around it
    camera.frame(Aabb{.min = {5.0F, 5.0F, 0.0F}, .max = {5.0F, 5.0F, 0.0F}}, view);
    CHECK(camera.center == Vec2{5.0F, 5.0F});
    CHECK(camera.height == Catch::Approx(3.75F)); // a point keeps the height

    RoomDocument room;
    room.document.scene().run(ecs::Phase::PostUpdate); // the world transforms
    const std::optional<Aabb> all = framedBounds(room.document, 0.0F);
    REQUIRE(all.has_value());
    CHECK(all.value_or(Aabb{}).max.x == Catch::Approx(4.0F)); // the crate, the farthest right
    const std::array crate{room.at(0x14)};
    room.document.select(crate);
    const std::optional<Aabb> selected = framedBounds(room.document, 1.0F);
    REQUIRE(selected.has_value());
    CHECK(selected.value_or(Aabb{}).min.x == Catch::Approx(3.5F));
    CHECK(selected.value_or(Aabb{}).max.x == Catch::Approx(4.5F));

    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    frames.settle();
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    REQUIRE(viewport != nullptr);
    REQUIRE(window.actions().run("view.frame"));
    CHECK(viewport->camera().center.x == Catch::Approx(4.0F));
    CHECK(viewport->camera().height < 10.0F);
}

namespace {

// What the window shows of each of its rects: where it is, whether it shows, its text and its tint.
struct Shown {
    Rect rect{};
    bool visible = false;
    std::string text;
    Color tint{};
    std::string style;
    bool operator==(const Shown&) const = default;
};

std::map<u32, Shown> shownOf(scene::Scene& window) {
    std::map<u32, Shown> shown;
    ecs::World& world = window.world();
    world.view<const scene::UiResolved>().each([&](ecs::Entity entity, const scene::UiResolved& resolved) {
        Shown& each = shown[entity.index()];
        each.rect = resolved.rect;
        each.visible = resolved.visible;
        if (const scene::Text* text = world.tryGet<scene::Text>(entity)) {
            each.text = text->text;
        }
        if (const scene::SpriteRenderer* sprite = world.tryGet<scene::SpriteRenderer>(entity)) {
            each.tint = sprite->tint;
        }
        if (const scene::UiStyle* style = world.tryGet<scene::UiStyle>(entity)) {
            each.style = style->styleClass;
        }
    });
    return shown;
}

// The rects whose look differs between `first` and `settled`, by what each shows, for a message.
std::vector<std::string> differences(const std::map<u32, Shown>& first, const std::map<u32, Shown>& settled) {
    std::vector<std::string> found;
    for (const auto& [index, look] : settled) {
        const auto before = first.find(index);
        if (!look.visible && (before == first.end() || !before->second.visible)) {
            continue; // hidden in both, such as a list that opens over the panels: nothing of it shows
        }
        if (before == first.end()) {
            found.push_back("new in a later frame: '" + look.text + "'");
        } else if (!(before->second == look)) {
            const Shown& was = before->second;
            found.push_back(
                std::format("changed in a later frame: {} '{}' rect ({}, {}, {}, {}) -> ({}, {}, {}, {}), "
                            "visible {} -> {}, text '{}', tint ({}, {}, {}) -> ({}, {}, {})",
                            look.style, look.text, was.rect.position.x, was.rect.position.y, was.rect.size.x,
                            was.rect.size.y, look.rect.position.x, look.rect.position.y, look.rect.size.x,
                            look.rect.size.y, was.visible, look.visible, was.text, was.tint.r, was.tint.g,
                            was.tint.b, look.tint.r, look.tint.g, look.tint.b));
        }
    }
    return found;
}

} // namespace

TEST_CASE("EditorWindow: the first frame after a change shows what the frames after it show",
          "[editor][window]") {
    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    frames.build(window, room.document);
    auto* outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
    REQUIRE(outliner != nullptr);
    frames.settle();
    // One frame of `change`, then the window seen in that frame and once it has settled.
    const auto sameAfter = [&](std::string_view what, const std::function<void()>& change) {
        INFO(what);
        change();
        frames.frame();
        const std::map<u32, Shown> first = shownOf(frames.scene);
        frames.settle();
        const std::vector<std::string> changed = differences(first, shownOf(frames.scene));
        for (usize index = 0; index < std::min<usize>(changed.size(), 6); ++index) {
            UNSCOPED_INFO(changed[index]);
        }
        UNSCOPED_INFO(changed.size() << " rects changed");
        CHECK(changed.empty());
    };
    sameAfter("selecting the crate", [&] {
        const std::array crate{u64{0x14}};
        room.document.select(std::span<const u64>(crate));
    });
    sameAfter("selecting the door, with other components", [&] {
        const std::array door{u64{0x11}};
        room.document.select(std::span<const u64>(door));
    });
    sameAfter("renaming the door",
              [&] { REQUIRE(rename(room.document, room.at(0x11), "Front door").has_value()); });
    sameAfter("a component added",
              [&] { REQUIRE(addComponent(room.document, room.at(0x11), "SpriteRenderer").has_value()); });
    sameAfter("an entity made", [&] { REQUIRE(window.actions().run("create.entity")); });
    sameAfter("an undo", [&] { REQUIRE(teserra::editor::test::undo(room.document)); });
}
