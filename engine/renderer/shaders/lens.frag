#version 450
// The lens effects of the post chain: shockwaves and heat haze bend the picture, and red and blue part toward
// the corners. Every shift is a whole multiple of `step` pixels and the sampler is nearest, so pixel art is
// moved, never blurred.

layout(set = 2, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Constants {
    vec4 header;   // x: step, pixels; y: seconds; z: aberration, pixels at the corners; w: ring half width
    vec4 waves[4]; // xy: center in UV; z: radius, share of the height; w: strength, pixels
    vec4 hazes[3]; // the same
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

// `pixels` to the nearest whole number of steps.
vec2 stepped(vec2 pixels) {
    return floor(pixels / constants.header.x + 0.5) * constants.header.x;
}

void main() {
    vec2 size = vec2(textureSize(source, 0));
    vec2 pixel = vUv * size;
    vec2 shift = vec2(0.0);
    for (int i = 0; i < 4; ++i) {
        vec4 wave = constants.waves[i];
        if (wave.w == 0.0 || wave.z <= 0.0) {
            continue;
        }
        vec2 away = pixel - wave.xy * size;
        float far = length(away);
        float off = abs(far / size.y - wave.z) / constants.header.w;
        if (off < 1.0 && far > 0.5) {
            // Strongest at the ring's middle, drawn from nearer its center: the picture bulges outward.
            shift -= away / far * wave.w * (1.0 - off * off);
        }
    }
    for (int i = 0; i < 3; ++i) {
        vec4 haze = constants.hazes[i];
        if (haze.w == 0.0 || haze.z <= 0.0) {
            continue;
        }
        float inside = 1.0 - length(pixel - haze.xy * size) / (haze.z * size.y);
        if (inside > 0.0) {
            float row = floor(pixel.y / constants.header.x);
            shift.x += sin(row * 0.9 + constants.header.y * 9.0) * haze.w * inside;
        }
    }
    vec2 from = pixel + stepped(shift);
    // From nothing in the middle to the whole offset at the corners.
    vec2 split = stepped((vUv * 2.0 - 1.0) / sqrt(2.0) * constants.header.z);
    vec4 middle = texture(source, from / size);
    vec3 color = middle.rgb;
    if (split != vec2(0.0)) {
        color.r = texture(source, (from + split) / size).r;
        color.b = texture(source, (from - split) / size).b;
    }
    fragColor = vec4(color, middle.a);
}
