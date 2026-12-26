#pragma once

#include <string>
#include <vector>

#include "common/dma/dma_chain_read.h"
#include "common/dma/gs.h"

#include "game/graphics/opengl_renderer/BucketRenderer.h"
#include "game/graphics/opengl_renderer/car_paint_cache.h"
#include "game/graphics/pipelines/opengl.h"

class CarTextureRenderer {
 public:
  CarTextureRenderer();
  ~CarTextureRenderer();
  CarTextureRenderer(const CarTextureRenderer&) = delete;
  CarTextureRenderer& operator=(const CarTextureRenderer&) = delete;

  void handle_direct(const DmaTransfer& data, SharedRenderState* render_state);
  void set_level(const char* name);
  void finish();
  void reset_stats() {  // once per frame
    m_layer_count = 0;
    m_frame++;
  }
  int layer_count() const { return m_layer_count; }

 private:
  void set_target(const GsFrame& frame, int game_w, int game_h, SharedRenderState* render_state);
  void draw_layer(const DmaTransfer& data, SharedRenderState* render_state);
  void end_target();
  void paint_layer(GLuint tex, const math::Vector<u32, 4>& color, const GsTest& test, const GsAlpha& alpha);

  struct Layer {
    GLuint tex;
    math::Vector<u32, 4> color;
    GsTest test;
    GsAlpha alpha;
  };

  GLuint m_framebuffer = 0;
  GLuint m_vao = 0;
  GLuint m_vertex_buffer = 0;

  GLuint m_target = 0;
  int m_target_w = 0, m_target_h = 0;
  u64 m_target_load_id = 0;
  std::vector<Layer> m_layers;  // of m_target, painted in end_target if they are new
  CarPaintCache m_cache;
  u64 m_frame = 0;
  SharedRenderState* m_render_state = nullptr;
  std::string m_level;
  bool m_saved_state = false;
  GLint m_old_viewport[4] = {0, 0, 0, 0};
  GLint m_old_framebuffer = 0;

  GsTex0 m_tex0;
  GsTest m_test;
  GsAlpha m_alpha;
  int m_layer_count = 0;
};
