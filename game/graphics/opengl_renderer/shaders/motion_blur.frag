#version 410 core

out vec4 out_color;
in vec2 tex;

uniform sampler2D tex_T0;
uniform vec4 rect;
uniform vec2 pixel;
uniform vec2 blur_size;
uniform float amount;

const float MASK_SIZE = 110.8;

vec2 dir;

// The game blurs in 4 passes that move the picture by 1, 2, 4 and 8 steps with the weights 0.125,
// 0.25, 0.375 and 0.5: 16 samples. Every odd step weighs 1/7 of the even one before it, so one
// filtered sample 1/8 of the way stands for both.
vec3 step_pair(float i, float weight) {
    vec2 uv = clamp(tex - (i + 0.125) * pixel * dir, 0.0, 1.0);
    return weight * texture(tex_T0, rect.xy + uv * rect.zw).rgb;
}

void main() {
    // The middle of the picture is not blurred at all: skip it before the expensive part.
    vec2 mask_pos = abs(tex - 0.5) * blur_size / MASK_SIZE;
    float mask = max(mask_pos.x, mask_pos.y) > 1.0 ? 1.0 : smoothstep(0.43, 1.05, length(mask_pos));
    float alpha = mask * amount;
    if (alpha < 0.5 / 255.0) {
        discard;
    }

    vec2 from_center = tex * 2.0 - 1.0;
    float dist = max(abs(from_center.x), abs(from_center.y));
    dir = dist > 0.0 ? from_center / dist : vec2(0);

    vec3 blurred = step_pair(0.0, 0.234375) + step_pair(2.0, 0.078125) +
                   step_pair(4.0, 0.140625) + step_pair(6.0, 0.046875) +
                   step_pair(8.0, 0.234375) + step_pair(10.0, 0.078125) +
                   step_pair(12.0, 0.140625) + step_pair(14.0, 0.046875);

    out_color = vec4(blurred, alpha);
}
