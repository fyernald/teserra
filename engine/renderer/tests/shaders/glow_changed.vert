#version 450
// glow.vert as someone changed it, for the hot reload tests: the block has another order and a new member.

#include <teserra/camera.glsl>

layout(set = 2, binding = 0, std140) uniform Glow {
    float strength;
    float speed;
    vec2 offset;
    vec4 tint;
} glow;

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;

void main() {
    vUv = uv;
    vColor = color * glow.speed;
    gl_Position = camera.viewProjection * vec4(position + vec3(glow.offset, 0.0), 1.0);
}
