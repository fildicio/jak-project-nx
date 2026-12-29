// T79 (AI-assisted): deko3d Sprite3 recorder. Records dksprite::frame_draws() (built by
// SpriteDk.cpp) into the frame command buffer after merc. Same rules as dk_merc_record.cpp:
// called from present_frame, never submits. Vertices/indices/params live in SpriteDk's GPU ring.
#include "game/graphics/deko3d_renderer/dk_limits.h"
#include "game/graphics/deko3d_renderer/dk_particle_steps.h"
#include "game/graphics/deko3d_renderer/SpriteDk.h"
#include "game/graphics/deko3d_renderer/dk_jakx_split.h"

#if defined(__SWITCH__)
#include <deko3d.h>

#include "game/graphics/deko3d_renderer/dk_state.h"
#include "game/graphics/deko3d_renderer/dk_texture_gpu.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/graphics/pipelines/dk_device_internal.h"

// switch_run_logf lives in run_log.h, which cannot be included next to <deko3d.h>.
void switch_run_logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

namespace dksprite {
namespace {

constexpr uint32_t kTexImages = dklimits::kTexSlots;  // FIX 119: matches dkdev kMaxTexImages (store slots, dktexgpu descriptor slots)

// GL Sprite3::opengl_setup_normal: SpriteVertex3D (64 B). xyz_sx/quat_sy/rgba floats,
// flags_matrix u16x2 and info u16x4 through glVertexAttribIPointer.
const DkVtxAttribState kSpriteAttribs[] = {
    {0, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0},
    {0, 0, 16, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0},
    {0, 0, 32, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0},
    {0, 0, 48, DkVtxAttribSize_2x16, DkVtxAttribType_Uint, 0},
    {0, 0, 52, DkVtxAttribSize_4x16, DkVtxAttribType_Uint, 0},
};

uint64_t s_frames = 0;
uint32_t s_misses = 0;
bool s_early_z = true;   // #17
uint32_t s_early_draws = 0;

// ---- FIX 177 (AI-assisted): 540p particle layer ----
uint32_t s_lr_color = 0, s_lr_depth = 0;  // dktexgpu ids of the layer
uint32_t s_lr_w = 0, s_lr_h = 0;
// FIX 220: one layer per step, all made at once so an explosion never waits for a new one
struct LowresLayer {
  uint32_t color = 0, depth = 0, w = 0, h = 0;
};
LowresLayer s_lr_layers[dkparticles::kSteps];
dkparticles::StepPicker s_lr_steps;
uint32_t s_lr_step_frames[dkparticles::kSteps] = {};  // since the last log line
uint32_t s_lr_frame_depth = 0;  // sampled alias of the frame depth image
bool s_lr_failed = false;
bool s_lr_on = false;
int s_lr_hold = 0;           // frames the layer stays on after the load drops
uint32_t s_lr_frames = 0;    // frames drawn through the layer since the last log line
float s_lr_cover_max = 0.f;  // biggest coverage since the last log line

bool lowres_ready(int fb_w, int fb_h, int step) {
  dkdev::SpriteLowresShaders sh;
  const void* depth = dkdev::frame_depth_image();
  if (s_lr_failed || depth == nullptr || !dkdev::sprite_lowres_shaders(&sh)) {
    return false;
  }
  const int steps = lowres_steps() ? dkparticles::kSteps : 1;
  for (int i = 0; i < steps; i++) {
    LowresLayer& l = s_lr_layers[i];
    const uint32_t h = (uint32_t)dkparticles::step_height(lowres_height(fb_h), i);
    const uint32_t w = ((uint32_t)fb_w * h / (uint32_t)fb_h + 1) & ~1u;
    if (w != l.w || h != l.h) {
      dktexgpu::release(l.color);
      dktexgpu::release(l.depth);
      l = {dktexgpu::create_render_target(w, h), dktexgpu::create_depth_target(w, h), w, h};
      switch_run_logf("[dk] low-res particle layer %ux%u (frame %dx%d) %s", w, h, fb_w, fb_h,
                      l.color && l.depth ? "ready" : "FAILED");
    }
  }
  // a small layer that could not be made: use the normal one
  const LowresLayer& use =
      s_lr_layers[step].color && s_lr_layers[step].depth ? s_lr_layers[step] : s_lr_layers[0];
  s_lr_color = use.color;
  s_lr_depth = use.depth;
  s_lr_w = use.w;
  s_lr_h = use.h;
  // every frame: docking re-creates the frame depth image (same rule as the dkgl glow alias)
  s_lr_frame_depth =
      dktexgpu::alias_external_image(s_lr_frame_depth, depth, (uint32_t)fb_w, (uint32_t)fb_h);
  if (s_lr_color == 0 || s_lr_depth == 0 || s_lr_frame_depth == 0) {
    s_lr_failed = true;
    switch_run_logf("[dk] low-res particles disabled: no target");
    return false;
  }
  return true;
}

// Is the layer used this frame? Auto: only when it saves more than it costs; held for half a
// second so a flickering load does not flicker the sharpness.
bool lowres_decide(float cover, int fb_w, int fb_h) {
  const LowresMode mode = lowres_mode();
  if (mode == LowresMode::Off || fb_h <= lowres_height(fb_h)) {
    return false;
  }
  s_lr_cover_max = cover > s_lr_cover_max ? cover : s_lr_cover_max;
  if (mode == LowresMode::Always || lowres_pays(cover, fb_w, fb_h, s_lr_on)) {
    s_lr_hold = 30;
  } else if (s_lr_hold > 0) {
    s_lr_hold--;
  }
  s_lr_on = s_lr_hold > 0;
  return s_lr_on;
}

// Full-screen triangle with the lowres vertex shader.
void lowres_fullscreen(DkCmdBuf cb, const DkShader& vsh, const DkShader& fsh, uint32_t tex_slot,
                       bool linear, bool write_depth) {
  DkShader const* sh[] = {&vsh, &fsh};
  dkCmdBufBindShaders(cb, DkStageFlag_GraphicsMask, sh, 2);
  DkDepthStencilState ds;
  dkDepthStencilStateDefaults(&ds);
  ds.depthTestEnable = write_depth;  // the depth write needs the test unit on; Always passes
  ds.depthWriteEnable = write_depth;
  ds.depthCompareOp = DkCompareOp_Always;
  dkCmdBufBindDepthStencilState(cb, &ds);
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  dkCmdBufBindRasterizerState(cb, &rs);
  DkColorState cs;
  dkColorStateDefaults(&cs);
  dkColorStateSetBlendEnable(&cs, 0, !write_depth);
  dkCmdBufBindColorState(cb, &cs);
  DkColorWriteState cw;
  dkColorWriteStateDefaults(&cw);
  dkColorWriteStateSetMask(&cw, 0, write_depth ? 0 : DkColorMask_RGB);
  dkCmdBufBindColorWriteState(cb, &cw);
  DkBlendState bs;  // frame = frame * layer.a + layer.rgb
  dkBlendStateDefaults(&bs);
  bs.colorBlendOp = DkBlendOp_Add;
  bs.srcColorBlendFactor = DkBlendFactor_One;
  bs.dstColorBlendFactor = DkBlendFactor_SrcAlpha;
  dkCmdBufBindBlendStates(cb, 0, &bs, 1);
  dkCmdBufBindVtxAttribState(cb, nullptr, 0);
  dkCmdBufBindVtxBufferState(cb, nullptr, 0);
  uint8_t samp = 0;
  dkpipe::find_sampler(true, true, linear, false, &samp);
  dkCmdBufBindTexture(cb, DkStage_Fragment, 0, dkMakeTextureHandle(tex_slot, samp));
  dkCmdBufDraw(cb, DkPrimitive_Triangles, 3, 1, 0, 0);
}

void lowres_begin(DkCmdBuf cb) {
  dkdev::SpriteLowresShaders sh;
  dkdev::sprite_lowres_shaders(&sh);
  // world depth written -> sampled by the depth copy
  dkCmdBufBarrier(cb, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
  DkImageView cv, dv;
  dkImageViewDefaults(&cv, (const DkImage*)dktexgpu::image_of(s_lr_color));
  dkImageViewDefaults(&dv, (const DkImage*)dktexgpu::image_of(s_lr_depth));
  dkCmdBufBindRenderTarget(cb, &cv, &dv);
  const DkViewport vp = {0.0f, 0.0f, (float)s_lr_w, (float)s_lr_h, 0.0f, 1.0f};
  const DkScissor sc = {0, 0, s_lr_w, s_lr_h};
  dkCmdBufSetViewports(cb, 0, &vp, 1);
  dkCmdBufSetScissors(cb, 0, &sc, 1);
  // no light added, frame fully visible
  dkCmdBufClearColorFloat(cb, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);
  lowres_fullscreen(cb, sh.vsh, sh.depth_fsh, dktexgpu::slot_of(s_lr_frame_depth), false, true);
}

void lowres_end(DkCmdBuf cb, int fb_w, int fb_h) {
  dkdev::SpriteLowresShaders sh;
  dkdev::sprite_lowres_shaders(&sh);
  dkCmdBufBarrier(cb, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
  dkdev::rebind_frame_target();
  const DkViewport vp = {0.0f, 0.0f, (float)fb_w, (float)fb_h, 0.0f, 1.0f};
  dkCmdBufSetViewports(cb, 0, &vp, 1);
  lowres_fullscreen(cb, sh.vsh, sh.comp_fsh, dktexgpu::slot_of(s_lr_color), true, false);
}

// The colour equation stays the draw's own; alpha accumulates how much of the frame shows through:
// alpha blending covers it (T = T * (1 - a)), additive blending leaves it alone.
void lowres_blend(DkCmdBuf cb, dkpipe::Blend b) {
  DkBlendState bs;
  dkBlendStateDefaults(&bs);
  const bool cover = b == dkpipe::Blend::StdAlpha;
  bs.colorBlendOp = DkBlendOp_Add;
  bs.srcColorBlendFactor =
      b == dkpipe::Blend::Fix128Add ? DkBlendFactor_One : DkBlendFactor_SrcAlpha;
  bs.dstColorBlendFactor = cover ? DkBlendFactor_InvSrcAlpha : DkBlendFactor_One;
  bs.alphaBlendOp = DkBlendOp_Add;
  bs.srcAlphaBlendFactor = DkBlendFactor_Zero;
  bs.dstAlphaBlendFactor = cover ? DkBlendFactor_InvSrcAlpha : DkBlendFactor_One;
  dkCmdBufBindBlendStates(cb, 0, &bs, 1);
}

}  // namespace

void set_early_z(bool on) {
  s_early_z = on;
}

void record_world(int fb_w, int fb_h, int view) {
  const FrameDraws& f = frame_draws();
  if (f.draws.empty() || !dkdev::sprite_shaders_loaded()) {
    return;
  }
  const auto& views = dkjakx::record_views();
  if (view == 1 && f.params_gpu_vp1 == 0) {
    return;
  }
  DkCmdBuf cb = dkdev::cmd_handle();
  const DkGpuAddr data = dkMemBlockGetGpuAddr(dkdev::data_mem());

  // FIX 177: decided before any state is bound (creating the layer submits its own commands)
  const LowresRun run = pick_lowres_run(f.draws);
  float cover_left = 0.f;
  const std::vector<LowresRun> runs = pick_lowres_runs(f.draws, fb_w, fb_h, &cover_left);
  auto in_run = [&](size_t i) {
    for (const LowresRun& r : runs) {
      if (i >= r.first && i < r.first + r.count) {
        return true;
      }
    }
    return false;
  };
  float cover_all = 0.f;
  for (const LowresRun& r : runs) {
    cover_all += r.cover;
  }
  const int step = lowres_steps() ? s_lr_steps.pick(cover_all) : 0;
  const bool lowres = !views.split() &&  // the layer covers the whole screen
                      lowres_decide(run.cover, fb_w, fb_h) && run.count > 0 &&
                      lowres_ready(fb_w, fb_h, step);
  s_lr_step_frames[step] += lowres ? 1 : 0;

  const auto rects = dkjakx::view_rects(views, view, fb_w, fb_h);  // whole screen unless split
  DkViewport vp = {(float)rects.viewport.x, (float)rects.viewport.y, (float)rects.viewport.w,
                   (float)rects.viewport.h, 0.0f, 1.0f};
  dkCmdBufSetViewports(cb, 0, &vp, 1);
  if (views.split()) {
    DkScissor sc = {(uint32_t)rects.scissor.x, (uint32_t)rects.scissor.y,
                    (uint32_t)rects.scissor.w, (uint32_t)rects.scissor.h};
    dkCmdBufSetScissors(cb, 0, &sc, 1);
  }
  DkShader vsh = dkdev::sprite_vsh();
  DkShader fsh = dkdev::sprite_fsh();
  DkShader const* sh[] = {&vsh, &fsh};
  // #17 (AI-assisted): without depth write, testing depth before the shader gives the same
  // picture (discard can no longer change the depth buffer) but skips hidden particle pixels.
  DkShader fsh_ez;
  const bool have_ez = s_early_z && dkdev::sprite_fsh_early(&fsh_ez);
  bool ez_bound = false;
  dkCmdBufBindImageDescriptorSet(cb, data + dkdev::desc_off() + 0x100, kTexImages);
  if (const uint32_t inv = dktexgpu::desc_invalidate_flags()) {  // FIX 159
    dkCmdBufBarrier(cb, DkBarrier_None, inv);
  }
  dkCmdBufBindSamplerDescriptorSet(cb, data + dkdev::sampler_set_off(),
                                   dkdev::sampler_set_count());
  const DkVtxBufferState vbuf = {64, 0};
  auto bind_sprite_state = [&]() {
    dkCmdBufBindShaders(cb, DkStageFlag_GraphicsMask, sh, 2);
    dkCmdBufBindVtxAttribState(cb, kSpriteAttribs, 5);
    dkCmdBufBindVtxBufferState(cb, &vbuf, 1);
  };
  bind_sprite_state();
  dkCmdBufSetPrimitiveRestart(cb, true, UINT32_MAX);
  dkCmdBufBindVtxBuffer(cb, 0, f.vert_gpu, f.vert_bytes);
  dkCmdBufBindUniformBuffer(cb, DkStage_Vertex, 7, view == 1 ? f.params_gpu_vp1 : f.params_gpu,
                            kVertParamBytes);

  const dkpipe::PipelineDesc* bound = nullptr;
  uint64_t bound_frag = 0;
  uint32_t draws = 0;
  bool in_layer = false;
  // the full-screen passes replace shaders, vertex layout and fixed state: bind ours again
  auto switch_layer = [&](bool on) {
    if (on) {
      lowres_begin(cb);
    } else {
      lowres_end(cb, fb_w, fb_h);
    }
    in_layer = on;
    bind_sprite_state();
    bound = nullptr;
    ez_bound = false;
  };
  for (size_t i = 0; i < f.draws.size(); i++) {
    const DrawCmd& c = f.draws[i];
    if (c.view != view) {
      continue;
    }
    const bool want_layer = lowres && in_run(i);
    if (want_layer != in_layer) {
      switch_layer(want_layer);
    }
    const uint32_t tex_slot = dktexgpu::slot_of(c.tex_id);
    if (tex_slot == UINT32_MAX) {
      continue;
    }
    dkpipe::DrawModeAxes ax;
    ax.depth_test = c.depth_test;
    ax.depth_op = c.depth_test ? (dkpipe::Compare)c.depth_op : dkpipe::Compare::Always;
    ax.depth_write = c.depth_write;
    ax.blend = (dkpipe::Blend)c.blend;
    ax.clamp_s = c.clamp_s;
    ax.clamp_t = c.clamp_t;
    ax.filt = c.filt;
    ax.mipmap = false;  // GL flush_sprites: setup_opengl_from_draw_mode(..., false)
    uint8_t samp = 0;
    const dkpipe::PipelineDesc* desc = dkpipe::find_for_draw_mode(ax, &samp);
    if (desc == nullptr) {
      s_misses++;
      continue;
    }
    if (desc != bound) {
      dkpipe::record_graphics_state(cb, *desc);
      if (in_layer) {
        lowres_blend(cb, ax.blend);
      }
      bound = desc;
    }
    const bool want_ez = have_ez && !c.depth_write;
    if (want_ez != ez_bound) {
      DkShader const* f = want_ez ? &fsh_ez : &fsh;
      dkCmdBufBindShaders(cb, DkStageFlag_Fragment, &f, 1);
      ez_bound = want_ez;
    }
    if (want_ez) {
      s_early_draws++;
    }
    if (c.frag_gpu != bound_frag) {
      dkCmdBufBindUniformBuffer(cb, DkStage_Fragment, 7, c.frag_gpu, kFragParamBytes);
      bound_frag = c.frag_gpu;
    }
    dkCmdBufBindTexture(cb, DkStage_Fragment, 0, dkMakeTextureHandle(tex_slot, samp));
    dkCmdBufBindIdxBuffer(cb, DkIdxFormat_Uint32, c.idx_gpu);
    dkCmdBufDrawIndexed(cb, DkPrimitive_TriangleStrip, c.idx_count, 1, 0, 0, 0);
    draws++;
  }
  if (in_layer) {
    switch_layer(false);
  }
  if (views.split()) {
    DkScissor sc = {0, 0, (uint32_t)fb_w, (uint32_t)fb_h};
    dkCmdBufSetScissors(cb, 0, &sc, 1);
  }
  s_lr_frames += lowres ? 1 : 0;
  s_frames++;
  if (s_frames == 1 || s_frames % 600 == 0) {
    switch_run_logf("[dk] sprite frame %llu: sprites=%u draws=%u/%u no_tex=%u dropped=%u "
                    "misses=%u early_z=%u mode3=%u/%llu",
                    (unsigned long long)s_frames, f.sprites, draws, (unsigned)f.draws.size(),
                    f.no_tex, f.dropped, s_misses, s_early_draws, f.mode3,
                    (unsigned long long)mode3_total());
    if (lowres_mode() != LowresMode::Off) {  // FIX 177
      switch_run_logf("[dk] low-res particles: frames=%u/600 cover now=%.2f max=%.2f run=%u/%u "
                      "layers=%u full-res cover=%.2f",
                      s_lr_frames, run.cover, s_lr_cover_max, (unsigned)run.count,
                      (unsigned)f.draws.size(), (unsigned)runs.size(), cover_left);
      if (lowres_steps()) {  // FIX 220
        const uint32_t* n = s_lr_step_frames;
        const int h = lowres_height(fb_h);
        switch_run_logf("[dk] particle layer lines (frames): %d (%u) %d (%u) %d (%u) %d (%u)",
                        dkparticles::step_height(h, 0), n[0], dkparticles::step_height(h, 1), n[1],
                        dkparticles::step_height(h, 2), n[2], dkparticles::step_height(h, 3), n[3]);
        for (uint32_t& f : s_lr_step_frames) {
          f = 0;
        }
      }
      s_lr_frames = 0;
      s_lr_cover_max = 0.f;
    }
  }
}

}  // namespace dksprite
#endif  // __SWITCH__
