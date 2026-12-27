#include "hud.hpp"

#include "combat.hpp"
#include "deals.hpp"
#include "reveal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <string>
#include <string_view>

namespace lantern {

namespace {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
using teserra::i16;
using teserra::usize;
using teserra::Vec3;
using teserra::Vec4;

constexpr Color kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
constexpr Color kDim{.r = 0.6F, .g = 0.62F, .b = 0.68F, .a = 1.0F};
constexpr Color kRed{.r = 0.75F, .g = 0.06F, .b = 0.08F, .a = 1.0F};
// The pack's outline color, for text on parchment and buttons, and a faded one.
constexpr Color kInk{.r = 0.013F, .g = 0.019F, .b = 0.048F, .a = 1.0F};
constexpr Color kFaded{.r = 0.13F, .g = 0.1F, .b = 0.09F, .a = 1.0F};

// The nine-slices' borders in texels (make_assets.py cuts them so).
constexpr Vec4 kPanelBorder{28.0F, 28.0F, 28.0F, 28.0F};
constexpr Vec4 kButtonBorder{36.0F, 36.0F, 36.0F, 40.0F};
constexpr Vec4 kRibbonBorder{64.0F, 0.0F, 64.0F, 0.0F};
constexpr f32 kRibbonTexels = 64.0F; ///< a ribbon's height

// The level-up's cards.
constexpr f32 kCardWidth = 250.0F;
constexpr f32 kCardHeight = 320.0F;
constexpr f32 kCardSpacing = 280.0F;
constexpr f32 kCardDrop = -760.0F;   // below the screen
constexpr f32 kEnterSeconds = 0.35F; // one card's way up
constexpr f32 kEnterStagger = 0.09F; // between cards
constexpr f32 kEpicBeat = 0.35F;     // the pause before an epic card arrives
constexpr f32 kHoverLift = 18.0F;
constexpr f32 kHoverScale = 1.06F;
// What the bottom-left row shows, once taken.
constexpr std::array<Upgrade, 16> kWeapons{
    Upgrade::ExtraBolt, Upgrade::Embers,   Upgrade::Pulse, Upgrade::Venom,
    Upgrade::Frost,     Upgrade::Blaze,    Upgrade::Storm, Upgrade::Strike,
    Upgrade::Aura,      Upgrade::Ricochet, Upgrade::Bomb,  Upgrade::BurnTrail,
    Upgrade::Ghost,     Upgrade::Shield,   Upgrade::Orbit, Upgrade::Swarm};
constexpr f32 kPickSeconds = 0.4F;

struct Card {
    ecs::Entity slot;
    ecs::Entity glow;
    ecs::Entity flame; ///< the burning frame of an EPIC card
    ecs::Entity face;
    ecs::Entity ribbon;
    ecs::Entity tier;
    ecs::Entity icon;
    ecs::Entity name;
    ecs::Entity detail;
    ecs::Entity level;
    ecs::Entity key;
};

// The entities the HUD systems write, a world resource.
struct Hud {
    ecs::Entity play;
    ecs::Entity hud;
    /// The loading screen (#506).
    ecs::Entity loading;
    ecs::Entity loadingBar;
    ecs::Entity title;
    ecs::Entity pause;
    ecs::Entity levelUp;
    ecs::Entity gameOver;
    ecs::Entity settings;
    ecs::Entity shop;
    ecs::Entity records;
    ecs::Entity embersText;
    ecs::Entity lanternText;
    ecs::Entity shopEmbers;
    std::array<ecs::Entity, kPerkCount> perkTexts;
    std::array<ecs::Entity, kPerkCount> perkButtons;
    std::array<ecs::Entity, kPerkCount> perkPrices;
    ecs::Entity shopBack;
    ecs::Entity recordsText;
    ecs::Entity recordsBack;
    ecs::Entity healthBar;
    ecs::Entity healthText;
    ecs::Entity xpBar;
    ecs::Entity levelText;
    ecs::Entity timer;
    ecs::Entity kills;
    ecs::Entity boss;
    ecs::Entity bossBar;
    /// The time until the next Goblin Chief, where the boss bar is while no chief lives (#510).
    ecs::Entity countdown;
    ecs::Entity countdownText;
    std::array<ecs::Entity, kWeapons.size()> weapons;
    std::array<ecs::Entity, kWeapons.size()> weaponTexts;
    /// The items that last, with their seconds left.
    /// Fills as the dash becomes ready again.
    ecs::Entity dashBar;
    /// What the sky does and what it gives, while it does (#465).
    ecs::Entity weather;
    ecs::Entity weatherText;
    ecs::Entity omen;
    ecs::Entity omenText;
    std::array<ecs::Entity, kItemCount> buffs;
    std::array<ecs::Entity, kItemCount> buffTexts;
    ecs::Entity heading;
    /// The light turning behind the EPIC card (#491).
    ecs::Entity rays;
    std::array<Card, kOfferSize> cards;
    /// The screen's one reroll, under the cards.
    ecs::Entity reroll;
    ecs::Entity rerollText;
    ecs::Entity overStats;
    ecs::Entity resume;
    ecs::Entity retry;
    ecs::Entity music;
    ecs::Entity effects;
    ecs::Entity muteText;
    ecs::Entity fogText;
    ecs::Entity fullscreenText;
    ecs::Entity pauseButton;
    ecs::Entity wallText;
    ecs::Entity streak;
    ecs::Entity streakText;
    ecs::Entity relic;
    ecs::Entity relicText;
    // The screen shown last frame, to focus a button when it changes.
    int screen = -1;
};

// The level-up's animation state, a world resource.
struct Cards {
    u32 serial = 0;     ///< the offer shown
    f32 time = 0.0F;    ///< real seconds since it appeared
    f32 ready = 0.0F;   ///< when the entrance is over
    f32 epicAt = -1.0F; ///< when the epic card is revealed, or negative
    u32 epicCard = 0;   ///< which card that is
    bool revealed = false;
    int picked = -1;
    f32 pickTime = 0.0F;
    f32 flameSeconds = 0.0F;
    std::array<bool, kOfferSize> lifted{};
};

// --- Building
// -----------------------------------------------------------------------------------------------

struct Builder {
    scene::Scene& level;
    const Art& art;

