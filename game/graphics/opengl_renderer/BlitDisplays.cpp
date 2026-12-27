#include "BlitDisplays.h"

#include <cmath>

#include "common/log/log.h"

#include "game/graphics/opengl_renderer/Fbo.h"
#if defined(__SWITCH__)
#include "game/switch/run_log.h"  // FIX 138 probe: same gk_run_log.txt as every bring-up line
#endif

// FIX 138 (AI-assisted): set by dkgl's first capture_begin (Switch only). Arms the
// one-shot usage logs below, so a hardware run reports whether jak3 actually issues
// each end-of-frame opcode even with the replay A/B flag absent. Log-only -- no GL
// behavior changes. The host GL build leaves it false: zero cost there.
// Lives in namespace dkgl to match the extern in dkgl_frame.cpp.
namespace dkgl {
bool g_dkgl_copyprobe = false;
}

BlitDisplays::BlitDisplays(const std::string& name, int my_id) : BucketRenderer(name, my_id) {}

// FIX 138 (AI-assisted): read-only pending view for the dkgl capture layer. Const, no
// side effects; the flags themselves are still consumed exactly where GL consumes them.
BlitPendingInfo BlitDisplays::pending_effects() const {
  BlitPendingInfo out;
  out.copy_back = m_copy_back_pending;
  out.zoom_blur = m_zoom_blur_pending;
  out.color_filter = m_color_filter_pending;
  out.slow_time = m_slow_time_pending;
  out.slow_time_amount = m_slow_time_amount;
  out.color_filter_rgba = m_color_filter;
  out.zoom_blur_params = m_zoom_blur;
  return out;
}

void BlitDisplays::init_textures(TexturePool& texture_pool, GameVersion version) {
  // set up target texture
  u32 tbp = 0;
  switch (version) {
    case GameVersion::Jak2:
      tbp = 0x3300;
      break;
    case GameVersion::Jak3:
    case GameVersion::JakX:
      tbp = 0x3300;  // assuming this for now...
      break;
    default:
      ASSERT_NOT_REACHED();
  }

  m_copier = std::make_unique<FramebufferCopier>();
  TextureInput in;
  in.gpu_texture = m_copier->texture();
  in.w = 32;
  in.h = 32;
  in.debug_page_name = "PC-BLIT";
  in.debug_name = fmt::format("blit-display");
  in.id = texture_pool.allocate_pc_port_texture(version);
  m_gpu_tex = texture_pool.give_texture_and_load_to_vram(in, tbp);
  m_tbp = tbp;
}

