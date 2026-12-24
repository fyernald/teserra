#include <teserra/scene/step_motion.hpp>

#include <cmath>

namespace teserra::scene {

Transform drawnTransform(const Transform& transform, const StepMotion2D& motion, f32 fraction) noexcept {
    if (fraction >= 1.0F || transform.position2D() != motion.toPosition ||
        transform.rotation != motion.toRotation) {
        return transform;
    }
    Transform drawn = transform;
    drawn.setPosition2D(motion.fromPosition + ((motion.toPosition - motion.fromPosition) * fraction));
    if (motion.fromRotation != motion.toRotation) {
        const Quat& a = motion.fromRotation;
        const Quat& b = motion.toRotation;
        // q and -q are the same rotation; the one nearer to `a` turns the shorter way.
        const f32 cosine = (a.w * b.w) + (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
        const f32 toB = cosine < 0.0F ? -fraction : fraction;
        const f32 toA = 1.0F - fraction;
        const Quat mixed{(a.w * toA) + (b.w * toB), (a.x * toA) + (b.x * toB), (a.y * toA) + (b.y * toB),
                         (a.z * toA) + (b.z * toB)};
        const f32 length =
            std::sqrt((mixed.w * mixed.w) + (mixed.x * mixed.x) + (mixed.y * mixed.y) + (mixed.z * mixed.z));
        if (length > 0.0F) {
            drawn.rotation = {mixed.w / length, mixed.x / length, mixed.y / length, mixed.z / length};
        }
    }
    return drawn;
}

} // namespace teserra::scene
