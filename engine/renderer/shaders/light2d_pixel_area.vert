#version 450
// light2d_area.vert for a pixel-art light buffer, as light2d_pixel.vert is light2d.vert's: through the grid's
// own camera, with the world position of each texel for light2d_pixel.frag's dither.

#include <teserra/camera.glsl>

layout(location = 0) in vec4 positionRadius;
layout(location = 1) in vec4 colorFalloff;
layout(location = 3) in vec4 heightReserved;
layout(location = 2) in vec2 worldPosition;

layout(location = 0) out vec2 vLocal;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec2 vWorld;
layout(location = 3) out vec2 vShape; // the radius and the height, for normal-mapped sprites

void main() {
    vLocal = (worldPosition - positionRadius.xy) / positionRadius.w;
    vColor = colorFalloff;
    vShape = vec2(positionRadius.w, heightReserved.x);
    vWorld = worldPosition;
    gl_Position = camera.viewProjection * vec4(worldPosition, 0.0, 1.0);
}
