#version 450
// sprite_unlit for premultiplied sprites: the texture and the tint are premultiplied by alpha already, so the
// flash color is too before it replaces the sprite's color.

layout(set = 2, binding = 0) uniform sampler2D albedo;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec4 vFlash;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 color = texture(albedo, vUv) * vColor;
    fragColor = vec4(mix(color.rgb, vFlash.rgb * color.a, vFlash.a), color.a);
}
