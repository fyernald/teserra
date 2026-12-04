#version 450
// One step up the bloom chain, and the last one into the scene: a 3x3 tent of the smaller level, scaled. The
// pipeline adds it to what is there.

layout(set = 2, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Constants {
    vec4 first; // xy: the source's texel size; z: scale
    vec4 second;
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    vec2 texel = constants.first.xy;
    vec3 sum = 4.0 * texture(source, vUv).rgb;
    sum += 2.0 * (texture(source, vUv + texel * vec2(-1.0, 0.0)).rgb +
                  texture(source, vUv + texel * vec2(1.0, 0.0)).rgb +
                  texture(source, vUv + texel * vec2(0.0, -1.0)).rgb +
                  texture(source, vUv + texel * vec2(0.0, 1.0)).rgb);
    sum += texture(source, vUv + texel * vec2(-1.0, -1.0)).rgb +
           texture(source, vUv + texel * vec2(1.0, -1.0)).rgb +
           texture(source, vUv + texel * vec2(-1.0, 1.0)).rgb +
           texture(source, vUv + texel * vec2(1.0, 1.0)).rgb;
    fragColor = vec4(sum / 16.0 * constants.first.z, 1.0);
}