void BlitDisplays::render(DmaFollower& dma,
                          SharedRenderState* render_state,
                          ScopedProfilerNode& prof) {
  // loop through all data
  while (dma.current_tag_offset() != render_state->next_bucket) {
    auto data = dma.read_and_advance();

    if (data.vifcode0().kind == VifCode::Kind::PC_PORT) {
      switch (data.vifcode0().immediate) {
        case 0x10: {  // copy buffer->texture (tbp in vif1)
          u32 tbp = data.vifcode1().immediate;
          ASSERT_MSG(tbp == m_tbp, fmt::format("unexpected tbp {}", tbp));
          // copy buffer texture -> custom texture
          m_copier->copy_now(render_state->render_fb_w, render_state->render_fb_h,
                             render_state->render_fb);
          render_state->texture_pool->move_existing_to_vram(m_gpu_tex, m_tbp);
          // FIX 141 (AI-assisted): re-link the tbp slot after the capture. The old
          // manual m_gpu_tex->w/h assignment kept the record size fresh but left the
          // slot's texture id pointing at the boot-time dk image: on dkgl the
          // glTexImage2D resize inside copy_now respecifies the copier texture, which
          // drops its materialized dktexgpu id and materializes a NEW image at the
          // blit. GL texture names survive the resize; dkgl image ids do not, so the
          // quads sampling this tbp (jak2 save-menu backdrop) drew the stale image =
          // corrupted picture. update_gl_texture re-resolves the CURRENT id (via the
          // T105 pool_id seam) and sets the record w/h -- the TextureAnimator pattern.
          render_state->texture_pool->update_gl_texture(m_gpu_tex, render_state->render_fb_w,
                                                        render_state->render_fb_h,
                                                        (GLuint)m_copier->texture());

        } break;
        case 0x11: {
          // this case is "do nothing" on PS2 because the countdown is nonzero.
          // On the PS2, there were two framebuffers. The first was where triangles were directly
          // rendered to. Then, this was copied to the final buffer. These buffers were slightly
          // different resolution.

          // On PC, we don't imitate this 2-buffer setup. So in cases where the original game
          // skipped doing a copy, it would render to the first buffer but never copy to the second.
          // On PC, we set this flag which means that after rendering is finished we copy the saved
          // buffer back.
          m_copy_back_pending = true;
          // FIX 138 probe (AI-assisted): log-only. FIX 148: budget 30 (menu-mode on/off timing).
          if (dkgl::g_dkgl_copyprobe) {
            static int s_budget = 30;
            if (s_budget > 0) {
              s_budget--;
#if defined(__SWITCH__)
              switch_run_logf("[copyprobe] 0x11 copy_back pending (restore PC-BLIT at frame end)");
#endif
            }
          }
        } break;
        case 0x13: {
          // copy from render buffer
          m_blur_old_copier.copy_now(render_state->render_fb_w, render_state->render_fb_h,
                                     render_state->render_fb);

          memcpy(&m_zoom_blur, data.data, sizeof(PcZoomBlur));
          m_zoom_blur_pending = true;
          // FIX 138 probe (AI-assisted): log-only, one shot, with the effect params.
          if (dkgl::g_dkgl_copyprobe) {
            static bool s_logged = false;
            if (!s_logged) {
              s_logged = true;
#if defined(__SWITCH__)
              switch_run_logf(
                  "[copyprobe] 0x13 zoom_blur: texels %d pos %.1f,%.1f alpha_current %.3f "
                  "is_2d %u",
                  (int)m_zoom_blur.texels, m_zoom_blur.pos.x(), m_zoom_blur.pos.y(),
                  m_zoom_blur.alpha_current, (unsigned)m_zoom_blur.is_2d);
#endif
            }
          }
        } break;
        case 0x14: {
          m_color_filter_pending = true;
          memcpy(m_color_filter.data(), data.data, sizeof(math::Vector4f));
          // FIX 138 probe (AI-assisted): log-only. FIX 148: log each change > 0.05 (budget 60)
          // so the HW log shows the whole jak3 death tint / fade-back curve, not just frame 1.
          if (dkgl::g_dkgl_copyprobe) {
            static int s_budget = 60;
            static math::Vector4f s_last(-1.f, -1.f, -1.f, -1.f);
            const math::Vector4f d = m_color_filter - s_last;
            if (s_budget > 0 && (std::abs(d.x()) > 0.05f || std::abs(d.y()) > 0.05f ||
                                 std::abs(d.z()) > 0.05f)) {
              s_budget--;
              s_last = m_color_filter;
#if defined(__SWITCH__)
              switch_run_logf("[copyprobe] 0x14 color_filter rgba %.2f %.2f %.2f %.2f",
                               m_color_filter.x(), m_color_filter.y(), m_color_filter.z(),
                               m_color_filter.w());
#endif
            }
          }
        } break;
        case 0x15: {  // slow-time
          m_blur_old_copier.copy_now(render_state->render_fb_w, render_state->render_fb_h,
                                     render_state->render_fb);
          m_slow_time_pending = true;
          memcpy(&m_slow_time_amount, data.data, sizeof(float));
          // FIX 138 probe (AI-assisted): log-only, one shot.
          if (dkgl::g_dkgl_copyprobe) {
            static bool s_logged = false;
            if (!s_logged) {
              s_logged = true;
#if defined(__SWITCH__)
              switch_run_logf("[copyprobe] 0x15 slow_time: amount %.3f", m_slow_time_amount);
#endif
            }
          }
        } break;
        case 0x16: {
          // only Jak X sends this
          if (render_state->version == GameVersion::JakX) {
            ASSERT(data.size_bytes == sizeof(PcMotionBlur));
            memcpy(&m_motion_blurs.emplace_back(), data.data, sizeof(PcMotionBlur));
          }
        } break;
      }
    }
  }

  // after reading the framebuffer, clear it.
  // The upcoming sky renderer bucket will clear it, but can't clear stuff in the letterbox regions,
  // so we manually do the clear here. Note that we need to clear the window (framebuffer 0) in case
  // the resolution/aspect/size changed, and there is a different letterbox than last frame.
#if defined(__SWITCH__)
  // FIX 93 (AI-assisted): the jak2 twin of FIX 13. Touching fb 0 here makes the EGL driver
  // acquire the next swapchain image at the START of the frame, blocking the render thread
  // before any bucket work (f91 city capture: `blit` bucket 4.55 ms avg with 0 draws).
  // do_pcrtc_effects performs this clear right before the final window blit instead.
  render_state->deferred_window_clear = true;
#else
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glClearColor(0.0, 0.0, 0.0, 0.0);
  glClearDepthf(0.0f);
  glDepthMask(GL_TRUE);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  glDisable(GL_BLEND);
#endif

  glBindFramebuffer(GL_FRAMEBUFFER, render_state->render_fb);
  glClearColor(0.0, 0.0, 0.0, 0.0);
  glClearDepthf(0.0f);
  glClearStencil(0);
  glDepthMask(GL_TRUE);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  glDisable(GL_BLEND);
  render_state->stencil_dirty = false;
}

