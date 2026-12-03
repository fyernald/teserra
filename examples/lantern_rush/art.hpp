#pragma once

// Lantern Rush's art and sounds. The sprites, animation clips, floor tiles and effects' sounds are files in
// assets/ (imported pixel-art and CC0 packs, see README.md); the light effects, the Shade Lord's roar and the
// music are still made in code.

#include <teserra/teserra.hpp>

#include <array>
#include <cstddef>

namespace lantern {

/// What the bearer is doing, and where it looks: which of its clips plays.
enum class BearerPose : teserra::u8 {
    Idle,
    Walk,
    Hurt,
    Death
};
enum class Facing : teserra::u8 {
    Down,
    Left,
    Right,
    Up
};

inline constexpr teserra::usize kPoseCount = 4;
inline constexpr teserra::usize kFacingCount = 4;

/// Every texture, clip and sound of the game, loaded once and shared by the scene's systems (a world
/// resource).
struct Art {
    using Clip = teserra::assets::Asset<teserra::renderer::AnimationClip>;
    using Image = teserra::assets::Asset<teserra::renderer::Texture>;
    using Sound = teserra::assets::Asset<teserra::audio::AudioClip>;

    /// assets://sprites/bearer_<pose>_<facing>.anim.json
    std::array<std::array<Clip, kFacingCount>, kPoseCount> bearer;
    Clip shade;
    Clip brute;
    Clip wisp;
    Clip lord;
    /// The XP the shades drop.
    Clip coin;
    Image bolt;
    Image glow;
    Image ember;
    Image ring;
    /// One white texel, for screen flashes.
    Image white;
    teserra::assets::Asset<teserra::scene::Tileset> ground;
    // The UI (assets/ui/): the nine-slice panel (3-texel borders) and button (4), the pause button, and an
    // icon per upgrade, indexed by Upgrade (the coin's is a cell of the monster sheet: iconUv).
    Image panel;
    Image button;
    Image buttonSelected;
    Image pause;
    Image pauseSelected;
    std::array<Image, 9> icons;
    std::array<teserra::renderer::UvRect, 9> iconUvs{};
    Sound shoot;
    Sound hit;
    Sound pickup;
    Sound levelUp;
    /// The level-up sounds of rarer offers: a chime, and a rising fanfare.
    Sound rareOffer;
    Sound epicOffer;
    Sound hurt;
    Sound pulse;
    Sound lordRoar;
    /// An eight-second loop for the Music bus.
    Sound music;

    [[nodiscard]] const Clip& bearerClip(BearerPose pose, Facing facing) const noexcept {
        return bearer[static_cast<teserra::usize>(pose)][static_cast<teserra::usize>(facing)];
    }
};

/// Loads the files and makes the rest; false if anything could not be loaded (logged by the registry).
[[nodiscard]] bool loadArt(teserra::engine::App& app, Art& art);

} // namespace lantern

TESERRA_COMPONENT(lantern::Art, "LanternArt");
