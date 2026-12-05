// Light glinting on the sea around the island (#427): short bright dashes that come and go, drawn in blocks
// of four art pixels under the land.
#version 450

#include <teserra/camera.glsl>

layout(location = 0) in vec2 vWorld;

layout(location = 0) out vec4 fragColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

void main() {
    // The art has 64 pixels a unit.
    vec2 block = floor(vWorld * 16.0);
    const vec2 kCell = vec2(18.0, 11.0);
    vec2 cell = floor(block / kCell);
    float own = hash(cell);
    if (own < 0.45) {
        discard;
    }
    // Where in its cell this one glints, and how far it is through its turn.
    vec2 at = floor(vec2(hash(cell + 17.0), hash(cell + 31.0)) * (kCell - vec2(6.0, 1.0)));
    float turn = fract(camera.time * (0.18 + 0.22 * own) + own * 13.0);
    if (turn > 0.45) {
        discard;
    }
    // It grows from its middle and shrinks back.
    float half_ = floor(sin(turn / 0.45 * 3.14159265) * 2.6);
    vec2 away = block - cell * kCell - at - vec2(3.0, 0.0);
    if (away.y != 0.0 || abs(away.x) > half_) {
        discard;
    }
    fragColor = vec4(0.45, 0.82, 0.76, 0.75);
}
