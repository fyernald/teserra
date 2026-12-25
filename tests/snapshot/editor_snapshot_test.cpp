// The editor's window (#1022): the panels of the first design docked in their places, drawn by the ImGui pass
// over an empty scene, with a small scene in the outliner and one entity selected in the inspector. The
// viewport is the window's color here, since no App draws the scene into it. Built with the editor only.

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/debug_ui/imgui_pass.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/scene/scene.hpp>

#include "snapshot.hpp"
#include <catch2/catch_test_macros.hpp>
#include <imgui.h>

#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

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
    constexpr UVec2 kSize{640, 360};
    SnapshotRenderer snapshot(kSize);
    renderer::Renderer& renderer = snapshot.app().renderer();
    auto created = debugui::ImGuiPass::create(snapshot.device());
    REQUIRE(created.has_value());
    debugui::ImGuiPass& pass = **created;
    renderer.addOverlayPass(std::move(created).value());
    const std::unique_ptr<debugui::DebugUi> debugUi = *debugui::DebugUi::create();
    ImGui::SetCurrentContext(debugUi->context());

    scene::Scene edited{"Edited"};
    editor::Document document(edited, snapshot.app().sceneSchema());
    REQUIRE(document.open(kRoom, "room.tscene").has_value());
    const std::array<u64, 1> door{2};
    document.select(std::span<const u64>(door));
    editor::EditorWindow window;
    editor::addStandardActions(window, document);
    editor::addStandardPanels(window);
    // The font ImGui has built in, so the picture does not depend on a file next to the tests.
    REQUIRE(window.prepare(nullptr).has_value());
    // The docks settle in the first frames: the picture is of the third.
    for (int frame = 0; frame < 3; ++frame) {
        debugUi->beginFrame(Vec2{kSize}, Vec2{1.0F}, 1.0F / 60.0F);
        window.draw(document);
        debugUi->endFrame();
    }
    pass.setDrawData(debugUi->drawData());

    renderer::FramePacket packet;
    const Image image = snapshot.render(
        [&](rhi::CommandList& commands) { renderer.render(packet, snapshot.output(), commands); });
    checkSnapshot("editor_window", image, {.channel = 8, .maxDifferingRatio = 0.03});
    ImGui::SetCurrentContext(nullptr);
}
