#version 450
// The cover of a scene change (#752, #995), blended over the picture: one color with the share of the pixel
// that is covered as alpha. Each shape gives the pixel a place from 0, covered first, to 1, covered last.

layout(push_constant) uniform Constants {
    vec4 first;  // rgb: color; a: amount
    vec4 second; // x: the shape, as renderer::ScreenFadeShape; y: softness; z: 1 to uncover in the order it was
                 // covered in; w: the picture's width over its height
    vec4 third;  // xy: the wipe's step in UVs, or the iris's center
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

const int kFade = 0;
const int kWipe = 1;
const int kIris = 2;

// The blocks of a dissolve, over the picture's height.
const float kBlocks = 45.0;

// The distance from the iris's center, with the picture 1 high.
float reach(vec2 uv) {
    return length((uv - constants.third.xy) * vec2(constants.second.w, 1.0));
}

// 0 to 1, the same for the same block (PCG).
float blockValue(uvec2 block) {
    uint state = ((block.x * 1973u) + (block.y * 9277u) + 26699u) * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return float(((word >> 22u) ^ word) & 0xFFFFu) / 65535.0;
}

float placeOf(int shape, vec2 uv) {
    if (shape == kWipe) {
        return dot(uv - 0.5, constants.third.xy) + 0.5;
    }
    if (shape == kIris) {
        // From the farthest corner, covered first, in to the center.
        float farthest = max(max(reach(vec2(0.0, 0.0)), reach(vec2(1.0, 0.0))),
                             max(reach(vec2(0.0, 1.0)), reach(vec2(1.0, 1.0))));
        return 1.0 - (reach(uv) / farthest);
    }
    return blockValue(uvec2(uv * vec2(constants.second.w, 1.0) * kBlocks));
}

void main() {
    float amount = constants.first.a;
    int shape = int(constants.second.x + 0.5);
    if (shape != kFade) {
        float place = clamp(placeOf(shape, vUv), 0.0, 1.0);
        // An iris opens from the point it closed on, so it always goes back.
        place = constants.second.z > 0.5 && shape != kIris ? 1.0 - place : place;
        // The edge goes past both ends by its own width, so 0 covers nothing and 1 everything.
        float softness = constants.second.y;
        amount = clamp(((amount * (1.0 + softness)) - place) / softness, 0.0, 1.0);
    }
    fragColor = vec4(constants.first.rgb, amount);
}
