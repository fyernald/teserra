// Bushes and weeds bend in the wind (#427): each row of a plant slides sideways by whole texels, the top the
// furthest and the foot not at all, so the art stays sharp. The vertex color's alpha is not opacity here: it
// is the plant's own phase, so that they do not all bend together.
#version 450

#include <teserra/camera.glsl>

layout(set = 2, binding = 0) uniform Sway {
    vec4 region; // the plant's UVs in the sheet: left, top, right, bottom
    float calm;  // the texels the top sways by to either side
    float gale;  // the texels a gale pushes it downwind, faster
}
sway;

layout(set = 3, binding = 0) uniform sampler2D image;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

void main() {
    vec2 size = vec2(textureSize(image, 0));
    float row = (floor(vUv.y * size.y) + 0.5) / size.y;
    float height = clamp((sway.region.w - row) / (sway.region.w - sway.region.y), 0.0, 1.0);
    float phase = vColor.a * 6.2831853;
    float bend = sway.calm * sin(camera.time * 1.7 + phase) +
                 sway.gale * (0.65 + 0.35 * sin(camera.time * 5.3 + phase * 3.0));
    float shift = floor(bend * height * height + 0.5);
    float u = vUv.x - shift / size.x;
    // The quad is wider than the plant, to give it room: what lies beside it in the sheet is not drawn.
    if (u < sway.region.x || u > sway.region.z) {
        discard;
    }
    vec4 texel = texture(image, vec2(u, vUv.y));
    fragColor = vec4(texel.rgb * vColor.rgb, texel.a);
}