    ecs::Entity rect(ecs::Entity parent, const scene::UiRect& place) {
        const ecs::Entity entity = level.spawn();
        level.add<scene::UiRect>(entity, place);
        if (!parent.isNull()) {
            scene::setParent(level.world(), entity, parent);
        }
        return entity;
    }
    ecs::Entity image(ecs::Entity parent, const scene::UiRect& place, const Art::Image& texture, Color tint) {
        const ecs::Entity entity = rect(parent, place);
        level.add<scene::SpriteRenderer>(entity, scene::SpriteRenderer{.texture = texture, .tint = tint});
        return entity;
    }
    ecs::Entity sliced(ecs::Entity parent, const scene::UiRect& place, const Art::Image& texture, Vec4 border,
                       f32 unit, Color tint = kWhite) {
        const ecs::Entity entity = image(parent, place, texture, tint);
        level.add<scene::UiNineSlice>(entity, scene::UiNineSlice{.border = border, .unitsPerTexel = unit});
        return entity;
    }
    /// Parchment, for menus and the cards.
    ecs::Entity panel(ecs::Entity parent, const scene::UiRect& place, f32 unit = 0.9F) {
        return sliced(parent, place, art.panel, kPanelBorder, unit);
    }
    /// A ribbon with a title on it.
    ecs::Entity ribbon(ecs::Entity parent, const scene::UiRect& place, const Art::Image& color,
                       std::string text, f32 size) {
        const ecs::Entity entity = sliced(parent, place, color, kRibbonBorder, place.size.y / kRibbonTexels);
        scene::UiRect on = scene::UiRect::filled();
        // The ribbon's face is above its folds.
        on.position = {0.0F, place.size.y * 0.12F};
        label(entity, on, std::move(text), size, kWhite);
        return entity;
    }
    ecs::Entity label(ecs::Entity parent, const scene::UiRect& place, std::string text, f32 size, Color color,
                      Vec2 pivot = {0.5F, 0.5F}) {
        const ecs::Entity entity = rect(parent, place);
        level.add<scene::Text>(
            entity, scene::Text{.text = std::move(text),
                                .size = size,
                                .color = color,
                                .align = pivot.x == 0.5F ? scene::TextAlign::Center : scene::TextAlign::Left,
                                .wrapWidth = place.size.x > 0.0F ? place.size.x : 0.0F,
                                .pivot = pivot});
        return entity;
    }
    // A bar: a dark back, and the fill with its lagging trail over it.
    ecs::Entity bar(ecs::Entity parent, const scene::UiRect& place, Color fill) {
        const ecs::Entity entity =
            image(parent, place, art.white, {.r = 0.01F, .g = 0.02F, .b = 0.03F, .a = 0.85F});
        level.add<scene::UiProgressBar>(entity, scene::UiProgressBar{.fill = fill});
        return entity;
    }
    ecs::Entity button(ecs::Entity parent, const scene::UiRect& place, std::string text, MenuAction action,
                       u32 index = 0) {
        const ecs::Entity entity = sliced(parent, place, art.button, kButtonBorder, 0.5F);
        level.add<scene::UiButton>(
            entity,
            scene::UiButton{.normal = kWhite, .hovered = kWhite, .focused = kWhite, .disabledColor = kDim});
        level.add<MenuButton>(entity, MenuButton{.action = action, .index = index});
        if (!text.empty()) {
            scene::UiRect on = scene::UiRect::filled();
            on.position = {0.0F, 3.0F}; // above the button's lip
            label(entity, on, std::move(text), 28.0F, kInk);
        }
        return entity;
    }
    // A screen covering the output, with a veil behind its menu that takes the mouse.
    ecs::Entity screen(f32 veil, i16 layer) {
        scene::UiRect place = scene::UiRect::filled();
        place.layer = layer;
        place.blocksInput = veil > 0.0F;
        const ecs::Entity entity = rect({}, place);
        if (veil > 0.0F) {
            level.add<scene::SpriteRenderer>(
                entity, scene::SpriteRenderer{.texture = art.white,
                                              .tint = {.r = 0.004F, .g = 0.002F, .b = 0.01F, .a = veil}});
        }
        return entity;
    }
};

scene::UiRect centered(Vec2 position, Vec2 size) {
    return {.position = position, .size = size};
}

// The card screen's own things draw this far over the light behind an EPIC card (#491).
constexpr teserra::i16 kOverRays = 2;

// Where the card at `index` of `count` rests on the card screen, the row centered.
Vec2 cardPlace(u32 index, u32 count = kOfferSize) {
    const f32 middle = (static_cast<f32>(count) - 1.0F) * 0.5F;
    return {(static_cast<f32>(index) - middle) * kCardSpacing, -30.0F};
}

void buildCards(Builder& build, Hud& hud) {
    // Built first, so that everything else on the screen draws over it.
    hud.rays = build.image(hud.levelUp, centered(cardPlace(1), {620.0F, 620.0F}), build.art.rays, kWhite);
    build.level.add<scene::Transform>(hud.rays);
    build.level.world().get<scene::SpriteRenderer>(hud.rays).blend = scene::SpriteBlend::Additive;
    build.level.world().get<scene::UiRect>(hud.rays).visible = false;
    const ecs::Entity banner = build.sliced(hud.levelUp, centered({0.0F, 245.0F}, {640.0F, 86.0F}),
                                            build.art.ribbonBlue, kRibbonBorder, 86.0F / kRibbonTexels);
    build.level.world().get<scene::UiRect>(banner).layer = kOverRays;
    hud.heading = build.label(banner, centered({0.0F, 10.0F}, {560.0F, 50.0F}), "", 36.0F, kWhite);
    hud.reroll =
        build.button(hud.levelUp, centered({0.0F, -248.0F}, {300.0F, 60.0F}), "", MenuAction::Reroll);
    build.level.world().get<scene::UiRect>(hud.reroll).layer = kOverRays;
    hud.rerollText = build.label(hud.reroll, centered({0.0F, 3.0F}, {280.0F, 40.0F}), "", 24.0F, kInk);
    for (u32 i = 0; i < kOfferSize; ++i) {
        Card& card = hud.cards[i];
        // The slot moves (entrance, lift, pick); the glow and the face ride on it.
        card.slot = build.rect(hud.levelUp, centered(cardPlace(i), {kCardWidth, kCardHeight}));
        build.level.add<scene::Transform>(card.slot);
        build.level.world().get<scene::UiRect>(card.slot).layer = kOverRays;
        card.glow = build.image(card.slot, centered({}, {kCardWidth * 1.9F, kCardHeight * 1.6F}),
                                build.art.cardGlow, kWhite);
        build.level.world().get<scene::SpriteRenderer>(card.glow).blend = scene::SpriteBlend::Additive;
        // The burning frame reaches farthest above the card; the material's parameters give the card in it.
        card.flame =
            build.image(card.slot, centered({0.0F, 12.0F}, {kCardWidth + 48.0F, kCardHeight + 80.0F}),
                        build.art.white, kWhite);
        build.level.world().get<scene::SpriteRenderer>(card.flame).material = build.art.cardFlame;
        scene::UiRect faceRect = scene::UiRect::filled();
        faceRect.layer = 1;
        card.face = build.panel(card.slot, faceRect);
        build.level.add<scene::UiButton>(card.face, scene::UiButton{.normal = kWhite,
                                                                    .hovered = kWhite,
                                                                    .pressed = kDim,
                                                                    .focused = kWhite,
                                                                    .disabledColor = kWhite});
        build.level.add<MenuButton>(card.face, MenuButton{.action = MenuAction::Choose, .index = i});
        card.ribbon = build.sliced(card.face, centered({0.0F, 140.0F}, {kCardWidth + 20.0F, 58.0F}),
                                   build.art.ribbonBlue, kRibbonBorder, 58.0F / kRibbonTexels);
        card.tier = build.label(card.ribbon, centered({0.0F, 7.0F}, {160.0F, 30.0F}), "", 24.0F, kWhite);
        card.icon = build.image(card.face, centered({0.0F, 55.0F}, {96.0F, 96.0F}), build.art.panel, kWhite);
        card.name = build.label(card.face, centered({0.0F, -30.0F}, {230.0F, 60.0F}), "", 26.0F, kInk);
        card.detail = build.label(card.face, centered({0.0F, -90.0F}, {210.0F, 60.0F}), "", 19.0F, kFaded);
        card.level = build.label(card.face, centered({0.0F, -132.0F}, {220.0F, 24.0F}), "", 18.0F, kFaded);
        card.key = build.label(card.face, centered({-100.0F, 90.0F}, {30.0F, 30.0F}),
                               std::format("{}", i + 1), 20.0F, kFaded);
    }
}

void buildScreens(Builder& build, Hud& hud) {
    // The HUD: health, XP and the level on parchment, top left.
    hud.hud = build.screen(0.0F, 0);
    const ecs::Entity status =
        build.panel(hud.hud, scene::UiRect::anchored({0.0F, 1.0F}, {12.0F, -12.0F}, {336.0F, 100.0F}), 0.6F);
    hud.healthBar =
        build.bar(status, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -16.0F}, {300.0F, 26.0F}), kRed);
    hud.healthText = build.label(hud.healthBar, scene::UiRect::filled(), "", 18.0F, kWhite);
    hud.xpBar = build.bar(status, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -46.0F}, {300.0F, 14.0F}),
                          {.r = 0.8F, .g = 0.55F, .b = 0.05F, .a = 1.0F});
    hud.levelText =
        build.label(status, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -66.0F}, {300.0F, 24.0F}), "", 20.0F,
                    kInk, {0.0F, 0.5F});
    hud.dashBar = build.bar(status, scene::UiRect::anchored({1.0F, 1.0F}, {-18.0F, -72.0F}, {110.0F, 10.0F}),
                            {.r = 0.35F, .g = 0.75F, .b = 1.0F, .a = 1.0F});
    // The round's time on a ribbon, top middle.
    const ecs::Entity clock =
        build.sliced(hud.hud, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -8.0F}, {210.0F, 56.0F}),
                     build.art.ribbonBlue, kRibbonBorder, 56.0F / kRibbonTexels);
    hud.timer = build.label(clock, centered({0.0F, 7.0F}, {160.0F, 36.0F}), "", 30.0F, kWhite);
    const ecs::Entity score =
        build.panel(hud.hud, scene::UiRect::anchored({1.0F, 1.0F}, {-76.0F, -12.0F}, {210.0F, 48.0F}), 0.5F);
    hud.kills = build.label(score, scene::UiRect::filled(), "", 21.0F, kInk);
    hud.pauseButton =
        build.image(hud.hud, scene::UiRect::anchored({1.0F, 1.0F}, {-12.0F, -8.0F}, {56.0F, 56.0F}),
                    build.art.pause, kWhite);
    build.level.add<scene::UiButton>(hud.pauseButton,
                                     scene::UiButton{.normal = kWhite, .hovered = kWhite, .focused = kWhite});
    build.level.add<MenuButton>(hud.pauseButton, MenuButton{.action = MenuAction::Pause});
    // The map for a game played with the mouse alone (#495): a click pins it, another puts it away.
    build.button(hud.hud, scene::UiRect::anchored({1.0F, 1.0F}, {-12.0F, -72.0F}, {96.0F, 48.0F}), "Map",
                 MenuAction::Map);
    // The trail wall (#496): ready, or how long until it is.
    const ecs::Entity wall =
        build.panel(hud.hud, scene::UiRect::anchored({1.0F, 1.0F}, {-12.0F, -128.0F}, {180.0F, 38.0F}), 0.4F);
    hud.wallText = build.label(wall, scene::UiRect::filled(), "", 17.0F, kInk);
    // The kill streak, and the frenzy (#500), under it.
    hud.streak =
        build.panel(hud.hud, scene::UiRect::anchored({1.0F, 1.0F}, {-12.0F, -172.0F}, {180.0F, 38.0F}), 0.4F);
    hud.streakText = build.label(hud.streak, scene::UiRect::filled(), "", 18.0F, kInk);
    // The relic taken (#499), under the items in effect.
    hud.relic =
        build.panel(hud.hud, scene::UiRect::anchored({0.0F, 1.0F}, {12.0F, -184.0F}, {208.0F, 38.0F}), 0.4F);
    hud.relicText = build.label(hud.relic, scene::UiRect::filled(), "", 17.0F, kInk);
    hud.boss = build.rect(hud.hud, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -68.0F}, {520.0F, 66.0F}));
    build.ribbon(hud.boss, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, 0.0F}, {280.0F, 44.0F}),
                 build.art.ribbonRed, "Goblin Chief", 20.0F);
    hud.bossBar =
        build.bar(hud.boss, scene::UiRect::anchored({0.5F, 0.0F}, {0.0F, 0.0F}, {520.0F, 16.0F}), kRed);
    hud.countdown =
        build.panel(hud.hud, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -68.0F}, {250.0F, 32.0F}), 0.5F);
    hud.countdownText = build.label(hud.countdown, scene::UiRect::filled(), "", 19.0F, kInk);
    hud.weather =
        build.panel(hud.hud, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -140.0F}, {540.0F, 34.0F}), 0.55F);
    hud.weatherText = build.label(hud.weather, scene::UiRect::filled(), "", 19.0F, kInk);
    // What the island is about to throw at the bearer (#498).
    hud.omen = build.sliced(hud.hud, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -180.0F}, {460.0F, 50.0F}),
                            build.art.ribbonYellow, kRibbonBorder, 50.0F / kRibbonTexels);
    hud.omenText = build.label(hud.omen, centered({0.0F, 6.0F}, {420.0F, 34.0F}), "", 23.0F, kInk);
    // The weapons and their levels, bottom left; updateHud() lines up the ones the bearer has.
    for (usize i = 0; i < kWeapons.size(); ++i) {
        hud.weapons[i] =
            build.panel(hud.hud, scene::UiRect::anchored({0.0F, 0.0F}, {12.0F, 12.0F}, {58.0F, 58.0F}), 0.5F);
        build.image(hud.weapons[i], centered({}, {44.0F, 44.0F}),
                    build.art.icons[static_cast<usize>(kWeapons[i])], kWhite);
        hud.weaponTexts[i] =
            build.label(hud.weapons[i], scene::UiRect::anchored({1.0F, 0.0F}, {0.0F, 0.0F}, {26.0F, 22.0F}),
                        "", 20.0F, kInk);
    }

    // The items that last, under the health, with their seconds left.
    for (usize i = 0; i < kItemCount; ++i) {
        hud.buffs[i] = build.panel(
            hud.hud, scene::UiRect::anchored({0.0F, 1.0F}, {12.0F, -118.0F}, {58.0F, 58.0F}), 0.5F);
        build.image(hud.buffs[i], centered({}, {40.0F, 40.0F}), build.art.items[i], kWhite);
        hud.buffTexts[i] =
            build.label(hud.buffs[i], scene::UiRect::anchored({1.0F, 0.0F}, {0.0F, 0.0F}, {30.0F, 22.0F}), "",
                        20.0F, kInk);
    }

    // Title.
    hud.title = build.screen(0.15F, 10);
    build.ribbon(hud.title, centered({0.0F, 215.0F}, {720.0F, 130.0F}), build.art.ribbonBlue, "LANTERN RUSH",
                 62.0F);
    const ecs::Entity story = build.panel(hud.title, centered({0.0F, 100.0F}, {640.0F, 90.0F}));
    build.label(story, centered({}, {610.0F, 60.0F}),
                "The goblins are coming for the island. Hold them off!\n"
                "Move with WASD, the stick or by holding the mouse.",
                21.0F, kInk);
    // Below the middle, so the archer shows between the story and the buttons.
    const ecs::Entity menu = build.panel(hud.title, centered({0.0F, -190.0F}, {640.0F, 260.0F}));
    hud.play = build.button(menu, centered({-150.0F, 75.0F}, {280.0F, 64.0F}), "Play", MenuAction::Play);
    build.button(menu, centered({-150.0F, 0.0F}, {280.0F, 64.0F}), "Shop", MenuAction::Shop);
    build.button(menu, centered({-150.0F, -75.0F}, {280.0F, 64.0F}), "Records", MenuAction::Records);
    build.button(menu, centered({150.0F, 75.0F}, {280.0F, 64.0F}), "Settings", MenuAction::Settings);
    const ecs::Entity lantern =
        build.button(menu, centered({150.0F, 0.0F}, {280.0F, 64.0F}), "", MenuAction::Lantern);
    hud.lanternText = build.label(lantern, centered({0.0F, 3.0F}, {250.0F, 32.0F}), "", 24.0F, kInk);
    build.button(menu, centered({150.0F, -75.0F}, {280.0F, 64.0F}), "Quit", MenuAction::Quit);
    hud.embersText = build.label(hud.title, centered({0.0F, -343.0F}, {400.0F, 30.0F}), "", 24.0F, kWhite);

    // Loading, while the pools are built.
    hud.loading = build.screen(0.5F, 10);
    build.ribbon(hud.loading, centered({0.0F, 40.0F}, {420.0F, 92.0F}), build.art.ribbonBlue, "Loading",
                 44.0F);
    hud.loadingBar = build.bar(hud.loading, centered({0.0F, -50.0F}, {420.0F, 26.0F}),
                               {.r = 0.8F, .g = 0.55F, .b = 0.05F, .a = 1.0F});

    // Pause.
    hud.pause = build.screen(0.5F, 10);
    build.ribbon(hud.pause, centered({0.0F, 175.0F}, {420.0F, 92.0F}), build.art.ribbonBlue, "Paused", 44.0F);
    const ecs::Entity paused = build.panel(hud.pause, centered({0.0F, -60.0F}, {340.0F, 335.0F}));
    hud.resume =
        build.button(paused, centered({0.0F, 112.0F}, {280.0F, 64.0F}), "Resume", MenuAction::Resume);
    build.button(paused, centered({0.0F, 37.0F}, {280.0F, 64.0F}), "Settings", MenuAction::Settings);
    build.button(paused, centered({0.0F, -38.0F}, {280.0F, 64.0F}), "Title", MenuAction::Title);
    build.button(paused, centered({0.0F, -113.0F}, {280.0F, 64.0F}), "Quit", MenuAction::Quit);

    // Game over.
    hud.gameOver = build.screen(0.55F, 10);
    build.ribbon(hud.gameOver, centered({0.0F, 215.0F}, {660.0F, 110.0F}), build.art.ribbonRed,
                 "The goblins won", 46.0F);
    const ecs::Entity tally = build.panel(hud.gameOver, centered({0.0F, 92.0F}, {700.0F, 136.0F}));
    hud.overStats = build.label(tally, centered({}, {660.0F, 104.0F}), "", 22.0F, kInk);
    const ecs::Entity again = build.panel(hud.gameOver, centered({0.0F, -110.0F}, {340.0F, 260.0F}));
    hud.retry = build.button(again, centered({0.0F, 75.0F}, {280.0F, 64.0F}), "Try again", MenuAction::Retry);
    build.button(again, centered({0.0F, 0.0F}, {280.0F, 64.0F}), "Title", MenuAction::Title);
    build.button(again, centered({0.0F, -75.0F}, {280.0F, 64.0F}), "Quit", MenuAction::Quit);

    // Settings, over the title or the pause screen.
    hud.settings = build.screen(0.8F, 20);
    build.ribbon(hud.settings, centered({0.0F, 205.0F}, {460.0F, 92.0F}), build.art.ribbonBlue, "Settings",
                 42.0F);
    const ecs::Entity options = build.panel(hud.settings, centered({0.0F, -50.0F}, {640.0F, 360.0F}));
    const auto slider = [&](f32 y, std::string_view name, f32 value) {
        build.label(options, centered({-200.0F, y}, {160.0F, 30.0F}), std::string(name), 24.0F, kInk);
        const ecs::Entity entity =
            build.image(options, centered({60.0F, y}, {340.0F, 22.0F}), build.art.white,
                        {.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F});
        build.level.add<scene::UiButton>(
            entity, scene::UiButton{.normal = {.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F},
                                    .hovered = {.r = 0.07F, .g = 0.2F, .b = 0.22F, .a = 1.0F},
                                    .pressed = {.r = 0.07F, .g = 0.2F, .b = 0.22F, .a = 1.0F},
                                    .focused = {.r = 0.1F, .g = 0.33F, .b = 0.36F, .a = 1.0F}});
        build.level.add<scene::UiSlider>(entity, scene::UiSlider{.value = value, .step = 0.1F});
        return entity;
    };
    hud.music = slider(115.0F, "Music", 0.7F);
    hud.effects = slider(55.0F, "Effects", 1.0F);
    const ecs::Entity mute =
        build.button(options, centered({-205.0F, -30.0F}, {190.0F, 64.0F}), "", MenuAction::Mute);
    hud.muteText = build.label(mute, centered({0.0F, 3.0F}, {170.0F, 32.0F}), "Mute", 28.0F, kInk);
    const ecs::Entity fog =
        build.button(options, centered({0.0F, -30.0F}, {190.0F, 64.0F}), "", MenuAction::Fog);
    hud.fogText = build.label(fog, centered({0.0F, 3.0F}, {170.0F, 32.0F}), "", 28.0F, kInk);
    const ecs::Entity fullscreen =
        build.button(options, centered({205.0F, -30.0F}, {190.0F, 64.0F}), "", MenuAction::Fullscreen);
    hud.fullscreenText = build.label(fullscreen, centered({0.0F, 3.0F}, {176.0F, 32.0F}), "", 24.0F, kInk);
    build.button(options, centered({0.0F, -115.0F}, {280.0F, 64.0F}), "Back", MenuAction::Back);

    // The shop (#443), over the title: embers buy perks that every round starts with.
    hud.shop = build.screen(0.8F, 20);
    build.ribbon(hud.shop, centered({0.0F, 245.0F}, {460.0F, 92.0F}), build.art.ribbonBlue, "Shop", 42.0F);
    const ecs::Entity stock = build.panel(hud.shop, centered({0.0F, -30.0F}, {760.0F, 420.0F}));
    hud.shopEmbers = build.label(stock, centered({0.0F, 170.0F}, {600.0F, 36.0F}), "", 28.0F, kInk);
    for (usize i = 0; i < kPerkCount; ++i) {
        const f32 y = 90.0F - (static_cast<f32>(i) * 80.0F);
        hud.perkTexts[i] = build.label(stock, centered({-110.0F, y}, {460.0F, 64.0F}), "", 22.0F, kInk);
        hud.perkButtons[i] = build.button(stock, centered({250.0F, y}, {200.0F, 64.0F}), "", MenuAction::Buy,
                                          static_cast<u32>(i));
        hud.perkPrices[i] =
            build.label(hud.perkButtons[i], centered({0.0F, 3.0F}, {180.0F, 32.0F}), "", 26.0F, kInk);
    }
    hud.shopBack = build.button(stock, centered({0.0F, -165.0F}, {280.0F, 64.0F}), "Back", MenuAction::Back);

    // The records (#443), over the title.
    hud.records = build.screen(0.8F, 20);
    build.ribbon(hud.records, centered({0.0F, 245.0F}, {460.0F, 92.0F}), build.art.ribbonBlue, "Records",
                 42.0F);
    const ecs::Entity book = build.panel(hud.records, centered({0.0F, -30.0F}, {820.0F, 420.0F}));
    hud.recordsText = build.label(book, centered({0.0F, 40.0F}, {760.0F, 290.0F}), "", 22.0F, kInk);
    hud.recordsBack =
        build.button(book, centered({0.0F, -165.0F}, {280.0F, 64.0F}), "Back", MenuAction::Back);

    // The level-up: its flash first, then the veil and the cards.
    hud.levelUp = build.screen(0.5F, 5);
    buildCards(build, hud);
}

