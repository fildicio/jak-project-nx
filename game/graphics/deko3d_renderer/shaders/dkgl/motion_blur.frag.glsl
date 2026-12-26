#version 310 es
precision highp float;
precision highp int;
layout(std140, binding = 7) uniform FragParams {
  vec4 rect;
  vec2 pixel;
  float _pad_pixel_0;
  float _pad_pixel_1;
  vec2 blur_size;
  float _pad_blur_size_0;
  float _pad_blur_size_1;
  float amount;
  float _pad_amount_0;
  float _pad_amount_1;
  float _pad_amount_2;
};

out vec4 out_color;
layout(location = 0) in vec2 tex;

layout(binding = 0) uniform highp sampler2D tex_T0;





const float PASS_WEIGHTS[4] = float[4](0.125, 0.25, 0.375, 0.5);
const float MASK_SIZE = 110.8;

void main() {
    vec2 from_center = tex * 2.0 - 1.0;
    float dist = max(abs(from_center.x), abs(from_center.y));
    vec2 dir = dist > 0.0 ? from_center / dist : vec2(0);

    vec3 blurred = vec3(0);
    for (int i = 0; i < 16; i++) {
        float weight = 1.0;
        for (int p = 0; p < 4; p++) {
            weight *= ((i >> p) & 1) != 0 ? PASS_WEIGHTS[p] : 1.0 - PASS_WEIGHTS[p];
        }
        vec2 uv = clamp(tex - float(i) * pixel * dir, 0.0, 1.0);
        blurred += weight * texture(tex_T0, rect.xy + uv * rect.zw).rgb;
    }

    vec2 mask_pos = abs(tex - 0.5) * blur_size / MASK_SIZE;
    float mask = max(mask_pos.x, mask_pos.y) > 1.0 ? 1.0 : smoothstep(0.43, 1.05, length(mask_pos));

    out_color = vec4(blurred, mask * amount);
}