void BlitDisplays::do_copy_back(SharedRenderState* render_state, ScopedProfilerNode& prof) {
  if (m_copy_back_pending) {
    if (render_state->render_fb_w == m_copier->width() &&
        render_state->render_fb_h == m_copier->height()) {
      m_copier->copy_back_now(render_state->render_fb_w, render_state->render_fb_h,
                              render_state->render_fb);
    }
    m_copy_back_pending = false;
  } else if (m_zoom_blur_pending) {
    do_zoom_blur(render_state, prof);
    m_zoom_blur_pending = false;
  } else if (m_slow_time_pending) {
    do_slow_time(render_state, prof);
    m_slow_time_pending = false;
  }
}

void BlitDisplays::do_zoom_blur(SharedRenderState* render_state, ScopedProfilerNode& prof) {
  const float texels = m_zoom_blur.texels;
  // this is computing texture coordinates that zoom by texels, and offset by pos
  // the reason to limit only in non-2d is not understood.

  float xmin, xmax, ymin, ymax;
  if (m_zoom_blur.is_2d) {
    const float f2_0 = (texels / 512.f) * m_zoom_blur.pos.x();
    const float f0_6 = 512.f - (texels - f2_0);
    const float f3_1 = (texels / 416.f) * m_zoom_blur.pos.y();
    const float f1_4 = 416.f - (texels - f3_1);

    xmin = f2_0 / 512.f;
    xmax = (f0_6 - 1.f) / 512.f;
    ymin = f3_1 / 416.f;
    ymax = (f1_4 - 1.f) / 416.f;

  } else {
    const float f1_10 = (texels / 512.f) * m_zoom_blur.pos.x();
    const float f2_8 = std::max(0.f, std::min(f1_10, texels));
    const float f0_22 = 512.f - (texels - f2_8);
    const float f3_4 = (texels / 416.f) * m_zoom_blur.pos.y();
    const float f3_6 = std::max(0.f, std::min(f3_4, texels));
    const float f1_16 = 416.f - (texels - f3_6);

    xmin = f2_8 / 512.f;
    xmax = (f0_22 - 1.f) / 512.f;
    ymin = f3_6 / 416.f;
    ymax = (f1_16 - 1.f) / 416.f;
  }

  // FIX 50 (AI-assisted): capture only the region this effect actually samples.
  // The old code blitted the ENTIRE framebuffer here and then sampled the
  // xmin/xmax/ymin/ymax sub-rectangle below - on Tegra that is a full-screen tile
  // resolve per call, and this function runs on its own plus again via
  // do_copy_back. The sampled rect is in 512x416 "texel" space, so map it back to
  // framebuffer pixels before copying.
  {
    const float sx0 = std::max(0.f, std::min(1.f, xmin));
    const float sy0 = std::max(0.f, std::min(1.f, ymin));
    const float sx1 = std::max(0.f, std::min(1.f, xmax));
    const float sy1 = std::max(0.f, std::min(1.f, ymax));
    m_blur_new_copier.copy_region_now(
        render_state->render_fb_w, render_state->render_fb_h, render_state->render_fb,
        (int)(sx0 * render_state->render_fb_w), (int)(sy0 * render_state->render_fb_h),
        (int)(sx1 * render_state->render_fb_w), (int)(sy1 * render_state->render_fb_h));
  }

  // clear screen
  glBindFramebuffer(GL_FRAMEBUFFER, render_state->render_fb);
  glClearColor(0.0, 0.0, 0.0, 0.0);
  glClear(GL_COLOR_BUFFER_BIT);

  // GL Setup
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
  glBlendEquation(GL_FUNC_ADD);
  glBindTexture(GL_TEXTURE_2D, m_blur_old_copier.texture());

  // draw old image
  m_fullscreen_tex_draw.draw(m_zoom_blur.color.cast<float>() / 128.f, math::Vector2f{xmin, ymin},
                             math::Vector2f{xmax, ymax}, render_state, prof);

  // draw new image on top of it
  glBindTexture(GL_TEXTURE_2D, m_blur_new_copier.texture());
  m_fullscreen_tex_draw.draw(math::Vector4f{1.f, 1.f, 1.f, m_zoom_blur.alpha_current},
                             math::Vector2f{0, 0}, math::Vector2f{1, 1}, render_state, prof);
}

