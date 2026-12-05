// The card screens (#445, #486, #494, #499): what each deals, what its cards show and what choosing one does.
// The rules of the draws are in offer.hpp and items.hpp.

#include "deals.hpp"

#include "combat.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <string_view>

namespace lantern {

namespace ecs = teserra::ecs;
using teserra::usize;

namespace {

bool dealsUpgrades(Deal kind) {
    return kind == Deal::LevelUp || kind == Deal::BossChest || kind == Deal::Rune;
}

// Fills the screen of GameState::deal with new cards.
void drawCards(GameState& state) {
    const auto random = [&state] { return state.random(); };
    switch (state.deal) {
        case Deal::LevelUp:
            state.offer = drawOffer(random, state.upgradeLevels, kLevelWeights, state.lockedCards);
            break;
        case Deal::BossChest:
            state.offer = drawOffer(random, state.upgradeLevels, kBossWeights, state.lockedCards);
            break;
        case Deal::Rune:
            state.offer = drawOwned(state.upgradeLevels, random);
            break;
        case Deal::Relic:
            state.relicCards = drawRelics(random);
            state.offer = {.count = static_cast<teserra::u32>(kRelicChoices)};
            break;
        case Deal::Chest:
            state.itemCards = drawItems(random);
            state.offer = {.count = static_cast<teserra::u32>(kChestChoices)};
            break;
    }
    ++state.offerSerial;
}

// What a demo is offered, for its log.
void logOffer(const GameState& state, const Art& art) {
    std::string line;
    for (u32 i = 0; i < state.offer.count; ++i) {
        const CardFace face = cardFace(state, art, i);
        std::format_to(std::back_inserter(line), "{}{} '{}: {}'", i == 0 ? "" : ", ", face.tier, face.title,
                       face.detail);
    }
    TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush offer at level {}{}: {}", state.level,
                     state.rerolled ? ", rerolled" : "", line);
}

} // namespace

CardFace cardFace(const GameState& state, const Art& art, usize index) {
    if (dealsUpgrades(state.deal)) {
        const Upgrade upgrade = state.offer.choices[index];
        const auto at = static_cast<usize>(upgrade);
        const u32 level = state.upgradeLevels[at] + 1;
        const std::string_view text = upgradeText(upgrade, level);
        const usize colon = text.find(':');
        const Rarity rarity = kUpgrades[at].rarity;
        return {.tier = std::string(kRarities[static_cast<usize>(rarity)].name),
                .title = std::string(text.substr(0, colon)),
                .detail = std::string(colon == std::string_view::npos ? std::string_view{}
                                                                      : text.substr(colon + 2)),
                .footer = std::format("level {}", level),
                .rarity = rarity,
                .icon = &art.icons[at]};
    }
    if (state.deal == Deal::Relic) {
        const Relic relic = state.relicCards[index];
        const RelicSpec& spec = kRelics[static_cast<usize>(relic)];
        // In the order of Relic.
        const std::array<const Art::Image*, kRelicCount> icons{
            &art.icons[static_cast<usize>(Upgrade::Might)],
            &art.icons[static_cast<usize>(Upgrade::Reach)],
            &art.icons[static_cast<usize>(Upgrade::Speed)],
            &art.chest,
            &art.icons[static_cast<usize>(Upgrade::Pierce)],
            &art.icons[static_cast<usize>(Upgrade::BurnTrail)]};
        return {.tier = "Relic",
                .title = std::string(spec.name),
                .detail = std::string(spec.good),
                .footer = std::format("but {}", spec.price),
                .rarity = Rarity::Rare,
                .icon = icons[static_cast<usize>(relic)]};
    }
    const auto at = static_cast<usize>(state.itemCards[index]);
    const ItemSpec& item = kItems[at];
    return {.tier = std::string(
                item.rarity == Rarity::Common ? "Item" : kRarities[static_cast<usize>(item.rarity)].name),
            .title = std::string(item.title),
            .detail = std::string(item.detail),
            .footer = item.seconds > 0.0F ? std::format("for {:.0f} seconds", item.seconds) : "at once",
            .rarity = item.rarity,
            .icon = &art.items[at]};
}

std::string dealHeading(const GameState& state) {
    switch (state.deal) {
        case Deal::BossChest:
            return "Boss chest!  Choose one";
        case Deal::Chest:
            return "A chest!  Take one";
        case Deal::Rune:
            return "A rune!  Raise one";
        case Deal::Relic:
            return "Take a relic";
        case Deal::LevelUp:
            break;
    }
    return std::format("Level {}!  Choose one", state.level);
}

u32 demoPick(const GameState& state) {
    if (state.deal == Deal::Chest) {
        for (u32 i = 0; i < state.offer.count; ++i) {
            if (state.itemCards[i] == Item::Clone) {
                return i;
            }
        }
    }
    return state.offerSerial % state.offer.count;
}

// The screen's cards, and what they set off: a sound by kind and rarity. An epic card's arrival is the HUD's.
void deal(ecs::SystemContext& ctx, GameState& state, Deal kind) {
    state.deal = kind;
    state.rerolled = false;
    state.rerollsLeft = 1 + state.extraRerolls;
    drawCards(state);
    // The demo is offered the clones on every third chest, so it shows them.
    if (state.autoplay && kind == Deal::Chest && state.demoChests++ % 3 == 0 &&
        std::ranges::find(state.itemCards, Item::Clone) == state.itemCards.end()) {
        state.itemCards[0] = Item::Clone;
    }
    state.phase = RoundPhase::LevelUp;
    const Art& art = ctx.resource<const Art>();
    if (kind == Deal::LevelUp) {
        playSound(ctx, state, state.offer.best() == Rarity::Rare ? art.rareOffer : art.levelUp);
    } else if (kind == Deal::Rune || kind == Deal::Relic) {
        playSound(ctx, state, art.rareOffer);
    } else if (kind == Deal::BossChest) {
        playSound(ctx, state, art.epicOffer, 0.8F);
    }
    if (state.autoplay) {
        logOffer(state, art);
    }
}

bool canReroll(const GameState& state) {
    // A rune with no more cards held than it shows would only deal the same ones again.
    return state.deal != Deal::Rune || raisableCards(state.upgradeLevels) > kOfferSize;
}

void rerollCards(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    if (state.phase != RoundPhase::LevelUp || state.rerollsLeft == 0 || !canReroll(state)) {
        return;
    }
    --state.rerollsLeft;
    state.rerolled = true;
    drawCards(state);
    if (state.autoplay) {
        logOffer(state, world.resource<Art>());
    }
}

void chooseCard(ecs::World& world, usize index) {
    GameState& state = world.resource<GameState>();
    if (state.phase != RoundPhase::LevelUp || index >= state.offer.count) {
        return;
    }
    if (dealsUpgrades(state.deal)) {
        applyUpgrade(world, state, state.offer.choices[index]);
    } else if (state.deal == Deal::Relic) {
        takeRelic(world, state, state.relicCards[index]);
    } else {
        state.chosenItem = state.itemCards[index];
    }
    state.phase = RoundPhase::Playing;
}

} // namespace lantern
