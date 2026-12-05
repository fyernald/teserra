// A felled goblin falls apart (#427): pieces of three by three art pixels leave in no order, glowing like
// embers just before they go. The vertex color's alpha is how much of it is left, not its opacity.
#version 450

layout(set = 3, binding = 0) uniform sampler2D image;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

void main() {
    float gone = 1.0 - vColor.a;
    float order = hash(mod(floor(vUv * vec2(textureSize(image, 0)) / 3.0), 97.0));
    if (order < gone) {
        discard;
    }
    vec4 texel = texture(image, vUv);
    vec3 color = texel.rgb * vColor.rgb;
    if (order < gone + 0.2 && gone > 0.0) {
        color = mix(color, vec3(1.0, 0.45, 0.08), 0.75);
    }
    fragColor = vec4(color, texel.a);
}
