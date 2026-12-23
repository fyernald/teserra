// How much of a light reaches the surface under this fragment of a light buffer: 1 where the normal buffer
// (set 2, the size of the light buffer) has no normal-mapped sprite, and otherwise the cosine between the
// sprite's normal and the direction to the light. `local` is the fragment's place in the light's square
// (light2d.vert's vLocal), `shape` the light's radius and its height above the sprites, in world units.

float lightFacing(sampler2D normals, vec2 local, vec2 shape) {
    ivec2 texel = min(ivec2(gl_FragCoord.xy), textureSize(normals, 0) - 1);
    vec4 surface = texelFetch(normals, texel, 0);
    if (surface.a < 0.5) {
        return 1.0;
    }
    vec3 normal = normalize(surface.xyz * 2.0 - 1.0);
    vec3 toLight = vec3(-local * shape.x, shape.y);
    return max(dot(normal, normalize(toLight)), 0.0);
}
