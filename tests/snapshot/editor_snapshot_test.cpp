// The editor's window (#1022), drawn with the engine's own UI (ADR-0051): the panels of the first design
// docked in their places, the menu bar, the toolbar and the status bar, with a small scene in the outliner
// and one entity selected in the inspector. The viewport is the window's color here, since no App draws the
// scene into it. Built with the editor only.

#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>

#include "snapshot.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <span>
#include <string_view>

using namespace teserra;
using namespace teserra::snapshot;

namespace {

constexpr std::string_view kRoom = R"({
  "version": 1,
  "entities": [
    {"id": "1", "components": {"Name": {"value": "Room"}, "Transform": {}}},
    {"id": "2", "components": {"Name": {"value": "Door"}, "Transform": {"position": [2, 0, 0]},
                               "Parent": {"entity": "1"}}},
    {"id": "3", "components": {"Name": {"value": "Camera"}, "Transform": {}, "Camera": {}}}
  ]
})";

} // namespace

TEST_CASE("Snapshot: the editor's window", "[snapshot][gpu][editor]") {
    constexpr UVec2 kSize{1280, 720};
    SnapshotRenderer snapshot(kSize, rhi::Format::Rgba8Srgb); // the colors as the window shows them
    engine::App& app = snapshot.app();

    scene::Scene edited{"Edited"};
    editor::Document document(edited, app.sceneSchema());
    REQUIRE(document.open(kRoom, "room.tscene").has_value());
    const std::array<u64, 1> door{2};
    document.select(std::span<const u64>(door));

    scene::Scene window{"Editor"};
    window.world().insertResource<scene::DefaultFont>(scene::DefaultFont{.font = app.defaultFont()});
    window.world().resource<scene::UiScreen>() = {.outputSize = kSize, .windowSize = kSize};
    editor::EditorWindow editorWindow;
    editor::addStandardActions(editorWindow, document);
    editor::addStandardPanels(editorWindow);
    const editor::EditorAssets look = editor::loadEditorAssets(app.assets(), snapshot.device());
    REQUIRE(look.font.isReady());
    REQUIRE(look.icons.isReady());
    editorWindow.build(window, document,
                       {.white = look.white, .theme = editor::loadEditorTheme(app.assets())});

    // The window's frames as the App runs them, until the dock, the panels and the theme have settled.
    const platform::Input input;
    for (int frame = 0; frame < 6; ++frame) {
        window.run(ecs::Phase::PreUpdate);
        window.run(ecs::Phase::Update);
        editorWindow.update(document, input);
        window.run(ecs::Phase::PostUpdate);
        edited.run(ecs::Phase::PostUpdate);
    }
    auto& extraction = window.world().resource<scene::RenderExtraction>();
    extraction.targetSize = kSize;
    window.run(ecs::Phase::Extract);
    REQUIRE(extraction.packet.uiSprites.size() > 50);
    // A view of the window, cleared black: its UI covers all of it.
    renderer::RenderView view = renderer::renderView(
        renderer::Camera{.projection = renderer::Orthographic{.height = static_cast<f32>(kSize.y)}},
        Mat4{1.0F}, kSize);
    view.clearColor = Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    extraction.packet.views.push_back(view);

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        app.renderer().render(extraction.packet, snapshot.output(), commands);
    });
    checkSnapshot("editor_window", image, {.channel = 8, .maxDifferingRatio = 0.03});
}
