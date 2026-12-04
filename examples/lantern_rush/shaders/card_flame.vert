// The burning frame of an EPIC card (#466): a quad around the card, drawn with a material of the game's own.
#version 450

#include <teserra/camera.glsl>

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;

void main() {
    vUv = uv;
    vColor = color;
    gl_Position = camera.viewProjection * vec4(position, 1.0);
}
