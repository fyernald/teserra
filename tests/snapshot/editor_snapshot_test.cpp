// The editor's window (#1022), drawn with the engine's own UI (ADR-0051): the panels of the first design
// docked in their places, the menu bar, the toolbar and the status bar, with a small scene in the outliner
// and one entity selected in the inspector. The viewport shows the edited scene as the App draws it, through
// the editor's camera into the game view's target: the grid, the axes and the selected entity's tool.
// Built with the editor only.

#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/render_pass.hpp>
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

    // The window's frames as the App runs them, until the dock, the panels and the theme have settled. The
    // viewport asks the App for a view of the edited scene (App::setGameView()), extracted each frame as the
    // App extracts it, through the editor's camera.
    const platform::Input input;
    auto& edits = edited.world().resource<scene::RenderExtraction>();
    for (int frame = 0; frame < 6; ++frame) {
        window.run(ecs::Phase::PreUpdate);
        window.run(ecs::Phase::Update);
        editorWindow.update(document, input, &app);
        window.run(ecs::Phase::PostUpdate);
        edited.run(ecs::Phase::PostUpdate);
        const engine::GameView& shown = app.gameView();
        edits.targetSize = app.renderer().sceneSize(shown.size);
        edits.renderer = &app.renderer();
        edits.toolView = shown.camera;
        edited.run(ecs::Phase::Extract);
    }
    const renderer::FrameTarget* viewport = app.renderer().renderTarget(app.gameViewTarget());
    REQUIRE(viewport != nullptr);
    REQUIRE_FALSE(edits.packet.debugLines.empty()); // the grid and the tool
    auto& extraction = window.world().resource<scene::RenderExtraction>();
    extraction.targetSize = kSize;
    extraction.renderer = &app.renderer(); // for the viewport's picture, a render target
    window.run(ecs::Phase::Extract);
    REQUIRE(extraction.packet.uiSprites.size() > 50);

    // The edited scene into the viewport's texture, then the window over a cleared output, as the App does.
    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        app.renderer().render(edits.packet, *viewport, commands);
        commands.beginRenderPass(
            {.colorAttachments = {{.texture = snapshot.output().texture, .loadOp = rhi::LoadOp::Clear}}});
        commands.endRenderPass();
        app.renderer().renderUi(extraction.packet, snapshot.output(), commands);
    });
    checkSnapshot("editor_window", image, {.channel = 8, .maxDifferingRatio = 0.03});
}
