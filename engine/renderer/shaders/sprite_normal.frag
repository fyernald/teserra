#version 450
// A lit sprite's texel of the normal buffer: where its texture, times the tint's alpha, covers at least a
// half, the normal of its normal map (set 3) turned into the world and a mark, or, for a sprite without one,
// no mark. The frame turns with the sprite: it comes from how the world position and the UV change from one
// pixel to the next, so rotation, mirroring and the sprite's part of an atlas need nothing in the vertex.

layout(set = 2, binding = 0) uniform sampler2D albedo;
layout(set = 3, binding = 0) uniform sampler2D normalMap;

layout(push_constant) uniform Surface {
    float marked; // 1 for a sprite with a normal map
} surface;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec2 vWorld;
layout(location = 2) in float vAlpha;

layout(location = 0) out vec4 fragColor;

void main() {
    if (texture(albedo, vUv).a * vAlpha < 0.5) {
        discard;
    }
    if (surface.marked < 0.5) {
        fragColor = vec4(0.5, 0.5, 1.0, 0.0);
        return;
    }
    vec3 tangentNormal = texture(normalMap, vUv).xyz * 2.0 - 1.0;
    // World units per unit of u and of v: the image's right and its down in the world.
    mat2 positionChange = mat2(dFdx(vWorld), dFdy(vWorld));
    mat2 uvChange = mat2(dFdx(vUv), dFdy(vUv));
    vec2 world = tangentNormal.xy;
    if (abs(determinant(uvChange)) > 1e-12) {
        mat2 perUv = positionChange * inverse(uvChange);
        vec2 right = normalize(perUv[0]);
        vec2 up = -normalize(perUv[1]); // v grows down the image
        world = tangentNormal.x * right + tangentNormal.y * up;
    }
    fragColor = vec4(normalize(vec3(world, tangentNormal.z)) * 0.5 + 0.5, 1.0);
}
