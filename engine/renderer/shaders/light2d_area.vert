#version 450
// A 2D light over the part of its square that it reaches past shadows (renderer::LightAreaDrawItem): one
// world position per vertex, three a triangle, and the light as the instance, read as light2d.vert reads it.
// light2d.frag shades it, so a light with shadows fades as one without.

#include <teserra/camera.glsl>

layout(location = 0) in vec4 positionRadius;
layout(location = 1) in vec4 colorFalloff;
layout(location = 3) in vec4 heightReserved;
layout(location = 2) in vec2 worldPosition;

layout(location = 0) out vec2 vLocal;
layout(location = 1) out vec4 vColor;
layout(location = 3) out vec2 vShape; // the radius and the height, for normal-mapped sprites

void main() {
    vLocal = (worldPosition - positionRadius.xy) / positionRadius.w;
    vColor = colorFalloff;
    vShape = vec2(positionRadius.w, heightReserved.x);
    gl_Position = camera.viewProjection * vec4(worldPosition, positionRadius.z, 1.0);
}
