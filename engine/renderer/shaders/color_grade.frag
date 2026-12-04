#version 450
// Color grading in linear light: tint and exposure, contrast around middle gray, then saturation.

layout(set = 2, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Constants {
    vec4 first;  // rgb: tint; a: exposure as a factor
    vec4 second; // x: contrast; y: saturation
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

const float kMiddleGray = 0.18;

void main() {
    vec4 scene = texture(source, vUv);
    vec3 color = scene.rgb * constants.first.rgb * constants.first.a;
    color = max((color - kMiddleGray) * constants.second.x + kMiddleGray, vec3(0.0));
    float luminance = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = max(mix(vec3(luminance), color, constants.second.y), vec3(0.0));
    fragColor = vec4(color, scene.a);
}
