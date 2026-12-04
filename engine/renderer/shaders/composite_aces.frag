#version 450
// The composite of an HDR scene target with ToneMapping::AcesFitted: Narkowicz's fit of the ACES curve, which
// brings any brightness into the screen's range. composite.frag otherwise.

layout(set = 2, binding = 0) uniform sampler2D sceneColor;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 scene = texture(sceneColor, vUv);
    vec3 c = max(scene.rgb, vec3(0.0));
    vec3 mapped = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    fragColor = vec4(clamp(mapped, 0.0, 1.0), scene.a);
}
