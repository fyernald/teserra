#version 450
// The light buffer over a view, drawn with composite.vert: the pipeline multiplies what is there by it (or
// replaces it, to look at the buffer).

layout(set = 2, binding = 0) uniform sampler2D lightBuffer;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    fragColor = vec4(texture(lightBuffer, vUv).rgb, 1.0);
}
