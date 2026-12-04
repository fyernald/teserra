// The fog over the island (#467): a quad as large as the view that follows the camera.
#version 450

#include <teserra/camera.glsl>

layout(location = 0) in vec3 position;

layout(location = 0) out vec2 vWorld;

void main() {
    vWorld = position.xy;
    gl_Position = camera.viewProjection * vec4(position, 1.0);
}
