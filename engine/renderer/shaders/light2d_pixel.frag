#version 450
// A point light's share of a pixel-art light buffer: color * reach^falloff, added, where reach is
// 1 - distance / radius, in steps when bands is above 0. With dithering the steps are mixed by an ordered
// (Bayer 4x4) pattern that is fixed in the world, so it does not crawl as the camera moves. Over a
// normal-mapped sprite the share is scaled by how it faces the light, as in light2d.frag.

layout(location = 0) in vec2 vLocal;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec2 vWorld;
layout(location = 3) in vec2 vShape;

layout(set = 2, binding = 0) uniform sampler2D normals;

layout(push_constant) uniform Steps {
    float cellsPerUnit;
    float bands;
    float dither;
} steps;

layout(location = 0) out vec4 fragColor;

const float kBayer[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0,
                                 13.0, 5.0);

#include <teserra/light_facing.glsl>

void main() {
    float reach = max(1.0 - length(vLocal), 0.0);
    if (steps.bands > 0.0) {
        float threshold = 0.5; // to the nearest step
        if (steps.dither > 0.5) {
            // The texel's number in the world; a fragment is at its texel's center.
            ivec2 cell = ivec2(floor(vWorld * steps.cellsPerUnit));
            threshold = (kBayer[(cell.x & 3) + 4 * (cell.y & 3)] + 0.5) / 16.0;
        }
        reach = floor(reach * steps.bands + threshold) / steps.bands;
    }
    fragColor = vec4(vColor.rgb * pow(reach, vColor.a) * lightFacing(normals, vLocal, vShape), 1.0);
}