// --- Systems
// ------------------------------------------------------------------------------------------------

void setText(ecs::SystemContext& ctx, ecs::Entity entity, std::string value) {
    if (scene::Text* text = ctx.tryGet<scene::Text>(entity)) {
        text->text = std::move(value);
    }
}

void setVisible(ecs::SystemContext& ctx, ecs::Entity entity, bool visible) {
    if (scene::UiRect* rect = ctx.tryGet<scene::UiRect>(entity)) {
        rect->visible = visible;
    }
}

// Clicks become requests; the cards' picks go through pickCard().
void menuActions(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    MenuRequests& requests = ctx.resource<MenuRequests>();
    Cards& cards = ctx.resource<Cards>();
    ctx.readEvents<scene::UiClicked>([&](const scene::UiClicked& click) {
        const MenuButton* button = ctx.tryGet<const MenuButton>(click.entity);
        if (button == nullptr) {
            return;
        }
        switch (button->action) {
            case MenuAction::Play:
                requests.play = true;
                break;
            case MenuAction::Resume:
                requests.resume = true;
                break;
            case MenuAction::Retry:
                requests.retry = true;
                break;
            case MenuAction::Title:
                requests.title = true;
                break;
            case MenuAction::Quit:
                requests.quit = true;
                break;
            case MenuAction::Settings:
                state.settingsOpen = true;
                break;
            case MenuAction::Back:
                state.settingsOpen = false;
                state.shopOpen = false;
                state.recordsOpen = false;
                break;
            case MenuAction::Shop:
                state.shopOpen = true;
                break;
            case MenuAction::Records:
                state.recordsOpen = true;
                break;
            case MenuAction::Lantern: {
                Progress& progress = ctx.resource<Progress>();
                progress.lantern = nextLantern(progress);
                progress.dirty = true;
                state.lantern = progress.lantern;
                break;
            }
            case MenuAction::Buy:
                if (button->index < kPerkCount) {
                    static_cast<void>(buyPerk(ctx.resource<Progress>(), static_cast<Perk>(button->index)));
                }
                break;
            case MenuAction::Mute:
                state.muted = !state.muted;
                requests.volumesChanged = true;
                break;
            case MenuAction::Fog:
                state.fog = !state.fog;
                break;
            case MenuAction::Fullscreen:
                state.fullscreen = !state.fullscreen;
                break;
            case MenuAction::Pause:
                requests.pause = true;
                break;
            case MenuAction::Reroll:
                requests.reroll = true;
                break;
            case MenuAction::Map:
                state.mapPinned = !state.mapPinned;
                break;
            case MenuAction::Choose:
                if (state.phase == RoundPhase::LevelUp && cards.time >= cards.ready && cards.picked < 0 &&
                    button->index < state.offer.count) {
                    cards.picked = static_cast<int>(button->index);
                    cards.pickTime = 0.0F;
                }
                break;
        }
    });
    ctx.readEvents<scene::UiValueChanged>([&](const scene::UiValueChanged& change) {
        const Hud& hud = ctx.resource<const Hud>();
        if (change.entity == hud.music) {
            state.musicVolume = change.value;
            requests.volumesChanged = true;
        } else if (change.entity == hud.effects) {
            state.effectsVolume = change.value;
            requests.volumesChanged = true;
        }
    });
}

