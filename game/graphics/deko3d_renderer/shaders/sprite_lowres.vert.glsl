#version 310 es
precision highp float;
precision highp int;

// FIX 177 (AI-assisted): one full-screen triangle, no vertex buffer (gl_VertexID 0..2). uv follows
// the GL convention (0,0 = bottom-left), like the dkgl glow passes that sample the frame depth.
layout(location = 0) out vec2 uv;

void main() {
  vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1));
  uv = p * 0.5 + 0.5;
  gl_Position = vec4(p, 0.0, 1.0);
}
