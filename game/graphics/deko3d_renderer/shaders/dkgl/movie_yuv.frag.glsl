#version 310 es
precision highp float;
precision highp int;
layout(std140, binding = 7) uniform FragParams {
  float alpha;
  float _pad_alpha_0;
  float _pad_alpha_1;
  float _pad_alpha_2;
};

out vec4 color;

layout(binding = 0) uniform highp sampler2D tex_y;
layout(binding = 1) uniform highp sampler2D tex_u;
layout(binding = 2) uniform highp sampler2D tex_v;


layout(location = 0) in vec2 tex;

void main() {
    float y = (texture(tex_y, tex).r - 16. / 255.) * 255. / 219.;
    float u = (texture(tex_u, tex).r - 128. / 255.) * 255. / 224.;
    float v = (texture(tex_v, tex).r - 128. / 255.) * 255. / 224.;
    // convert to rgb
    color = vec4(y + 1.402 * v, y - 0.344136 * u - 0.714136 * v, y + 1.772 * u, alpha);
}
