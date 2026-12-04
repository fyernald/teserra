#pragma once

// The card screens (#445, #486, #494, #499): a level-up's, a boss chest's, a rune's, a chest's items and the
// relics. What each
// card shows; deals.cpp also deals them (combat.hpp's deal()) and applies the chosen one (gameplay.hpp's
// chooseCard()).

#include <teserra/teserra.hpp>

#include "art.hpp"
#include "gameplay.hpp"

#include <string>

namespace lantern {

/// What one card of the screen on offer shows.
struct CardFace {
    std::string tier;   ///< on its ribbon
    std::string title;  ///< its name
    std::string detail; ///< what it does
    std::string footer; ///< its level, or how long it lasts
    Rarity rarity = Rarity::Common;
    const Art::Image* icon = nullptr;
};

/// Card `index` (below GameState::offer.count) of the screen on offer.
[[nodiscard]] CardFace cardFace(const GameState& state, const Art& art, teserra::usize index);

/// The card a demo takes: the clones if they are offered, else each in turn.
[[nodiscard]] teserra::u32 demoPick(const GameState& state);

/// Whether the screen's reroll could deal anything else.
[[nodiscard]] bool canReroll(const GameState& state);

/// The words above the cards.
[[nodiscard]] std::string dealHeading(const GameState& state);

} // namespace lantern
