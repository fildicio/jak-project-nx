#version 310 es
precision highp float;
precision highp int;

// FIX 177 (AI-assisted): copies the frame depth into the 540p particle depth buffer, so the
// particles of the low-res layer are still hidden by the world.
layout(binding = 0) uniform highp sampler2D frame_depth;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

void main() {
  out_color = vec4(0.0);  // colour writes are masked off
  gl_FragDepth = texture(frame_depth, uv).r;
}
