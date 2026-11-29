#version 450
// Text from a bitmap font's glyph images (#382, ADR-0031): the atlas color times the text's tint, sampled with
// the material's nearest sampler so pixel-art glyphs stay crisp at whole scales. The parameters match
// text_msdf.frag's, so both materials share a layout; bitmap fonts ignore them.

layout(set = 2, binding = 0) uniform TextParameters {
    vec4 outlineColor;
    float distanceRange;
    float outlineWidth;
} text;

layout(set = 2, binding = 1) uniform sampler2D atlas;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 color = texture(atlas, vUv) * vColor;
    if (color.a <= 0.0 || text.distanceRange < 0.0) {
        discard;
    }
    fragColor = color;
}
