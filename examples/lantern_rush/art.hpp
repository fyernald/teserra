#pragma once

// Lantern Rush's art and sounds, made in code: small RGBA images for the lantern bearer, the shades, the
// bolts and the sparks, two ground tiles, and short synthesized sounds.

#include <teserra/teserra.hpp>

namespace lantern {

/// Every texture and sound of the game, loaded once and shared by the scene's systems (a world resource).
struct Art {
    teserra::assets::Asset<teserra::renderer::Texture> bearer;
    teserra::assets::Asset<teserra::renderer::Texture> shade;
    teserra::assets::Asset<teserra::renderer::Texture> brute;
    teserra::assets::Asset<teserra::renderer::Texture> wisp;
    teserra::assets::Asset<teserra::renderer::Texture> lord;
    teserra::assets::Asset<teserra::renderer::Texture> bolt;
    teserra::assets::Asset<teserra::renderer::Texture> spark;
    /// Four-frame strips for SpriteAnimation: the shades' wobble, the wisps' sway, the bearer's flickering
    /// flame, the sparks' twinkle.
    teserra::assets::Asset<teserra::renderer::SpriteSheet> shadeFrames;
    teserra::assets::Asset<teserra::renderer::SpriteSheet> bruteFrames;
    teserra::assets::Asset<teserra::renderer::SpriteSheet> wispFrames;
    teserra::assets::Asset<teserra::renderer::SpriteSheet> bearerFrames;
    teserra::assets::Asset<teserra::renderer::SpriteSheet> sparkFrames;
    teserra::assets::Asset<teserra::renderer::Texture> glow;
    teserra::assets::Asset<teserra::renderer::Texture> ember;
    teserra::assets::Asset<teserra::renderer::Texture> ring;
    teserra::assets::Asset<teserra::scene::Tileset> ground;
    teserra::assets::Asset<teserra::audio::AudioClip> shoot;
    teserra::assets::Asset<teserra::audio::AudioClip> hit;
    teserra::assets::Asset<teserra::audio::AudioClip> pickup;
    teserra::assets::Asset<teserra::audio::AudioClip> levelUp;
    teserra::assets::Asset<teserra::audio::AudioClip> hurt;
    teserra::assets::Asset<teserra::audio::AudioClip> pulse;
    teserra::assets::Asset<teserra::audio::AudioClip> lordRoar;
    /// An eight-second loop for the Music bus.
    teserra::assets::Asset<teserra::audio::AudioClip> music;
};

/// Draws and loads everything; false if a texture or sound could not be created (logged by the registry).
[[nodiscard]] bool loadArt(teserra::engine::App& app, Art& art);

} // namespace lantern

TESERRA_COMPONENT(lantern::Art, "LanternArt");
