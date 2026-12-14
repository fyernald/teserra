#version 450
// The fade of a scene change (#752), blended over the picture: one color with the share of it as alpha.

layout(push_constant) uniform Constants {
    vec4 first; // rgb: color; a: amount
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    fragColor = vec4(constants.first.rgb, constants.first.a);
}
