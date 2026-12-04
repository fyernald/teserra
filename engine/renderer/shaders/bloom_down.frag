#version 450
// One step down the bloom chain (docs/architecture/renderer.md#post-processing): four bilinear taps around the
// pixel, which average the 4x4 source texels under it. The first step keeps only what is brighter than the
// threshold, easing in over the knee.

layout(set = 2, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Constants {
    vec4 first;  // xy: the source's texel size; z: 1 on the first step
    vec4 second; // x: threshold; y: knee
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    vec2 texel = constants.first.xy;
    vec3 color = 0.25 * (texture(source, vUv + texel * vec2(-1.0, -1.0)).rgb +
                         texture(source, vUv + texel * vec2(1.0, -1.0)).rgb +
                         texture(source, vUv + texel * vec2(-1.0, 1.0)).rgb +
                         texture(source, vUv + texel * vec2(1.0, 1.0)).rgb);
    if (constants.first.z > 0.5) {
        float threshold = constants.second.x;
        float knee = constants.second.y;
        float brightness = max(color.r, max(color.g, color.b));
        float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 0.0001);
        color *= max(soft, brightness - threshold) / max(brightness, 0.0001);
    }
    fragColor = vec4(max(color, vec3(0.0)), 1.0);
}
