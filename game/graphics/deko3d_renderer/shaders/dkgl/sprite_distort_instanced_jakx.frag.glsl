#version 310 es
precision highp float;
precision highp int;
layout(std140, binding = 7) uniform FragParams {
  vec2 u_tex_y;
  float _pad_u_tex_y_0;
  float _pad_u_tex_y_1;
  vec2 u_tex_scale;
  float _pad_u_tex_scale_0;
  float _pad_u_tex_scale_1;
};

out vec4 out_color;

layout(binding = 0) uniform highp sampler2D framebuffer_tex;

// Jak X split screen



layout(location = 0) flat in vec4 fragment_color;
layout(location = 1) in vec2 tex_coord;

void main() {
  vec4 color = fragment_color;

  // correct color
  color *= 2.;

  // correct texture coordinates
  vec2 texture_coords = vec2(tex_coord.x, (1.0f - tex_coord.y) - (1. - (448.0 / 512.0)) / 2.);
  texture_coords.y = texture_coords.y * u_tex_y.x + u_tex_y.y;
  texture_coords *= u_tex_scale;

  // sample framebuffer texture
  out_color = color * texture(framebuffer_tex, texture_coords);
}
