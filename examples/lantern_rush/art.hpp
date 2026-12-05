#pragma once

// Lantern Rush's art and sounds. The sprites, animation clips, arena, UI and effects' sounds are files in
// assets/ (the Tiny Swords pack, built by art_source/make_assets.py, and CC0 sounds; see README.md); the glow
// of the pulse and the cards, the chief's roar and the music are still made in code.

#include <teserra/assets/tiled.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/teserra.hpp>

#include "balance.hpp"
#include "items.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace lantern {

/// The pack's art: 64 texels to a tile and to a world unit.
inline constexpr teserra::f32 kTexelsPerUnit = 64.0F;
/// The map's props that bend in the wind: its bushes and weeds.
inline constexpr std::array<std::string_view, 5> kPlants{"deco07", "deco08", "deco09", "deco10", "deco11"};
/// The texels a plant's quad has to either side to bend into.
inline constexpr teserra::f32 kSwayRoom = 6.0F;

/// Which way a character looks: which side of its sheet plays.
enum class Facing : teserra::u8 {
    Right,
    Left
};
inline constexpr teserra::usize kFacingCount = 2;

/// What an enemy is doing: which of its clips plays.
enum class EnemyAction : teserra::u8 {
    Idle,
    Run,
    Attack
};
inline constexpr teserra::usize kActionCount = 3;
inline constexpr teserra::usize kEnemyKindCount = 6;

/// The archer's shots by where they aim, from straight up to straight down (its left side is mirrored).
inline constexpr teserra::usize kShotCount = 5;

/// One region of a sheet as a still sprite.
struct Still {
    teserra::assets::Asset<teserra::renderer::Texture> texture;
    teserra::renderer::UvRect uv{};
    teserra::Vec2 size{1.0F};
};

/// Every texture, clip and sound of the game, loaded once and shared by the scene's systems (a world
/// resource).
struct Art {
    using Clip = teserra::assets::Asset<teserra::renderer::AnimationClip>;
    using Image = teserra::assets::Asset<teserra::renderer::Texture>;
    using Sound = teserra::assets::Asset<teserra::audio::AudioClip>;
    using Sheet = teserra::assets::Asset<teserra::renderer::SpriteSheet>;

