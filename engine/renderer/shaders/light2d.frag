#version 450
// A point light's share of the light buffer: color * (1 - distance / radius)^falloff, added. Over a
// normal-mapped sprite (the normal buffer marks it, docs/architecture/renderer.md#normal-maps) the share is
// scaled by the cosine between the surface's normal and the direction to the light at its height.

layout(set = 2, binding = 0) uniform sampler2D normals;

layout(location = 0) in vec2 vLocal;
layout(location = 1) in vec4 vColor;
layout(location = 3) in vec2 vShape;

layout(location = 0) out vec4 fragColor;

#include <teserra/light_facing.glsl>

void main() {
    float reach = max(1.0 - length(vLocal), 0.0);
    fragColor = vec4(vColor.rgb * pow(reach, vColor.a) * lightFacing(normals, vLocal, vShape), 1.0);
}
