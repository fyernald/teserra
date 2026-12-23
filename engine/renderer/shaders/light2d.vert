#version 450
// A 2D point light, one instance per light: six vertices make the square around it, which faces +Z. The
// instance is a renderer::LightDrawItem: position and radius (world units), then color (linear, may exceed 1)
// and falloff, then the height above the sprites (renderer::LightDrawItem::height).

#include <teserra/camera.glsl>

layout(location = 0) in vec4 positionRadius;
layout(location = 1) in vec4 colorFalloff;
layout(location = 3) in vec4 heightReserved;

layout(location = 0) out vec2 vLocal;
layout(location = 1) out vec4 vColor;
layout(location = 3) out vec2 vShape; // the radius and the height, for normal-mapped sprites

void main() {
    const vec2 corners[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0),
                                   vec2(1.0, 1.0), vec2(-1.0, 1.0));
    vLocal = corners[gl_VertexIndex];
    vColor = colorFalloff;
    vShape = vec2(positionRadius.w, heightReserved.x);
    gl_Position = camera.viewProjection * vec4(positionRadius.xy + vLocal * positionRadius.w,
                                               positionRadius.z, 1.0);
}
