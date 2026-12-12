#pragma once

// Lantern Rush's screens on the engine's UI layer (#433, #446): the HUD, the level-up cards and the title,
// pause, game-over and settings menus. Everything works with the mouse, the keyboard or a gamepad on its own.
// Clicks become MenuRequests; main.cpp acts on those that need the App.

#include <teserra/teserra.hpp>

#include "gameplay.hpp"

#include <optional>

namespace lantern {

/// What a button of a menu does.
enum class MenuAction : teserra::u8 {
    Play,
    Resume,
    Retry,
    Title,
    Quit,
    Settings,
    Back,
    Mute,
    Fog,
    Fullscreen,
    Pause,
    Choose,
    Reroll,
    Map,
    Shop,
    Records,
    Lantern,
    Buy
};

struct MenuButton {
    MenuAction action = MenuAction::Play;
    teserra::u32 index = 0; ///< the card, for Choose; the perk, for Buy
};

/// What the menus ask for this frame, a world resource main.cpp reads and clears.
struct MenuRequests {
    bool play = false;
    bool resume = false;
    bool retry = false;
    bool title = false;
    bool pause = false;
    bool quit = false;
    bool volumesChanged = false;
    /// Deal the screen's cards anew.
    bool reroll = false;
    /// The card to apply, once its pick animation ran.
    std::optional<teserra::usize> choose;
};

/// Builds the screens in `level` and adds their systems. Call after buildArena().
void buildHud(teserra::scene::Scene& level, const Art& art);

/// Paints the island's map and adds it to the screens (mapview.cpp). Call after buildHud().
[[nodiscard]] bool buildMapView(teserra::engine::App& app, teserra::scene::Scene& level, const Art& art);

/// Picks card `index` of the level-up, as its keys do: ignored until the cards have arrived.
void pickCard(teserra::ecs::World& world, teserra::usize index);

/// Whether the level-up's cards have arrived and take a pick.
[[nodiscard]] bool cardsReady(const teserra::ecs::World& world);

/// Closes the settings screen, the shop or the records if one is open; false if none was.
bool closeSettings(teserra::ecs::World& world);

/// Shows the settings kept in GameState (volumes) on the settings screen's sliders. Call after loading them.
void showSettings(teserra::ecs::World& world);

} // namespace lantern

TESERRA_COMPONENT(lantern::MenuButton, "LanternMenuButton");
TESERRA_COMPONENT(lantern::MenuRequests, "LanternMenuRequests");
