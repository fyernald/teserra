// A glint that crosses a chest now and then (#427): a slanted band of whole texels, brighter than the art.
#version 450

#include <teserra/camera.glsl>

layout(set = 3, binding = 0) uniform sampler2D image;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 texel = texture(image, vUv);
    vec2 size = vec2(textureSize(image, 0));
    vec2 at = floor(vUv * size);
    // It crosses in a quarter of its turn and rests for the rest.
    float run = fract(camera.time * 0.45) * 4.0 * (size.x + size.y);
    float behind = run - (at.x + at.y);
    vec3 color = texel.rgb * vColor.rgb;
    if (behind >= 0.0 && behind < max(2.0, size.x * 0.16)) {
        color = mix(color, vec3(1.0, 0.97, 0.8), 0.7);
    }
    fragColor = vec4(color, texel.a * vColor.a);
}