// Which screen shows, and which button the keyboard and gamepad start on.
void showScreens(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    Hud& hud = ctx.resource<Hud>();
    const bool settings = state.settingsOpen;
    const bool shop = state.shopOpen && state.phase == RoundPhase::Title;
    const bool records = state.recordsOpen && state.phase == RoundPhase::Title;
    const bool over = settings || shop || records;
    setVisible(ctx, hud.hud, state.phase != RoundPhase::Title && state.phase != RoundPhase::Loading);
    setVisible(ctx, hud.loading, state.phase == RoundPhase::Loading);
    setVisible(ctx, hud.title, state.phase == RoundPhase::Title && !over);
    setVisible(ctx, hud.pause, state.phase == RoundPhase::Paused && !settings);
    setVisible(ctx, hud.gameOver, state.phase == RoundPhase::GameOver);
    setVisible(ctx, hud.settings, settings);
    setVisible(ctx, hud.shop, shop);
    setVisible(ctx, hud.records, records);
    setVisible(ctx, hud.levelUp, state.phase == RoundPhase::LevelUp);

    scene::UiFocus& focus = ctx.resource<scene::UiFocus>();
    const int screen = settings ? 100 : (shop ? 101 : (records ? 102 : static_cast<int>(state.phase)));
    if (screen != hud.screen) {
        hud.screen = screen;
        if (settings) {
            focus.focused = hud.music;
        } else if (shop) {
            focus.focused = hud.shopBack;
        } else if (records) {
            focus.focused = hud.recordsBack;
        } else if (state.phase == RoundPhase::Title) {
            focus.focused = hud.play;
        } else if (state.phase == RoundPhase::Paused) {
            focus.focused = hud.resume;
        } else if (state.phase == RoundPhase::GameOver) {
            focus.focused = hud.retry;
        } else {
            focus.focused = {};
        }
    }
    if (state.phase == RoundPhase::Playing) {
        focus.focused = {}; // confirm never presses the pause button by accident
    }
}

