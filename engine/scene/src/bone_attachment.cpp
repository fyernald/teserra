#include <teserra/scene/bone_attachment.hpp>

#include <teserra/assets/gltf.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/skeleton.hpp>

namespace teserra::scene {

void boneAttachmentSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    for (auto [entity, attachment, parent, transform] :
         context.view<BoneAttachment, const Parent, Transform>()) {
        const Skeleton* skeleton = context.tryGet<const Skeleton>(parent.entity);
        // The skeleton system sets `bound` once it sized the joints for a ready model.
        if (skeleton == nullptr || skeleton->bound == nullptr || !skeleton->model.isReady() ||
            skeleton->bound != &skeleton->model.get()) {
            continue;
        }
        if (attachment.bound != skeleton->bound) {
            // A new model or a new bone: look the name up once, not every frame.
            attachment.bound = skeleton->bound;
            attachment.joint = skeleton->bound->findJoint(attachment.bone);
            if (!attachment.joint.has_value()) {
                TESERRA_LOG_WARN(LogCategory::Scene,
                                 "A bone attachment names the joint '{}', which its model lacks",
                                 attachment.bone);
            }
        }
        if (!attachment.joint.has_value() || *attachment.joint >= skeleton->joints.size()) {
            continue;
        }
        transform = Transform::fromMatrix(skeleton->joints[*attachment.joint] * attachment.offset.matrix());
    }
}

} // namespace teserra::scene
