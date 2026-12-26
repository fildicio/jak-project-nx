#version 310 es
precision highp float;
precision highp int;

layout(binding = 0) uniform highp sampler2D tex_T0;
out vec4 color;
layout(location = 0) in vec2 tex_coord;

void main() {
  color = texture(tex_T0, tex_coord);
}
