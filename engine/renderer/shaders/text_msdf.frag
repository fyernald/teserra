#version 450
// Text from an MSDF glyph atlas (ADR-0031): the median of the three distance channels is the signed distance to
// the glyph's edge, scaled to screen pixels with the derivatives of the UV, so the edge stays one pixel wide at
// any size. An optional outline widens the shape by `outlineWidth` (a fraction of the distance range) in
// `outlineColor`. The atlas is data (Rgba8Unorm) with the material's own linear sampler.

layout(set = 2, binding = 0) uniform TextParameters {
    vec4 outlineColor;
    float distanceRange; // atlas pixels
    float outlineWidth;  // 0 to 0.5: how far outside the edge the outline reaches, in distance-range units
} text;

layout(set = 2, binding = 1) uniform sampler2D atlas;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

float median(float r, float g, float b) {
    return max(min(r, g), min(max(r, g), b));
}

void main() {
    vec3 msd = texture(atlas, vUv).rgb;
    float distance = median(msd.r, msd.g, msd.b);
    vec2 unitRange = vec2(text.distanceRange) / vec2(textureSize(atlas, 0));
    vec2 screenTexSize = vec2(1.0) / fwidth(vUv);
    float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);

    float fill = clamp(screenPxRange * (distance - 0.5) + 0.5, 0.0, 1.0);
    float outer = clamp(screenPxRange * (distance - 0.5 + text.outlineWidth) + 0.5, 0.0, 1.0);
    // Inside the glyph the tint, around it the outline fading out at its own edge; without an outline (alpha 0)
    // this is the tint with the fill's coverage.
    vec4 color = vec4(mix(text.outlineColor.rgb, vColor.rgb, fill),
                      mix(text.outlineColor.a * outer, vColor.a, fill));
    if (color.a <= 0.0) {
        discard;
    }
    fragColor = color;
}
