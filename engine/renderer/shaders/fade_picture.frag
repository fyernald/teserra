#version 450
// The cover of a scene change in the shape of a picture (#1002), blended over the scene like fade.frag: black in
// the picture is covered first, white last.

layout(set = 2, binding = 0) uniform sampler2D picture;

layout(push_constant) uniform Constants {
    vec4 first;  // rgb: color; a: amount
    vec4 second; // y: softness; z: 1 to uncover in the order it was covered in
    vec4 third;  // x: 1 when the picture is sRGB, so sampling decoded it
} constants;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 fragColor;

// The gray as the file has it: half of the way at 128, whatever the format.
float encoded(float value) {
    return value <= 0.0031308 ? value * 12.92 : (1.055 * pow(value, 1.0 / 2.4)) - 0.055;
}

void main() {
    float place = texture(picture, vUv).r;
    place = clamp(constants.third.x > 0.5 ? encoded(place) : place, 0.0, 1.0);
    place = constants.second.z > 0.5 ? 1.0 - place : place;
    // The edge goes past both ends by its own width, so 0 covers nothing and 1 everything.
    float softness = constants.second.y;
    float amount = clamp(((constants.first.a * (1.0 + softness)) - place) / softness, 0.0, 1.0);
    fragColor = vec4(constants.first.rgb, amount);
}
