#version 450
// light2d.vert for a pixel-art light buffer (FramePacket::lightPixelsPerUnit): the same square per light,
// drawn through the grid's own camera, and the world position of each texel for the dither.

#include <teserra/camera.glsl>

layout(location = 0) in vec4 positionRadius;
layout(location = 1) in vec4 colorFalloff;
layout(location = 3) in vec4 heightReserved;

layout(location = 0) out vec2 vLocal;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec2 vWorld;
layout(location = 3) out vec2 vShape; // the radius and the height, for normal-mapped sprites

void main() {
    const vec2 corners[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0),
                                   vec2(1.0, 1.0), vec2(-1.0, 1.0));
    vLocal = corners[gl_VertexIndex];
    vColor = colorFalloff;
    vShape = vec2(positionRadius.w, heightReserved.x);
    vWorld = positionRadius.xy + vLocal * positionRadius.w;
    // On the z = 0 plane of the grid's camera, whatever the light's z: nothing here sorts by depth.
    gl_Position = camera.viewProjection * vec4(vWorld, 0.0, 1.0);
}
