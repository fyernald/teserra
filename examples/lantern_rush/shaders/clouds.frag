// Shadows of clouds drifting over the island on a clear day (#427): a few flat shades with an ordered dither
// between them, in blocks of four art pixels, placed in the world.
#version 450

#include <teserra/camera.glsl>

layout(set = 2, binding = 0) uniform Clouds {
    float strength; // the darkest a shadow gets; 0 is off
}
clouds;

layout(location = 0) in vec2 vWorld;

layout(location = 0) out vec4 fragColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float noise(vec2 p) {
    vec2 cell = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(cell), hash(cell + vec2(1.0, 0.0)), f.x),
               mix(hash(cell + vec2(0.0, 1.0)), hash(cell + vec2(1.0, 1.0)), f.x), f.y);
}

// 0 to 1 in an ordered 4 x 4 pattern.
float ordered(vec2 block) {
    const float kPattern[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0,
                                         7.0, 13.0, 5.0);
    ivec2 at = ivec2(mod(block, 4.0));
    return (kPattern[at.y * 4 + at.x] + 0.5) / 16.0;
}

void main() {
    vec2 block = floor(vWorld * 16.0);
    vec2 p = block / 16.0 * vec2(0.085, 0.12) - camera.time * vec2(0.035, 0.006);
    float thickness = 0.65 * noise(p) + 0.35 * noise(p * 2.3 + 5.1);
    float cover = smoothstep(0.55, 0.68, thickness);
    float shade = floor(cover * 2.0 + ordered(block)) / 2.0;
    if (shade <= 0.0) {
        discard;
    }
    fragColor = vec4(0.0, 0.012, 0.05, clouds.strength * min(shade, 1.0));
}
