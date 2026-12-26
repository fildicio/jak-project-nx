#version 310 es
precision highp float;
precision highp int;
layout(std140, binding = 7) uniform FragParams {
  vec4 rgba;
  float alpha_scale;
  float _pad_alpha_scale_0;
  float _pad_alpha_scale_1;
  float _pad_alpha_scale_2;
};

layout(binding = 0) uniform highp sampler2D tex_T0;



layout(location = 0) in vec2 tex_coord;
out vec4 color;

void main() {
  color = texture(tex_T0, tex_coord) * rgba;
  color.a *= alpha_scale;
}
