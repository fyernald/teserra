#version 450
// A point light's share of the light buffer: color * (1 - distance / radius)^falloff, added.

layout(location = 0) in vec2 vLocal;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

void main() {
    float reach = max(1.0 - length(vLocal), 0.0);
    fragColor = vec4(vColor.rgb * pow(reach, vColor.a), 1.0);
}
