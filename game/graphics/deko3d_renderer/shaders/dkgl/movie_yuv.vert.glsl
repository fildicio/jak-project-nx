#version 310 es
precision highp float;
precision highp int;
layout(std140, binding = 7) uniform VertParams {
  vec2 flip;
  float _pad_flip_0;
  float _pad_flip_1;
};

layout (location = 0) in int index_in;



layout(location = 0) out vec2 tex;

void main() {
    vec2 corner = vec2(index_in / 2, index_in % 2);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
    tex = mix(corner, 1.0 - corner, flip);
}
