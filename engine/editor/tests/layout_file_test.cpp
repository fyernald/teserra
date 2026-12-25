// The file that keeps where an editor's panels are docked (#1022): a window opens as the user left it, after
// a tab was dragged into another area or the layout was reset, and keeps its default layout when the file is
// missing or holds no layout.

#include <teserra/editor/layout_file.hpp>

#include <teserra/editor/editor_window.hpp>
#include <teserra/scene/ui_dock.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::WindowFrames;

namespace {

constexpr std::string_view kPath = "settings/layout.json";

// The tab of the panel `title` in the window's dock.
ecs::Entity tabOf(WindowFrames& frames, std::string_view title) {
    ecs::Entity found;
    frames.scene.world().view<const scene::UiDockTab>().each(
        [&](ecs::Entity entity, const scene::UiDockTab& tab) {
            if (tab.panel == title) {
                found = entity;
            }
        });
    REQUIRE_FALSE(found.isNull());
    return found;
}

// A window of the standard panels with its layout kept at kPath in `files`, read before it is built.
struct KeptWindow {
    explicit KeptWindow(teserra::test::MemoryFileSystem& files)
        : layout(window, files, std::string(kPath)) {
        addStandardActions(window, room.document);
        addStandardPanels(window);
        loaded = layout.load();
        frames.build(window, room.document);
    }

    // The left edge of the panel `title`.
    f32 leftOf(std::string_view title) { return frames.rectOf(window.panelRoot(title)).position.x; }

    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    LayoutFile layout;
    bool loaded = false;
};

} // namespace

TEST_CASE("LayoutFile: a tab dragged into another area is where the next window opens it",
          "[editor][layout]") {
    teserra::test::MemoryFileSystem files;
    f32 outliner = 0.0F;
    {
        KeptWindow first(files);
        CHECK_FALSE(first.loaded); // no file yet: the default layout
        outliner = first.leftOf("Outliner");
        REQUIRE(first.leftOf("Inspector") > first.leftOf("Viewport"));

        // Nothing moved, nothing written.
        const Result<bool> unchanged = first.layout.saveIfChanged();
        REQUIRE(unchanged.has_value());
        CHECK_FALSE(*unchanged);
        CHECK_FALSE(files.readFile(kPath).has_value());

        // The inspector's tab dropped on the outliner's joins its area, and the change is written once.
        const Rect target = first.frames.rectOf(tabOf(first.frames, "Outliner"));
        first.frames.drag(tabOf(first.frames, "Inspector"), target.position + (target.size * 0.5F));
        first.frames.click(tabOf(first.frames, "Inspector"));
        CHECK(first.leftOf("Inspector") == Catch::Approx(outliner));
        const Result<bool> saved = first.layout.saveIfChanged();
        REQUIRE(saved.has_value());
        CHECK(*saved);
        const Result<bool> again = first.layout.saveIfChanged();
        REQUIRE(again.has_value());
        CHECK_FALSE(*again);
    }

    KeptWindow second(files);
    CHECK(second.loaded);
    CHECK(second.leftOf("Inspector") == Catch::Approx(outliner));

    // Window > Reset layout is a change too: the default comes back in the file.
    second.window.resetLayout();
    second.frames.settle();
    const Result<bool> reset = second.layout.saveIfChanged();
    REQUIRE(reset.has_value());
    CHECK(*reset);
    KeptWindow third(files);
    CHECK(third.loaded);
    CHECK(third.leftOf("Inspector") > third.leftOf("Viewport"));
}

TEST_CASE("LayoutFile: save() writes the layout as it is, as when the editor closes", "[editor][layout]") {
    teserra::test::MemoryFileSystem files;
    {
        KeptWindow first(files);
        REQUIRE(first.layout.save().has_value());
    }
    KeptWindow second(files);
    CHECK(second.loaded);
    CHECK(second.leftOf("Outliner") < second.leftOf("Viewport"));
}

TEST_CASE("LayoutFile: a file that holds no layout, or no path, keeps the default", "[editor][layout]") {
    teserra::test::MemoryFileSystem files;
    files.addTextFile(std::string(kPath), "not a layout");
    KeptWindow broken(files);
    CHECK_FALSE(broken.loaded);
    CHECK(broken.leftOf("Outliner") < broken.leftOf("Viewport"));
    CHECK(broken.leftOf("Viewport") < broken.leftOf("Inspector"));

    EditorWindow window;
    addStandardPanels(window);
    LayoutFile nowhere(window, files, {});
    CHECK_FALSE(nowhere.load());
    CHECK(nowhere.save().has_value());
    CHECK(nowhere.path().empty());
}
