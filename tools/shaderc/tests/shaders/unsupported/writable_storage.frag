#version 450
layout(std430, set = 1, binding = 0) buffer Counters { uint hits[]; };
layout(location = 0) out vec4 fragColor;
void main() { atomicAdd(hits[0], 1u); fragColor = vec4(1.0); }
