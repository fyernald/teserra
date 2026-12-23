#pragma once

// Skinning (docs/architecture/ecs.md#skinning, ADR-0038, part of #589): a posed Skeleton drawn. A
// SkinnedMeshRenderer next to the Skeleton draws the model's parts in the sprite pass, each part's vertices
// moved by its joints on the CPU every frame, so a character bends at its elbows and sorts with the sprites.
//
//   const Asset<GltfModel> hero = assets.load<GltfModel>("assets://characters/hero.glb");
//   level.add<Skeleton>(entity, Skeleton{.model = hero});
//   ...
//   // Once the model is ready: one texture per part, from its images.
//   level.add<SkinnedMeshRenderer>(entity, SkinnedMeshRenderer{
//       .textures = gltfPartTextures(hero.get(), "assets://characters/hero.glb", assets, device),
//       .layer = 10});
//
// Needs the renderer and the assets modules.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/gltf.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/rhi/device.hpp>

#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Draws the parts of the model of its entity's Skeleton, posed, at the entity's GlobalTransform: one mesh
/// of the sprite pass per part, in the model's part order, all at `layer` and `sortDepth`, so they sort with
/// the sprites like one sprite and keep the file's order among themselves. A part's vertices are colored by
/// its material's color times `tint`. Nothing is drawn until the skeleton has posed its model.
struct SkinnedMeshRenderer {
    /// The texture of each part, in GltfModel::parts order: gltfPartTextures() gives the model's own, and a
    /// game may swap one (another outfit). A part without a ready texture here is not drawn. They are kept
    /// loaded.
    std::vector<assets::Asset<renderer::Texture>> textures{};
    /// Multiplies every part's color, in linear values.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// A flash over the model, as SpriteRenderer::flash: toward flash.rgb by flash.a, at the share
    /// AccessibilitySettings::flash allows.
    Color flash{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
    /// How the parts blend over what is drawn below them.
    renderer::SpriteBlend blend = renderer::SpriteBlend::Alpha;
    /// Higher layers draw over lower ones, as for sprites.
    i16 layer = 0;
    /// Orders the model among the sprites of its layer: higher values draw later, on top. A YSort on the
    /// entity sets it from the entity's height instead.
    f32 sortDepth = 0.0F;
    /// Hidden models are not drawn.
    bool visible = true;
};

/// The texture of each part of `model`, which was loaded from `modelPath`, for SkinnedMeshRenderer::textures:
/// an image in a file is loaded from `registry` like any texture (a missing file gives the texture's
/// fallback), an image stored in the model is decoded once into a texture named `modelPath + "#image" +
/// index` on `device`, and a part without an image gets a white texture ("engine://textures/white"), so its
/// material's color shows. Parts that share an image share its texture. A stored image that cannot be decoded
/// (only PNG is read) is logged and gives the texture's fallback, like a missing file.
[[nodiscard]] std::vector<assets::Asset<renderer::Texture>> gltfPartTextures(const assets::GltfModel& model,
                                                                             std::string_view modelPath,
                                                                             assets::AssetRegistry& registry,
                                                                             rhi::Device& device);

/// The skinning system's name in the scene's schedule, for `before()` and `after()`.
inline constexpr std::string_view kSkinningSystemName = "teserra.skinning";

/// Adds every visible SkinnedMeshRenderer whose Skeleton has posed its model, and which some view sees, to
/// the frame packet of the RenderExtraction resource: each drawn part's vertices, moved by their joints'
/// transforms (Skeleton::joints times the joint's inverse bind matrix, by weight) and the entity's
/// GlobalTransform into world space, its indices and a MeshDrawItem. A model whose box is outside every view
/// counts in RenderExtraction::culledMeshes. Registered by Scene in Extract, after the render extraction,
/// which clears the packet; a steady frame allocates nothing. Pixel snapping does not move meshes.
void skinningSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::SkinnedMeshRenderer, "SkinnedMeshRenderer");