// "6:32", or "2h 05m" past an hour.
std::string clockText(teserra::f64 seconds) {
    const int total = static_cast<int>(std::max(seconds, 0.0));
    return total >= 3600 ? std::format("{}h {:02}m", total / 3600, (total % 3600) / 60)
                         : std::format("{}:{:02}", total / 60, total % 60);
}

// The records screen (#443): the bests, the totals, the cards that felled the most and the goals.
std::string recordsText(const Progress& progress) {
    const Records& records = progress.records;
    std::string text =
        std::format("Best round: {} with {} goblins down at most\n"
                    "Rounds played: {}, {} in all\n"
                    "Goblins felled: {}, Goblin Chiefs banished: {}\n",
                    clockText(static_cast<teserra::f64>(records.bestSeconds)), records.mostKills,
                    records.rounds, clockText(records.totalSeconds), records.totalKills, records.chiefs);
    std::array<usize, kUpgradeCount> order{};
    for (usize i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    constexpr usize kShown = 3;
    std::partial_sort(order.begin(), order.begin() + kShown, order.end(),
                      [&](usize a, usize b) { return records.weaponKills[a] > records.weaponKills[b]; });
    text += "Most goblins felled by:";
    bool any = false;
    for (usize i = 0; i < kShown; ++i) {
        if (records.weaponKills[order[i]] > 0) {
            text += std::format("{} {} {}", any ? "," : "", cardName(static_cast<Upgrade>(order[i])),
                                records.weaponKills[order[i]]);
            any = true;
        }
    }
    text += any ? "\n\nGoals:\n" : " nothing yet\n\nGoals:\n";
    for (usize i = 0; i < kMilestoneCount; ++i) {
        text += std::format("{} {}: the {} card and the {} lantern\n", progress.reached[i] ? "[x]" : "[ ]",
                            kMilestones[i].goal, cardName(kMilestones[i].card), kMilestones[i].lantern);
    }
    return text;
}

// The game-over screen's tally: the round, the embers it gave and what it unlocked (#443).
std::string overText(const GameState& state) {
    std::string text = std::format(
        "You lasted {} seconds and felled {} goblins.\nBest this session: {} seconds, {} goblins.",
        static_cast<int>(state.seconds), state.kills, static_cast<int>(state.bestSeconds), state.bestKills);
    if (!state.scored) {
        return text;
    }
    text += std::format("\n+{} embers", state.report.embers);
    if (state.report.bestTime || state.report.mostKills) {
        text += state.report.bestTime ? ", your longest round" : ", your most goblins";
    }
    for (usize i = 0; i < kMilestoneCount; ++i) {
        if (state.report.unlocked[i]) {
            text += std::format("\nUnlocked: the {} card and the {} lantern!", cardName(kMilestones[i].card),
                                kMilestones[i].lantern);
        }
    }
    return text;
}

void updateHud(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const Hud& hud = ctx.resource<const Hud>();
    if (scene::UiProgressBar* loading = ctx.tryGet<scene::UiProgressBar>(hud.loadingBar)) {
        loading->value = ctx.resource<const Pools>().progress();
    }
    if (scene::UiProgressBar* health = ctx.tryGet<scene::UiProgressBar>(hud.healthBar)) {
        health->value = state.health / state.maxHealth;
    }
    setText(ctx, hud.healthText, std::format("{:.0f} / {:.0f}", std::ceil(state.health), state.maxHealth));
    setText(ctx, hud.wallText,
            state.wallWait > 0.0F ? std::format("Wall in {:.0f} s", std::ceil(state.wallWait))
                                  : std::string("Wall ready"));
    if (scene::UiProgressBar* xp = ctx.tryGet<scene::UiProgressBar>(hud.xpBar)) {
        xp->value = static_cast<f32>(state.xp) / static_cast<f32>(state.xpForNextLevel());
    }
    setText(ctx, hud.levelText, std::format("Level {}", state.level));
    if (scene::UiProgressBar* dash = ctx.tryGet<scene::UiProgressBar>(hud.dashBar)) {
        dash->value = 1.0F - (state.dash.wait / balance::kDashWaitSeconds);
    }
    const int seconds = static_cast<int>(state.seconds);
    setText(ctx, hud.timer, std::format("{:02}:{:02}", seconds / 60, seconds % 60));
    setText(ctx, hud.kills, std::format("{} goblins down", state.kills));

    const Enemy* lord = state.lord == ecs::Entity{} ? nullptr : ctx.tryGet<const Enemy>(state.lord);
    setVisible(ctx, hud.boss, lord != nullptr);
    // While no chief lives, the time until the next one takes the boss bar's place.
    setVisible(ctx, hud.countdown, lord == nullptr);
    if (lord == nullptr) {
        const f32 left = balance::chiefDueIn(state.seconds, state.nextLordSeconds);
        if (left > 0.0F) {
            const u32 shown = balance::countdownSeconds(left);
            setText(ctx, hud.countdownText, std::format("Chief in {}:{:02}", shown / 60, shown % 60));
        } else {
            setText(ctx, hud.countdownText, "A Goblin Chief is coming");
        }
    }
    if (lord != nullptr) {
        if (scene::UiProgressBar* bar = ctx.tryGet<scene::UiProgressBar>(hud.bossBar)) {
            bar->value = std::max(lord->health, 0.0F) / lord->maxHealth;
        }
    }

    const bool frenzied = state.streak.frenzied();
    setVisible(ctx, hud.streak, frenzied || state.streak.kills >= balance::kStreakShown);
    setText(ctx, hud.streakText,
            frenzied ? std::format("FRENZY!  {:.0f} s", std::ceil(state.streak.frenzy))
                     : std::format("{} in a row", state.streak.kills));
    setVisible(ctx, hud.relic, state.relic.has_value());
    if (state.relic) {
        setText(ctx, hud.relicText, std::string(kRelics[static_cast<usize>(*state.relic)].name));
    }
    setVisible(ctx, hud.omen, state.bannerLeft > 0.0F);
    if (state.bannerLeft > 0.0F) {
        setText(ctx, hud.omenText, std::string(state.banner));
    }
    setVisible(ctx, hud.weather, state.sky.now != Weather::Clear);
    if (state.sky.now != Weather::Clear) {
        const WeatherSpec& spec = kWeathers[static_cast<usize>(state.sky.now)];
        setText(ctx, hud.weatherText, std::format("{} - {}", spec.arrives, spec.boon));
    }

    f32 along = 12.0F;
    for (usize i = 0; i < kWeapons.size(); ++i) {
        const u32 level = state.taken(kWeapons[i]);
        setVisible(ctx, hud.weapons[i], level > 0);
        // A shield that is down shows the seconds until it is back (#518), the level otherwise.
        const bool down = kWeapons[i] == Upgrade::Shield && state.shieldWait > 0.0F;
        setText(ctx, hud.weaponTexts[i],
                down ? std::format("{:.0f}s", std::ceil(state.shieldWait)) : std::format("{}", level));
        if (scene::UiRect* rect = ctx.tryGet<scene::UiRect>(hud.weapons[i]); rect != nullptr && level > 0) {
            rect->position.x = along;
            along += 62.0F;
        }
    }
    f32 next = 12.0F;
    for (usize i = 0; i < kItemCount; ++i) {
        const f32 left = state.buffs.left[i];
        setVisible(ctx, hud.buffs[i], left > 0.0F);
        setText(ctx, hud.buffTexts[i], std::format("{:.0f}", std::ceil(left)));
        if (scene::UiRect* rect = ctx.tryGet<scene::UiRect>(hud.buffs[i]); rect != nullptr && left > 0.0F) {
            rect->position.x = next;
            next += 62.0F;
        }
    }
    const Progress& progress = ctx.resource<const Progress>();
    if (state.phase == RoundPhase::GameOver) {
        setText(ctx, hud.overStats, overText(state));
    }
    if (state.phase == RoundPhase::Title) {
        setText(ctx, hud.embersText, std::format("Embers: {}", progress.embers));
        setText(ctx, hud.lanternText, std::format("Lantern: {}", lanternName(progress.lantern)));
        if (state.shopOpen) {
            setText(ctx, hud.shopEmbers, std::format("Embers: {}", progress.embers));
            for (usize i = 0; i < kPerkCount; ++i) {
                const PerkSpec& spec = kPerks[i];
                const u32 level = progress.perks[i];
                const u32 price = perkPrice(static_cast<Perk>(i), level);
                setText(ctx, hud.perkTexts[i],
                        std::format("{}  {}/{}\n{}", spec.name, level, spec.maxLevel, spec.detail));
                setText(ctx, hud.perkPrices[i],
                        price == 0 ? std::string("Maxed") : std::format("{} embers", price));
                if (scene::UiButton* buy = ctx.tryGet<scene::UiButton>(hud.perkButtons[i])) {
                    buy->disabled = price == 0 || progress.embers < price;
                }
            }
        }
        if (state.recordsOpen) {
            setText(ctx, hud.recordsText, recordsText(progress));
        }
    }
    setText(ctx, hud.muteText, state.muted ? "Unmute" : "Mute");
    setText(ctx, hud.fogText, state.fog ? "Fog: on" : "Fog: off");
    setText(ctx, hud.fullscreenText, state.fullscreen ? "Fullscreen" : "Windowed");
}

// Fills the cards with the new offer and sends them up from below, the epic ones last.
void dealCards(ecs::SystemContext& ctx, GameState& state, const Hud& hud, Cards& cards) {
    const Art& art = ctx.resource<const Art>();
    cards = Cards{.serial = state.offerSerial};
    setText(ctx, hud.heading, dealHeading(state));
    // The common and rare cards come first, then, after a beat, the epic ones.
    u32 order = 0;
    std::array<f32, kOfferSize> delays{};
    for (int epicPass = 0; epicPass < 2; ++epicPass) {
        for (u32 i = 0; i < state.offer.count; ++i) {
            const bool epic = cardFace(state, art, i).rarity == Rarity::Epic;
            if (epic != (epicPass == 1)) {
                continue;
            }
            delays[i] = (static_cast<f32>(order++) * kEnterStagger) + (epic ? kEpicBeat : 0.0F);
            if (epic && cards.epicAt < 0.0F) {
                cards.epicAt = delays[i] + (kEnterSeconds * 0.5F);
                cards.epicCard = i;
            }
        }
    }
    for (u32 i = 0; i < kOfferSize; ++i) {
        const Card& card = hud.cards[i];
        const bool dealt = i < state.offer.count;
        setVisible(ctx, card.slot, dealt);
        if (!dealt) {
            continue;
        }
        cards.ready = std::max(cards.ready, delays[i] + kEnterSeconds);
        const CardFace face = cardFace(state, art, i);
        const RaritySpec& tier = kRarities[static_cast<usize>(face.rarity)];
        setText(ctx, card.tier, face.tier);
        setText(ctx, card.name, face.title);
        setText(ctx, card.detail, face.detail);
        setText(ctx, card.level, face.footer);
        if (scene::SpriteRenderer* ribbon = ctx.tryGet<scene::SpriteRenderer>(card.ribbon)) {
            ribbon->texture = face.rarity == Rarity::Epic   ? art.ribbonRed
                              : face.rarity == Rarity::Rare ? art.ribbonYellow
                                                            : art.ribbonBlue;
        }
        if (scene::SpriteRenderer* icon = ctx.tryGet<scene::SpriteRenderer>(card.icon)) {
            icon->texture = *face.icon;
        }
        const bool epic = face.rarity == Rarity::Epic;
        setVisible(ctx, card.flame, epic);
        if (scene::SpriteRenderer* glow = ctx.tryGet<scene::SpriteRenderer>(card.glow)) {
            glow->tint = tier.color;
            glow->tint.a = epic ? 0.55F : 0.3F;
            glow->visible = face.rarity != Rarity::Common;
        }
        if (scene::Transform* slot = ctx.tryGet<scene::Transform>(card.slot)) {
            slot->position = {0.0F, kCardDrop, 0.0F};
            slot->scale = Vec3{1.0F};
        }
        const scene::TweenTrack rise = scene::TweenTrack::position({0.0F, kCardDrop, 0.0F}, Vec3{0.0F},
                                                                   kEnterSeconds, teserra::Ease::BackOut)
                                           .delayed(delays[i])
                                           .onRealTime();
        // An EPIC card slams in: it arrives large and settles.
        scene::Tween entrance;
        static_cast<void>(entrance.add(rise));
        if (epic) {
            static_cast<void>(
                entrance.add(scene::TweenTrack::scale(Vec3{1.5F, 1.5F, 1.0F}, Vec3{1.0F},
                                                      kEnterSeconds * 1.4F, teserra::Ease::BackOut)
                                 .delayed(delays[i])
                                 .onRealTime()));
        }
        // The slot keeps its Tween from the last level-up: its tracks are replaced.
        if (scene::Tween* tween = ctx.tryGet<scene::Tween>(card.slot)) {
            *tween = entrance;
        } else {
            ctx.commands().add<scene::Tween>(card.slot, entrance);
        }
    }
}

// Moves a card from where it is to `position` and `scale` over `seconds`, on real time.
void moveCard(ecs::SystemContext& ctx, ecs::Entity slot, Vec3 position, f32 scale, f32 seconds,
              teserra::Ease curve) {
    const scene::Transform* at = ctx.tryGet<const scene::Transform>(slot);
    scene::Tween* tween = ctx.tryGet<scene::Tween>(slot);
    if (at == nullptr || tween == nullptr) {
        return;
    }
    static_cast<void>(
        tween->add(scene::TweenTrack::position(at->position, position, seconds, curve).onRealTime()));
    static_cast<void>(tween->add(
        scene::TweenTrack::scale(at->scale, Vec3{scale, scale, 1.0F}, seconds, curve).onRealTime()));
}

// An EPIC card's arrival on the cards themselves (#491): they shake, and light turns behind the one that
// came, blazing at first and then staying while the screen is up.
void showArrival(ecs::SystemContext& ctx, const GameState& state, const Hud& hud, const Cards& cards) {
    const Vec2 quake = cardQuake(state.sinceArrival);
    for (u32 i = 0; i < state.offer.count; ++i) {
        if (scene::UiRect* rect = ctx.tryGet<scene::UiRect>(hud.cards[i].slot)) {
            rect->position = cardPlace(i, state.offer.count) + quake;
        }
    }
    const bool lit = cards.revealed && cards.picked == -1;
    setVisible(ctx, hud.rays, lit);
    if (!lit) {
        return;
    }
    const f32 blaze = arrivalPulse(state.sinceArrival);
    if (scene::UiRect* rect = ctx.tryGet<scene::UiRect>(hud.rays)) {
        rect->position = cardPlace(cards.epicCard, state.offer.count) + quake;
    }
    if (scene::Transform* turn = ctx.tryGet<scene::Transform>(hud.rays)) {
        constexpr f32 kPi = std::numbers::pi_v<f32>;
        turn->setRotation2D(std::fmod(cards.time * 0.45F, 2.0F * kPi) - kPi);
        turn->setScale2D(Vec2{1.0F + (0.35F * blaze)});
    }
    if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(hud.rays)) {
        sprite->tint = {.r = 1.0F, .g = 0.72F, .b = 0.25F, .a = 0.3F + (0.6F * blaze)};
    }
}

