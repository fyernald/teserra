#version 450
// The vignette, blended over the scene: its color, with the share the pixel gets as alpha.

layout(push_constant) uniform Constants {
    vec4 first;  // rgb: color; a: intensity
    vec4 second; // x: radius; y: softness
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    // 0 at the center, 1 at the corners.
    float away = length(vUv * 2.0 - 1.0) / sqrt(2.0);
    float amount = constants.first.a *
                   smoothstep(constants.second.x, constants.second.x + constants.second.y, away);
    fragColor = vec4(constants.first.rgb, amount);
}
