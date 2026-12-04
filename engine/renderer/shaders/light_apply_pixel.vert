#version 450
// A pixel-art light buffer over a view, drawn with light_apply.frag: the rectangle of the world that the
// buffer covers, seen through the view's camera, so its texels stay where they are in the world.

#include <teserra/camera.glsl>

layout(push_constant) uniform Grid {
    vec4 rect; // min.xy, max.xy
} grid;

layout(location = 0) out vec2 vUv;

void main() {
    const vec2 corners[6] = vec2[](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 0.0),
                                   vec2(1.0, 1.0), vec2(0.0, 1.0));
    vec2 corner = corners[gl_VertexIndex];
    vUv = vec2(corner.x, 1.0 - corner.y); // UV rows count from the top (ADR-0024)
    vec4 position = camera.viewProjection * vec4(mix(grid.rect.xy, grid.rect.zw, corner), 0.0, 1.0);
    gl_Position = vec4(position.xy, 0.5 * position.w, position.w); // never clipped by depth
}
