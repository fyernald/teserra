// Slow, soft banks of bluish fog (#467, softened by #520): the one effect meant to be soft. It is placed in the world, so it stays
// where it is as the camera moves, and thins out around the bearer, who is in the middle of the view.
#version 450

#include <teserra/camera.glsl>

layout(set = 2, binding = 0) uniform Fog {
    vec4 color;     // as seen on screen
    float strength; // the most the fog covers; 0 is off
    float clearing; // the radius around the bearer left nearly clear, and where the fog is back in full
    float full;
}
fog;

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

float banks(vec2 p) {
    return 0.55 * noise(p) + 0.3 * noise(p * 2.1 + 7.3) + 0.15 * noise(p * 4.3 + 1.9);
}

void main() {
    // Two layers drifting at their own pace, stretched sideways like mist over water.
    vec2 p = vWorld * vec2(0.11, 0.17);
    float a = banks(p + camera.time * vec2(0.022, 0.003));
    float b = banks(p * 1.7 - camera.time * vec2(0.015, 0.006) + 31.0);
    float density = smoothstep(0.24, 0.9, 0.5 * (a + b) + 0.5 * (a - 0.5));
    float away = smoothstep(fog.clearing, fog.full, distance(vWorld, camera.position.xy));
    float alpha = fog.strength * (0.4 + 0.6 * density) * mix(0.2, 1.0, away);
    fragColor = vec4(pow(fog.color.rgb, vec3(2.2)), alpha);
}
