#pragma once

// Animation clips (docs/architecture/assets.md#animation-clips): which frames of a sprite sheet play, in what
// order and how fast, as an asset an artist can retime without a rebuild. scene::SpriteAnimation plays them.
//
//   Asset<AnimationClip> walk = assets.load<AnimationClip>("assets://sprites/hero_walk.tanim");
//   level.add<scene::SpriteAnimation>(entity, scene::SpriteAnimation{.clip = walk});

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/sprite_sheet.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// An animation of a sheet's regions.
struct AnimationClip {
    /// The sheet the frames are regions of; the clip keeps it loaded.
    assets::Asset<SpriteSheet> sheet{};
    /// Region indices of the sheet, in the order played.
    std::vector<u32> frames{};
    /// Seconds each frame shows, one per frame; empty plays them all at fps.
    std::vector<f32> durations{};
    /// The playback rate in frames per second, for frames without a duration.
    f32 fps = 10.0F;
    /// What the clip does after its last frame.
    AnimationMode mode = AnimationMode::Loop;
};

/// Loads AnimationClips from clip files (`.tanim`; `.json` too, the name of files made before docs/adr/0039):
/// the sheet (any file SpriteSheetLoader reads, relative to the clip file or a virtual path) and the frames
/// it plays.
///
///     {"sheet": "hero.tsheet", "prefix": "walk", "fps": 8}
///     {"sheet": "hero.tsheet", "frames": [0, 1, 0], "durations": [150, 150, 300], "mode": "once"}
///     {"sheet": "hero.aseprite.json", "tag": "walk"}
///
/// At most one of "frames" (region indices), "prefix" (region names that start with it) and "tag" (a clip the
/// sheet brings along, with its durations and mode); none of them plays every region. Optional: "fps"
/// (default 10; given with a "tag", it replaces the tag's durations), "mode" ("loop", "once" or "pingpong")
/// and "durations" (milliseconds, one per frame). The frames are resolved when the clip loads; reloading the
/// clip file replaces the clip in place. Errors (InvalidData) name what is wrong.
class AnimationClipLoader final : public assets::AssetLoader<AnimationClip> {
public:
    /// The name of the asset type, "Animation clip".
    [[nodiscard]] std::string_view typeName() const override { return "Animation clip"; }
    /// {"tanim", "json"}: asset types are part of the key, so other JSON assets have their own loaders.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<AnimationClip> load(assets::AssetLoadContext& context,
                                             std::span<const std::byte> bytes) override;
    /// Names the sheet as a dependency, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    /// Reads the changed file into `asset`; on failure `asset` keeps what it had.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      AnimationClip& asset) override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"tanim", "json"};
};

} // namespace teserra::renderer