void BlitDisplays::do_slow_time(SharedRenderState* render_state, ScopedProfilerNode& prof) {
  // FIX 147 (AI-assisted): always capture. The FIX 50 holds() dedupe never expired, so
  // after the first capture every later frame reused that one stale image.
  m_blur_new_copier.copy_now(render_state->render_fb_w, render_state->render_fb_h,
                             render_state->render_fb);

  // clear screen
  glBindFramebuffer(GL_FRAMEBUFFER, render_state->render_fb);
  glClearColor(0.0, 0.0, 0.0, 0.0);
  glClear(GL_COLOR_BUFFER_BIT);

  // GL Setup
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBindTexture(GL_TEXTURE_2D, m_blur_old_copier.texture());

  // draw old image
  m_fullscreen_tex_draw.draw({1.f, 1.f, 1.f, 1.f}, math::Vector2f{0, 0}, math::Vector2f{1, 1},
                             render_state, prof);
  glBindTexture(GL_TEXTURE_2D, m_blur_new_copier.texture());
  m_slow_time_effect.draw(m_slow_time_amount, render_state, prof);
}

void BlitDisplays::draw_debug_window() {
#if !defined(__SWITCH__)
  // glGetTexLevelParameteriv doesn't exist in GLES; debug-window-only tooling.
  glBindTexture(GL_TEXTURE_2D, m_copier->texture());
  int w, h;
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
  ImGui::Image((ImTextureID)(intptr_t)m_copier->texture(), ImVec2(w, h));
#endif
}

namespace {
#ifdef __SWITCH__
constexpr int kMotionBlurDivisor = 2;
#else
constexpr int kMotionBlurDivisor = 1;
#endif
}  // namespace

void BlitDisplays::apply_motion_blur(SharedRenderState* render_state, ScopedProfilerNode& prof) {
  if (m_motion_blurs.empty()) {
    return;
  }
  const int fb_w = render_state->render_fb_w;
  const int fb_h = render_state->render_fb_h;
  auto& shader = render_state->shaders[ShaderId::MOTION_BLUR];

  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendEquation(GL_FUNC_ADD);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);

  for (const auto& blur : m_motion_blurs) {
    // FIX 210: half-size source on the Switch (360p in handheld). Only blurred pixels come from it.
    m_motion_blur_copier.copy_scaled_now(fb_w, fb_h, render_state->render_fb,
                                         fb_w / kMotionBlurDivisor, fb_h / kMotionBlurDivisor);
    glBindFramebuffer(GL_FRAMEBUFFER, render_state->render_fb);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_motion_blur_copier.texture());

    const float x = (float)blur.min_x / blur.full_sx;
    const float w = (float)blur.sx / blur.full_sx;
    const float h = (float)blur.sy / blur.full_sy;
    const float y = 1.f - (float)blur.min_y / blur.full_sy - h;
    glViewport(std::lround(x * fb_w), std::lround(y * fb_h), std::lround(w * fb_w),
               std::lround(h * fb_h));

    shader.activate();
    glUniform4f(glGetUniformLocation(shader.id(), "rect"), x, y, w, h);
    glUniform2f(glGetUniformLocation(shader.id(), "pixel"), blur.direction / blur.blur_sx,
                blur.direction / blur.blur_sy);
    glUniform2f(glGetUniformLocation(shader.id(), "blur_size"), blur.blur_sx, blur.blur_sy);
    glUniform1f(glGetUniformLocation(shader.id(), "amount"), blur.amount);
    m_fullscreen_tex_draw.draw_bound_shader(prof);
  }
  m_motion_blurs.clear();
  glViewport(0, 0, fb_w, fb_h);
}

void BlitDisplays::apply_color_filter(SharedRenderState* render_state, ScopedProfilerNode& prof) {
  if (m_color_filter_pending) {
    // if the multiplier is >1, the only way I see to do this is copy and redraw the whole screen.
    // doing the fullscreen draw also seems to cause alpha-related issues - the debug menu
    // background stops showing up.
    // FIX 147 (AI-assisted): the FIX 50 holds() dedupe never expired, so the filter
    // redrew the FIRST captured frame forever: jak3's resetter tint (1.25 .875 .25) at a
    // death froze the screen (black on Switch). Always capture this frame. A filter
    // within 1/255 of white is invisible in 8-bit colour, so skip its full-screen copy
    // (the resetter's fade-back can stop just short of exactly 1.0).
    m_color_filter_pending = false;
    const auto near_one = [](float v) { return std::abs(v - 1.f) < (1.f / 255.f); };
    if (near_one(m_color_filter.x()) && near_one(m_color_filter.y()) &&
        near_one(m_color_filter.z())) {
      return;
    }
    m_blur_new_copier.copy_now(render_state->render_fb_w, render_state->render_fb_h,
                               render_state->render_fb);
    glDisable(GL_DEPTH_TEST);
    glBindTexture(GL_TEXTURE_2D, m_blur_new_copier.texture());
    m_fullscreen_tex_draw.draw(m_color_filter, math::Vector2f{0, 0}, math::Vector2f{1, 1},
                               render_state, prof);
  }
}
