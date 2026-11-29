// Demo game (iteration 14, #104, #105): a small top-down game built only on Teserra's public API. Collect
// every coin in the cave, then reach the door; spikes and slimes send you back to the start. A menu, the
// level and a win screen are scenes that the game switches between.
//
//   Enter           start / play again
//   WASD / arrows   move
//   F1              show the colliders
//   M               mute or unmute the music
//   Esc             back to the menu; quit from the menu
//   `               the debug UI, with the engine's stats and the game's own window
//
//   teserra_demo_game                                  until Escape or close
//   teserra_demo_game --frames 600 --hidden-window     smoke run
//   teserra_demo_game --debug-ui                       with the debug UI open
//
// The game renders at 320x180 and is scaled by whole factors to the window. Its art is drawn in code
// (art.cpp, font.cpp), and so are its sounds (sound.cpp); its rules are components and systems
// (gameplay.cpp); its screens are scenes (flow.cpp).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/result.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi/sampler.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#if TESERRA_WITH_DEBUG_UI
#include <teserra/debug_ui/debug_ui.hpp>

#include <imgui.h>
#endif

#include "art.hpp"
#include "flow.hpp"
#include "gameplay.hpp"

#include <utility>
#include <vector>

using namespace teserra;

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    engine::App app{{
        .title = "Teserra demo game",
        .windowSize = {1280, 720},
        .sceneTarget = {.resolution = demo::kResolution,
                        .letterboxColor = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}},
        .spritePass = {.filter = rhi::Filter::Nearest},
        .args = {argc, argv},
    }};
    if (!app.isInitialized()) {
        return 1;
    }

    // The art as a texture asset; the tileset keeps it loaded and marks walls solid.
    const std::vector<std::byte> atlas = demo::drawAtlas();
    rhi::Device& device = app.device();
    const assets::Asset<renderer::Texture> texture =
        app.assets().load<renderer::Texture>("game://atlas", [&] {
            return renderer::Texture::create(device, {demo::kAtlasWidth, demo::kCellSize}, atlas,
                                             rhi::Format::Rgba8Srgb, "Atlas");
        });
    std::vector<scene::TileProperties> properties(demo::CellCount);
    properties[demo::Wall].solid = true;
    const assets::Asset<scene::Tileset> tileset = app.assets().load<scene::Tileset>("game://tileset", [&] {
        return scene::Tileset::grid(
            texture, {.cellSize = {demo::kCellSize, demo::kCellSize}, .count = demo::CellCount},
            std::move(properties));
    });
    if (!tileset.isLoaded()) {
        return 1; // the registry logged why
    }

    demo::Flow flow(app, tileset);

#if TESERRA_WITH_DEBUG_UI
    // The game's own debug window, listed in the debug UI's View menu next to the engine's.
    app.debugUi().addWindow("Game", [&app] {
        scene::Scene* const active = app.scenes().active();
        const demo::GameState* const state =
            active != nullptr ? active->world().tryResource<demo::GameState>() : nullptr;
        if (state == nullptr) {
            ImGui::TextUnformatted("Not in a level");
            return;
        }
        ImGui::Text("Coins: %u / %u", state->coins, state->totalCoins);
        ImGui::Text("Deaths: %u", state->deaths);
        ImGui::Text("Time: %.1f s", static_cast<double>(state->seconds));
        if (const auto* player = active->world().tryGet<teserra::scene::Transform>(state->player)) {
            ImGui::Text("Position: %.2f, %.2f", static_cast<double>(player->position.x),
                        static_cast<double>(player->position.y));
        }
    });
#endif
    const int exitCode = app.run(flow.start(), {.update = [&](engine::App&, f32) { flow.update(); }});
    log::flush();
    return exitCode;
}
