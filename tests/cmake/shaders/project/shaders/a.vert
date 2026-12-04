#version 450
#include <common.glsl>
// The engine's shader headers are found without INCLUDE_DIRECTORIES of the caller.
#include <teserra/camera.glsl>

layout(location = 0) in vec3 position;

void main() {
    gl_Position = camera.viewProjection * vec4(position * kScale, 1.0);
}