void animateCards(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    Cards& cards = ctx.resource<Cards>();
    if (state.phase != RoundPhase::LevelUp) {
        return;
    }
    const Hud& hud = ctx.resource<const Hud>();
    if (cards.serial != state.offerSerial) {
        dealCards(ctx, state, hud, cards);
        // A reroll swishes the new cards in and starts the focus over.
        if (state.rerolled) {
            playSound(ctx, state, ctx.resource<const Art>().card);
        }
        ctx.resource<scene::UiFocus>().focused = {};
        return; // the new tweens run from the next frame
    }
    const f32 dt = ctx.resource<const scene::Time>().unscaledDeltaSeconds();
    cards.time += dt;
    const bool ready = cards.time >= cards.ready;
    // The flames run on real time: the card screen pauses the game's.
    cards.flameSeconds += dt;
    static_cast<void>(ctx.resource<const Art>().cardFlame.edit().set("time", cards.flameSeconds));

    // The epic card's arrival: its fanfare, a flash, a burst around the bearer and a shake.
    if (!cards.revealed && cards.epicAt >= 0.0F && cards.time >= cards.epicAt) {
        cards.revealed = true;
        state.epicReveal = true;
    }

    showArrival(ctx, state, hud, cards);

    scene::UiFocus& focus = ctx.resource<scene::UiFocus>();
    if (ready && focus.focused.isNull() && cards.picked < 0) {
        focus.focused = hud.cards[0].face;
    }
    for (u32 i = 0; i < state.offer.count; ++i) {
        const Card& card = hud.cards[i];
        scene::UiButton* button = ctx.tryGet<scene::UiButton>(card.face);
        if (button == nullptr) {
            continue;
        }
        button->disabled = !ready || cards.picked >= 0;
        // The card under the mouse or the focus lifts, and settles back when left.
        const bool lift = ready && cards.picked < 0 &&
                          (button->state == scene::UiButtonState::Hovered ||
                           button->state == scene::UiButtonState::Focused ||
                           button->state == scene::UiButtonState::Pressed);
        if (lift != cards.lifted[i] && ready && cards.picked < 0) {
            cards.lifted[i] = lift;
            moveCard(ctx, card.slot, {0.0F, lift ? kHoverLift : 0.0F, 0.0F}, lift ? kHoverScale : 1.0F, 0.12F,
                     teserra::Ease::CubicOut);
        }
    }
    if (scene::UiButton* reroll = ctx.tryGet<scene::UiButton>(hud.reroll)) {
        reroll->disabled = !ready || cards.picked != -1 || state.rerollsLeft == 0;
    }
    setVisible(ctx, hud.reroll, canReroll(state));
    setText(ctx, hud.rerollText,
            state.rerollsLeft == 0   ? "Rerolled"
            : state.rerollsLeft == 1 ? "Reroll  (R / X)"
                                     : std::format("Reroll x{}  (R / X)", state.rerollsLeft));
    if (cards.picked < 0) {
        return;
    }
    // The pick: the chosen card pops, the others drop away, then the round goes on.
    if (cards.pickTime == 0.0F) {
        playSound(ctx, state, ctx.resource<const Art>().card);
        for (u32 i = 0; i < state.offer.count; ++i) {
            if (static_cast<int>(i) == cards.picked) {
                moveCard(ctx, hud.cards[i].slot, {0.0F, kHoverLift * 2.0F, 0.0F}, 1.16F, 0.18F,
                         teserra::Ease::BackOut);
            } else {
                moveCard(ctx, hud.cards[i].slot, {0.0F, kCardDrop, 0.0F}, 1.0F, 0.3F, teserra::Ease::BackIn);
            }
        }
    }
    cards.pickTime += std::max(dt, 1.0e-4F);
    if (cards.pickTime >= kPickSeconds) {
        ctx.resource<MenuRequests>().choose = static_cast<usize>(cards.picked);
        cards.picked = -2; // chosen: nothing else until the next offer
    }
}

