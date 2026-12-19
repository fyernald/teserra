#pragma once

// Bone attachments (docs/architecture/ecs.md#skeletons, ADR-0038, part of #589): an entity that follows a
// joint (a bone) of its parent's Skeleton, such as a sword in the hand or a hat on the head. The entity is a
// child of the character, so it moves with the character and keeps its own components (a sprite, a collider,
// a light, its own children); the bone attachment system puts it on the bone each frame.
//
//   const ecs::Entity sword = level.spawn();
//   setParent(level.world(), sword, hero);                  // hero has the Skeleton
//   level.add<Transform>(sword, Transform{});
//   level.add<BoneAttachment>(sword, BoneAttachment{.bone = "hand.R",
//                                                   .offset = Transform{.position = {0.2F, 0.0F, 0.0F}}});
//   ...
//   level.world().get<BoneAttachment>(sword).attachTo("hand.L"); // switch hands
//
// Needs the assets module (the skeleton's model is a glTF asset).

#include <teserra/core/types.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/transform.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace teserra::assets {
struct GltfModel;
}

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Makes its entity follow the joint named `bone` of the Skeleton on its Parent. The bone attachment system
/// writes the entity's Transform each frame: the joint's transform in the model's space, times `offset`. So
/// the attachment owns the Transform; move it on the bone with `offset`. The entity needs a Parent with a
/// Skeleton and a Transform. While the skeleton's model is not ready, or has no joint of that name (logged
/// once per model), the Transform is left as it is.
struct BoneAttachment {
    /// The joint's name in the model, as the modelling tool gave it ("hand.R").
    std::string bone{};
    /// Where the entity is relative to the joint: moved, turned and scaled in the joint's space.
    Transform offset{};

    /// Follows the joint named `name` from the next frame on.
    void attachTo(std::string name) {
        bone = std::move(name);
        bound = nullptr;
    }

    /// For the system: the model whose joint index `joint` is.
    const assets::GltfModel* bound = nullptr;
    /// For the system: the index of `bone` in `bound`, or std::nullopt when it has no such joint.
    std::optional<u32> joint{};
};

/// The bone attachment system's name in the scene's schedule, for `before()` and `after()`.
inline constexpr std::string_view kBoneAttachmentSystemName = "teserra.bone_attachment";

/// Sets the Transform of every entity with a BoneAttachment to its joint's place on the parent's Skeleton.
/// Registered by Scene in PostUpdate after the skeleton system, which poses this frame's joints, and before
/// the transform system, which then places the entity and its children in the world.
void boneAttachmentSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::BoneAttachment, "BoneAttachment");
