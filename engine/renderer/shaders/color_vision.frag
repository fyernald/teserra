#version 450
// Color vision (#744): the color through a 3x3 matrix in linear light, to show what someone with a color vision
// deficiency sees, or to shift the colors they confuse. The rows come from colorVisionMatrix().

layout(set = 2, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Constants {
    vec4 row0;
    vec4 row1;
    vec4 row2;
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 scene = texture(source, vUv);
    vec3 color = vec3(dot(constants.row0.xyz, scene.rgb),
                      dot(constants.row1.xyz, scene.rgb),
                      dot(constants.row2.xyz, scene.rgb));
    fragColor = vec4(max(color, vec3(0.0)), scene.a);
}
