// shrub.frag.glsl without the alpha test (AI-assisted). Only for draws where the test can never
// fail (dk_level_prep.h), so the GPU can skip hidden pixels before shading them.
#version 310 es
precision highp float;
precision highp int;

layout(std140, binding = 7) uniform FragParams {
  float alpha_min;
  float alpha_max;
  vec4 fog_color;
  int gfx_hack_no_tex;
};


out vec4 color;

in vec4 fragment_color;
in vec3 tex_coord;
in float fogginess;
layout(binding = 0) uniform sampler2D tex_T0;



void main() {
  if (gfx_hack_no_tex == 0) {
    vec4 T0 = texture(tex_T0, tex_coord.xy);
    color = fragment_color * T0;
  } else {
    color = fragment_color;
  }


  color.xyz = mix(color.xyz, fog_color.rgb, clamp(fogginess * fog_color.a, 0., 1.));
}
