#version 310 es
precision highp float;
precision highp int;

// FIX 177 (AI-assisted): puts the 540p particle layer over the full-res frame.
// layer.rgb = light added by the particles, layer.a = how much of the frame still shows through;
// the blend unit computes frame * layer.a + layer.rgb.
layout(binding = 0) uniform sampler2D layer;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

void main() {
  vec4 c = texture(layer, uv);
  if (c.a > 0.999 && max(c.r, max(c.g, c.b)) < 0.001) {
    discard;  // no particle here: skip the blend
  }
  out_color = c;
}
