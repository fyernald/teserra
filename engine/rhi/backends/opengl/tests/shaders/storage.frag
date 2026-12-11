#version 450
// Colors from a storage buffer at set 2, binding 1 (GL binding 17 of GL_SHADER_STORAGE_BUFFER): the left
// half of the 64-texel-wide target reads the first, the right half the second.

layout(std430, set = 2, binding = 1) readonly buffer Palette {
    vec4 colors[2];
} palette;

layout(location = 0) out vec4 fragColor;

void main() {
    fragColor = palette.colors[gl_FragCoord.x < 32.0 ? 0 : 1];
}
