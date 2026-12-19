#version 450
// GPU particles (ADR-0043): six vertices a live particle of the alive list the last step filled, made from the
// storage buffers. Each particle is a quad of its curves' size at its age, turned by its angle, in the
// particles' space placed by the Emission block's world matrix, with its curves' color. The outputs are those
// of sprite_unlit.vert, so the sprite fragment shaders draw it.

#include <teserra/camera.glsl>

#define TESERRA_PARTICLE_SET 1
#define TESERRA_PARTICLE_CURVES 4
#include <teserra/particles.glsl>

layout(set = 1, binding = 1, std430) readonly buffer Motion {
    vec4 values[]; // xy: position, zw: velocity
} motion;

layout(set = 1, binding = 2, std430) readonly buffer Life {
    vec4 values[]; // age, lifetime, angle, spin
} life;

layout(set = 1, binding = 3, std430) readonly buffer Alive {
    uint slots[];
} alive;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec4 vFlash;

// The corners of the quad's two counter-clockwise triangles, around its center, +Y up.
const vec2 kCorners[6] = vec2[6](vec2(-0.5, 0.5), vec2(-0.5, -0.5), vec2(0.5, -0.5),
                                 vec2(-0.5, 0.5), vec2(0.5, -0.5), vec2(0.5, 0.5));

void main() {
    const uint vertex = uint(gl_VertexIndex);
    const uint drawn = 1u - emission.counts.z;
    const uint slot = alive.slots[drawn * emission.counts.y + vertex / 6u];
    const vec2 corner = kCorners[vertex % 6u];
    const vec4 particle = motion.values[slot];
    const vec4 lived = life.values[slot];
    const CurveSample curve = curvesAt(lived.x / lived.y);

    const float c = cos(lived.z);
    const float s = sin(lived.z);
    const vec2 turned = vec2(corner.x * c - corner.y * s, corner.x * s + corner.y * c) * curve.sizeSpeed.x;
    // UVs from {0, 0} at the image's top-left corner (ADR-0024).
    vUv = vec2(corner.x + 0.5, 0.5 - corner.y);
    vColor = curve.color;
    vFlash = vec4(0.0);
    gl_Position = camera.viewProjection * (emission.world * vec4(particle.xy + turned, 0.0, 1.0));
}
