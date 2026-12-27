#version 450
// glow.frag as someone changed it, with the block of glow_changed.vert and a second texture.

layout(set = 2, binding = 0, std140) uniform Glow {
    float strength;
    float speed;
    vec2 offset;
    vec4 tint;
} glow;
layout(set = 2, binding = 1) uniform sampler2D mask;
layout(set = 2, binding = 2) uniform sampler2D noise;
layout(set = 3, binding = 0) uniform sampler2D spriteTexture;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

void main() {
    fragColor = texture(spriteTexture, vUv) * vColor * glow.tint * glow.strength + texture(noise, vUv) * 0.0 +
                texture(mask, vUv) * 0.0;
}
