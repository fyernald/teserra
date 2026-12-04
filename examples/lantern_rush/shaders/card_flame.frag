// A red frame around the card with flames licking up from it, all in whole art pixels and flat colors, so it
// reads as pixel art (#466, #468). The time comes as a parameter: the card screen pauses game time.
#version 450

layout(set = 2, binding = 0) uniform Flame {
    vec2 size;  // the quad, in art pixels
    vec4 card;  // the card inside it: left, top, right, bottom, in art pixels from the quad's top left
    float time; // real seconds
}
flame;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(41.3, 289.1))) * 43758.5453);
}

float noise(vec2 p) {
    vec2 cell = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(cell), hash(cell + vec2(1.0, 0.0)), f.x),
               mix(hash(cell + vec2(0.0, 1.0)), hash(cell + vec2(1.0, 1.0)), f.x), f.y);
}

// The colors are chosen as they look on screen; the target is sRGB, so they go out linear.
vec4 flat_color(vec3 srgb) {
    return vec4(pow(srgb, vec3(2.2)), 1.0) * vec4(1.0, 1.0, 1.0, vColor.a);
}

void main() {
    vec2 pixel = floor(vUv * flame.size) + 0.5;
    vec2 beyond = max(max(flame.card.xy - pixel, pixel - flame.card.zw), vec2(0.0));
    float outside = length(beyond);
    if (outside <= 0.0) {
        discard; // under the card
    }
    // The frame: two art pixels of red with a bright inner one.
    if (outside <= 1.0) {
        fragColor = flat_color(vec3(1.0, 0.45, 0.2));
        return;
    }
    if (outside <= 2.5) {
        fragColor = flat_color(vec3(0.78, 0.12, 0.12));
        return;
    }
    // The flames, stepped to 12 pictures a second like the sprites around them; farthest above the card.
    float t = floor(flame.time * 12.0) / 12.0;
    float above = clamp((flame.card.y + 24.0 - pixel.y) / 24.0, 0.0, 1.0);
    float reach = mix(5.0, 13.0, above);
    float n = (noise(vec2(pixel.x * 0.24, pixel.y * 0.13 + t * 4.0)) +
               0.6 * noise(vec2(pixel.x * 0.55, pixel.y * 0.35 + t * 8.0))) /
              1.6;
    float heat = n * 2.0 - (outside - 2.5) / reach - 0.45;
    if (heat > 0.65) {
        fragColor = flat_color(vec3(1.0, 0.88, 0.36));
    } else if (heat > 0.38) {
        fragColor = flat_color(vec3(1.0, 0.52, 0.1));
    } else if (heat > 0.14) {
        fragColor = flat_color(vec3(0.8, 0.16, 0.1));
    } else {
        discard;
    }
}
