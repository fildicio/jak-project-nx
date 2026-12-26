#include "VisDataHandler.h"

#include "background/background_common.h"
#include "viewport_math.h"

#if defined(__SWITCH__)
#include "game/switch/imgui_stub.h"
#else
#include "third-party/imgui/imgui.h"
#endif

VisDataHandler::VisDataHandler(const std::string& name, int my_id) : BucketRenderer(name, my_id) {}

void VisDataHandler::draw_debug_window() {
  ImGui::Checkbox("Count Visible?", &m_count_vis);
  for (int i = 0; i < kMaxLevels; i++) {
    const auto& stats = m_stats[i];
    if (stats.has_vis) {
      if (m_count_vis) {
        ImGui::Text("[%d] %d visible", i, stats.num_visible);
      } else {
        ImGui::Text("[%d] has vis", i);
      }
    }
  }
}

int bitcount(const u8* data) {
  int result = 0;
  for (int byte = 0; byte < 16 * 128; byte++) {
    u8 val = data[byte];
    for (int i = 0; i < 8; i++) {
      if (val & 1) {
        result++;
      }
      val >>= 1;
    }
  }
  return result;
}

void VisDataHandler::render(DmaFollower& dma,
                            SharedRenderState* render_state,
                            ScopedProfilerNode& /*prof*/) {
  // reset stats
  for (auto& stats : m_stats) {
    stats = LevelStats();
  }
  render_state->game_screen_height = 0;
  render_state->current_viewport = -1;
  render_state->num_viewports = 1;
  if (dma.current_tag_offset() == render_state->next_bucket) {
    return;
  }

  // skip bucket start
  dma.read_and_advance();

  if (dma.current_tag_offset() == render_state->next_bucket) {
    return;
  }

  const int max_viewports =
      render_state->version == GameVersion::JakX ? SharedRenderState::MAX_VIEWPORTS : 1;
  m_num_viewports = 0;
  for (int vp = 0; vp < max_viewports; vp++) {
    auto* occlusion_vis = render_state->viewport_occlusion_vis[vp];
    for (int i = 0; i < render_state->num_vis_to_copy; i++) {
      auto vis_data = dma.read_and_advance();
      u32 vif0 = vis_data.vif0();
      memcpy(render_state->fog_color.data(), &vif0, 4);
      if (vis_data.vifcode1().kind != VifCode::Kind::PC_PORT) {
        break;
      }
      bool has_vis = vis_data.size_bytes == 128 * 16 && render_state->use_occlusion_culling;
      if (has_vis) {
        memcpy(occlusion_vis[i].data, vis_data.data, 128 * 16);
        occlusion_vis[i].valid = true;
      }
      if (vp == 0) {
        m_stats[i].has_vis = has_vis;
        m_stats[i].num_visible = has_vis && m_count_vis ? bitcount(occlusion_vis[i].data) : -1;
      }

      auto next = dma.read_and_advance();
      ASSERT(next.size_bytes == 0);
    }

    if (dma.current_tag_offset() != render_state->next_bucket) {
      // we have some fallback data to use.
      auto pc_port_data_dma = dma.read_and_advance();
      ASSERT(pc_port_data_dma.size_bytes == sizeof(TfragPcPortData));
      memcpy(&m_pc_port_data[vp], pc_port_data_dma.data, sizeof(TfragPcPortData));
      if (vp == 0) {
        update_render_state_from_pc_settings(render_state, m_pc_port_data[vp]);
      }
      if (render_state->version == GameVersion::JakX) {
        auto rect_dma = dma.read_and_advance();
        ASSERT(rect_dma.size_bytes == sizeof(m_viewport_rect[vp]));
        memcpy(m_viewport_rect[vp], rect_dma.data, sizeof(m_viewport_rect[vp]));
        render_state->game_screen_height = m_viewport_rect[vp][5];
      }
      m_num_viewports = vp + 1;
      render_state->num_viewports = m_num_viewports;

      auto next = dma.read_and_advance();
      ASSERT(next.size_bytes == 0);
    }

    if (dma.current_tag_offset() == render_state->next_bucket) {
      break;
    }
  }

  while (dma.current_tag_offset() != render_state->next_bucket) {
    dma.read_and_advance();
    ASSERT(false);
  }
}

void VisDataHandler::select_viewport(SharedRenderState* render_state, int viewport) {
  if (viewport >= m_num_viewports || m_num_viewports < 2) {
    return;
  }
  const int fb_w = render_state->render_fb_w;
  const int fb_h = render_state->render_fb_h;
  render_state->current_viewport = viewport;
  render_state->viewport_height = viewport < 0 ? 0 : m_viewport_rect[viewport][3];
  if (viewport < 0) {
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, fb_w, fb_h);
    return;
  }
  const auto rects = compute_viewport_gl_rects(m_viewport_rect[viewport], fb_w, fb_h);
  glEnable(GL_SCISSOR_TEST);
  glScissor(rects.scissor[0], rects.scissor[1], rects.scissor[2], rects.scissor[3]);
  glViewport(rects.viewport[0], rects.viewport[1], rects.viewport[2], rects.viewport[3]);
  render_state->occlusion_vis = render_state->viewport_occlusion_vis[viewport];
  render_state->has_pc_data = false;
  update_render_state_from_pc_settings(render_state, m_pc_port_data[viewport]);
}