// Buttons swap to their lit art when the mouse or the focus is on them, and to the pressed one while held.
void buttonLooks(ecs::SystemContext& ctx) {
    const Art& art = ctx.resource<const Art>();
    const Hud& hud = ctx.resource<const Hud>();
    for (auto [entity, sprite, button, menu] :
         ctx.view<scene::SpriteRenderer, const scene::UiButton, const MenuButton>()) {
        if (menu.action == MenuAction::Choose) {
            continue;
        }
        const bool lit = button.state == scene::UiButtonState::Hovered ||
                         button.state == scene::UiButtonState::Focused ||
                         button.state == scene::UiButtonState::Pressed;
        const bool held = button.state == scene::UiButtonState::Pressed;
        const Art::Image& face = held ? art.buttonPressed : (lit ? art.buttonSelected : art.button);
        const Art::Image& look = entity == hud.pauseButton ? (lit ? art.pauseSelected : art.pause) : face;
        if (sprite.texture != look) {
            sprite.texture = look;
        }
    }
}

} // namespace

} // namespace lantern

TESERRA_COMPONENT(lantern::Hud, "LanternHudEntities");
TESERRA_COMPONENT(lantern::Cards, "LanternCards");

namespace lantern {

void buildHud(scene::Scene& level, const Art& art) {
    Builder build{.level = level, .art = art};
    Hud hud;
    buildScreens(build, hud);
    ecs::World& world = level.world();
    world.insertResource<Hud>(hud);
    world.insertResource<Cards>();
    world.insertResource<MenuRequests>();

    using ecs::Phase;
    auto& systems = level.systems();
    systems.add(Phase::Update, "lantern_menu_actions", menuActions)
        .writesResource<GameState>()
        .writesResource<MenuRequests>()
        .writesResource<Cards>()
        .writesResource<Progress>()
        .readsResource<Hud>()
        .reads<MenuButton>()
        .readsEvents<scene::UiClicked>()
        .readsEvents<scene::UiValueChanged>()
        .after("lantern_feel");
    systems.add(Phase::Update, "lantern_screens", showScreens)
        .readsResource<GameState>()
        .writesResource<Hud>()
        .writesResource<scene::UiFocus>()
        .writes<scene::UiRect>()
        .after("lantern_menu_actions");
    systems.add(Phase::Update, "lantern_hud", updateHud)
        .readsResource<Pools>()
        .readsResource<GameState>()
        .readsResource<Progress>()
        .readsResource<Hud>()
        .writes<scene::UiButton>()
        .reads<Enemy>()
        .writes<scene::Text>()
        .writes<scene::UiRect>()
        .writes<scene::UiProgressBar>()
        .after("lantern_screens");
    systems.add(Phase::Update, "lantern_cards", animateCards)
        .writesResource<GameState>()
        .writesResource<Cards>()
        .writesResource<MenuRequests>()
        .writesResource<scene::UiFocus>()
        .readsResource<Hud>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Text>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::UiRect>()
        .writes<scene::UiButton>()
        .writes<scene::Transform>()
        .writes<scene::Tween>()
        .after("lantern_hud");
    systems.add(Phase::Update, "lantern_button_looks", buttonLooks)
        .readsResource<Art>()
        .readsResource<Hud>()
        .writes<scene::SpriteRenderer>()
        .reads<scene::UiButton>()
        .reads<MenuButton>()
        .after("lantern_cards");
}

void pickCard(ecs::World& world, usize index) {
    const GameState& state = world.resource<GameState>();
    Cards& cards = world.resource<Cards>();
    if (state.phase == RoundPhase::LevelUp && cards.serial == state.offerSerial &&
        cards.time >= cards.ready && cards.picked == -1 && index < state.offer.count) {
        cards.picked = static_cast<int>(index);
        cards.pickTime = 0.0F;
    }
}

bool cardsReady(const ecs::World& world) {
    const GameState& state = world.resource<GameState>();
    const Cards& cards = world.resource<Cards>();
    return state.phase == RoundPhase::LevelUp && cards.serial == state.offerSerial &&
           cards.time >= cards.ready && cards.picked == -1;
}

bool closeSettings(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    const bool open = state.settingsOpen || state.shopOpen || state.recordsOpen;
    state.settingsOpen = false;
    state.shopOpen = false;
    state.recordsOpen = false;
    return open;
}

void showSettings(ecs::World& world) {
    const GameState& state = world.resource<GameState>();
    const Hud& hud = world.resource<Hud>();
    if (auto* slider = world.tryGet<scene::UiSlider>(hud.music)) {
        slider->value = state.musicVolume;
    }
    if (auto* slider = world.tryGet<scene::UiSlider>(hud.effects)) {
        slider->value = state.effectsVolume;
    }
}

} // namespace lantern