    /// The font of every text in the game (assets/fonts/, compiled by the build).
    teserra::assets::Asset<teserra::renderer::Font> font;
    // The archer (the bearer), by Facing.
    std::array<Clip, kFacingCount> knightIdle;
    std::array<Clip, kFacingCount> knightRun;
    std::array<std::array<Clip, kFacingCount>, kShotCount> knightShoot;
    /// The skull every fallen leaves.
    Clip knightDeath;
    /// The goblins by EnemyKind, EnemyAction and Facing.
    std::array<std::array<std::array<Clip, kFacingCount>, kActionCount>, kEnemyKindCount> enemies;
    Clip fire;
    Clip boom;
    Clip skull;
    Clip foam;
    /// The scenery that moves: the swaying tree and the four rocks in the sea.
    Clip tree;
    std::array<Clip, 4> rocks;
    Still arrow;
    /// What fallen goblins drop.
    Still gold;
    /// The scenery's sheet (assets/tiny_swords/sprites/world.sheet.json).
    Sheet world;
    /// The arena, made by art_source/make_assets.py and editable in Tiled, and its tiles.
    teserra::assets::Asset<teserra::assets::TiledMap> map;
    teserra::assets::Asset<teserra::scene::Tileset> ground;
    /// Pixel-art light effects made in code: a glow for particles, one for behind a card, and the shockwave.
    Image glow;
    /// The same shape in many more texels, for the dark around a Goblin Chief.
    Image shade;
    Image cardGlow;
    /// The material of an EPIC card's burning frame (shaders/card_flame.*); its "time" is set every frame.
    teserra::assets::Asset<teserra::renderer::MaterialInstance> cardFlame;
    /// The drifting fog (shaders/fog.*).
    teserra::assets::Asset<teserra::renderer::MaterialInstance> fog;
    /// The plants that sway, in the order of kPlants (shaders/sway.frag): one instance a kind, with where the
    /// plant lies in the world's sheet.
    std::array<teserra::assets::Asset<teserra::renderer::MaterialInstance>, kPlants.size()> sway;
    /// The glints on the sea and the shadows of clouds (shaders/glint.frag and clouds.frag).
    teserra::assets::Asset<teserra::renderer::MaterialInstance> glint;
    teserra::assets::Asset<teserra::renderer::MaterialInstance> clouds;
    /// A felled goblin falling apart and the glint across a chest (shaders/crumble.frag and shine.frag).
    teserra::assets::Asset<teserra::renderer::MaterialInstance> crumble;
    teserra::assets::Asset<teserra::renderer::MaterialInstance> shine;
    /// A leaf, a few texels, tinted by the particles that fall from the trees.
    Image leaf;
    Image ring;
    /// One white texel, for screen flashes, bars and sparks.
    Image white;
    /// The island's chests, a boss's, and its items by Item.
    Image chest;
    Image bossChest;
    std::array<Image, kItemCount> items;
    /// Two pieces of a jagged bolt of lightning, and the aura's circle: pixel art, made in code.
    std::array<Image, 2> zap;
    Image aura;
    Image ghost; ///< the ghost friend (#489), also its card's icon
    Image rays;  ///< the light turning behind an EPIC card (#491)
    Image rune;  ///< a rune stone, lit and dark (#494)
    Image runeDark;
    Image wall;      ///< one cell of the trail wall (#497)
    Image mapBearer; ///< the map's marks (#495)
    Image mapChief;
    Image mapChest;
    Image mapMine;
    Image marker; ///< the arrowhead at the screen's edge (#471)
    Clip sheepIdle;
    Image raindrop; ///< a falling streak (#465)
    Clip sheepBounce;
    // The UI (assets/tiny_swords/ui/): nine-slices, three-slice ribbons, the pause button and an icon per
    // upgrade, indexed by Upgrade.
    Image panel;
    Image button;
    Image buttonSelected;
    Image buttonPressed;
    Image ribbonBlue;
    Image ribbonRed;
    Image ribbonYellow;
    Image pause;
    Image pauseSelected;
    std::array<Image, kUpgradeCount> icons;
    /// A sound of the game (#469): its variants, taken in turn, and how it plays: how loud, how it ranks when
    /// every voice is busy, how many of one variant at once, how soon again and how much its pitch varies.
    struct Cue {
        std::array<Sound, 5> variants{};
        teserra::u32 count = 0;
        teserra::f32 volume = 1.0F;
        teserra::u8 priority = 128;
        teserra::u32 most = 0;
        teserra::f32 interval = 0.0F;
        teserra::f32 pitch = 0.0F;
        /// Whether its plays walk through a few tones (sound.hpp), as effects may but jingles may not.
        bool tones = false;
    };
    Cue shoot;
    Cue hit;
    Cue death;
    Cue blast; ///< powder: a barrel or the chief going up, a bolt from the sky
    Cue pickup;
    Cue hurt;
    Cue pulse;
    Cue step;
    Cue rustle;
    Cue levelUp;
    /// The level-up sounds of rarer offers: a chime, and a rising fanfare.
    Cue rareOffer;
    Cue epicOffer;
    Cue epicBass; ///< the deep hit under an EPIC card's arrival (#491)
    Cue item;
    Cue chestOpen;
    Cue latch; ///< the click before a chest creaks open
    Cue dash;
    Cue card;
    Cue lordRoar;
    Cue heartbeat; ///< under a chief's fight, quicker as the chief weakens (#512)
    /// An eight-second loop for the Music bus.
    Sound music;
};

/// Loads the files and makes the rest; false if anything could not be loaded (logged by the registry).
[[nodiscard]] bool loadArt(teserra::engine::App& app, Art& art);

} // namespace lantern

TESERRA_COMPONENT(lantern::Art, "LanternArt");
