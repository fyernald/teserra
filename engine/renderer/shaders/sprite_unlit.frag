#version 450
// The built-in sprite_unlit material: the sprite's texture, from the material group (set 2), times its tint,
// then toward the flash color by the flash amount (alpha unchanged). Blending is pipeline state (alpha or
// additive; premultiplied sprites use sprite_unlit_premultiplied.frag).

layout(set = 2, binding = 0) uniform sampler2D albedo;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec4 vFlash;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 color = texture(albedo, vUv) * vColor;
    fragColor = vec4(mix(color.rgb, vFlash.rgb, vFlash.a), color.a);
}
