#version 450
// A lit sprite into the normal buffer (docs/architecture/renderer.md#normal-maps): SpriteVertex positions in
// world space through the light buffer's camera, with the UV and the world position for the tangent frame,
// and the tint's alpha for the coverage.

#include <teserra/camera.glsl>

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec2 vWorld;
layout(location = 2) out float vAlpha;

void main() {
    vUv = uv;
    vWorld = position.xy;
    vAlpha = color.a;
    gl_Position = camera.viewProjection * vec4(position, 1.0);
}
