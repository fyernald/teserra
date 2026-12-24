#pragma once

// Between the types of teserra_physics and those of Box2D, for its source files.

#include <teserra/physics/world2d.hpp>

#include <box2d/box2d.h>

#include <cmath>
#include <cstdint>

namespace teserra::physics {

// Marks the handle of a chain, whose ids Box2D counts apart from those of shapes. An id's index is a positive
// i32 in the upper half, so its top bit is free.
inline constexpr u64 kChainBit = u64{1} << 63U;

[[nodiscard]] inline b2Vec2 toBox(Vec2 value) noexcept {
    return {value.x, value.y};
}

[[nodiscard]] inline Vec2 fromBox(b2Vec2 value) noexcept {
    return {value.x, value.y};
}

[[nodiscard]] inline b2Rot toBox(Rotation value) noexcept {
    return {value.cos, value.sin};
}

[[nodiscard]] inline Rotation fromBox(b2Rot value) noexcept {
    return {.cos = value.c, .sin = value.s};
}

[[nodiscard]] inline b2BodyId toBox(BodyHandle body) noexcept {
    return b2LoadBodyId(body.value);
}

[[nodiscard]] inline BodyHandle fromBox(b2BodyId body) noexcept {
    return {b2StoreBodyId(body)};
}

[[nodiscard]] inline b2BodyType toBox(BodyType type) noexcept {
    switch (type) {
        case BodyType::Static:
            return b2_staticBody;
        case BodyType::Kinematic:
            return b2_kinematicBody;
        case BodyType::Dynamic:
            break;
    }
    return b2_dynamicBody;
}

[[nodiscard]] inline BodyType fromBox(b2BodyType type) noexcept {
    switch (type) {
        case b2_staticBody:
            return BodyType::Static;
        case b2_kinematicBody:
            return BodyType::Kinematic;
        default:
            return BodyType::Dynamic;
    }
}

[[nodiscard]] inline b2JointId toBox(JointHandle joint) noexcept {
    return b2LoadJointId(joint.value);
}

[[nodiscard]] inline b2JointType toBox(JointType type) noexcept {
    switch (type) {
        case JointType::Distance:
            return b2_distanceJoint;
        case JointType::Revolute:
            return b2_revoluteJoint;
        case JointType::Prismatic:
            return b2_prismaticJoint;
        case JointType::Weld:
            return b2_weldJoint;
        case JointType::Wheel:
            return b2_wheelJoint;
        case JointType::Mouse:
            break;
    }
    return b2_mouseJoint;
}

// The caller's number travels in the pointer Box2D keeps for each body; it is never dereferenced.
[[nodiscard]] inline void* toUserData(u64 user) noexcept {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(user)); // NOLINT(performance-no-int-to-ptr)
}

[[nodiscard]] inline u64 fromUserData(const void* data) noexcept {
    return reinterpret_cast<std::uintptr_t>(data);
}

// The handle that addShape() gave for it: a line belongs to its chain.
[[nodiscard]] inline ShapeHandle handleOf(b2ShapeId shape) noexcept {
    const b2ChainId chain = b2Shape_GetParentChain(shape);
    return {B2_IS_NON_NULL(chain) ? b2StoreChainId(chain) | kChainBit : b2StoreShapeId(shape)};
}

[[nodiscard]] inline f32 lengthOf(Vec2 value) noexcept {
    return std::sqrt((value.x * value.x) + (value.y * value.y));
}

} // namespace teserra::physics
