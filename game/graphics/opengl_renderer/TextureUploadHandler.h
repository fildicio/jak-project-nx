#pragma once

#include "game/graphics/opengl_renderer/BucketRenderer.h"
#include "game/graphics/opengl_renderer/CarTextureRenderer.h"
#include "game/graphics/opengl_renderer/DirectRenderer.h"
#include "game/graphics/opengl_renderer/TextureAnimator.h"
#include "game/graphics/texture/TexturePool.h"

/*!
 * Jak X (AI-assisted): skip a texture animation block, after its start packet (PC_PORT 12) was read
 * and up to and including its FINISH_ARRAY (PC_PORT 13). Used when nobody animates here (Switch: the
 * native walk already ran the animator). The end marker must not be left in the chain, because the
 * car texture bucket uses the same code 13 for "level name". Never reads past end_offset.
 * Returns false if the block had no end marker.
 */
inline bool skip_texture_anim_block(DmaFollower& dma, u32 end_offset) {
  while (!dma.ended() && dma.current_tag_offset() != end_offset) {
    const auto vif0 = dma.read_and_advance().vifcode0();
    if (vif0.kind == VifCode::Kind::PC_PORT && vif0.immediate == 13) {
      return true;
    }
  }
  return false;
}

/*!
 * The TextureUploadHandler receives textures uploads in the DMA chain and updates the TexturePool.
 * The actual textures are preconverted and provided by the loader, so this just updates tables that
 * tell the renderers which OpenGL texture goes with PS2 VRAM addresses.
 */
class TextureUploadHandler : public BucketRenderer {
 public:
  TextureUploadHandler(const std::string& name,
                       int my_id,
                       std::shared_ptr<TextureAnimator> texture_animator,
                       bool add_direct = false,
                       bool add_car_textures = false);
  void render(DmaFollower& dma, SharedRenderState* render_state, ScopedProfilerNode& prof) override;
  void draw_debug_window() override;
  bool empty() const override;
  void set_fake_uploads(bool v) { m_fake_uploads = v; }  // dkgl: uploads done by the native walk

 private:
  struct TextureUpload {
    u64 page;
    s64 mode;
  };
  void flush_uploads(std::vector<TextureUpload>& uploads, SharedRenderState* render_state);
  bool m_fake_uploads = false;
  int m_upload_count = 0;
  std::shared_ptr<TextureAnimator> m_texture_animator;
  std::unique_ptr<DirectRenderer> m_direct;
  std::unique_ptr<CarTextureRenderer> m_car_textures;
};
