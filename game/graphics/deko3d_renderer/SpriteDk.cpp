#include "game/graphics/deko3d_renderer/SpriteDk.h"

// T79 (AI-assisted): deko3d Sprite3 CPU half. Port of GL Sprite3::render_jak1 (normal sprites)
// + TextureUploadHandler::render (VRAM uploads) for jak1.
// DK_HOST_REPLAY: test/test_dk_sprite_replay.cpp compiles this file on the Mac.
#if defined(__SWITCH__) || defined(DK_HOST_REPLAY)
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

#include "common/dma/dma_chain_read.h"
#include "common/dma/gs.h"
#include "common/versions/versions.h"  // J3 (jak3 bringup): set_game corner-order pick

#include "game/graphics/deko3d_renderer/PipelineTable.h"
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/dk_buffer_pool.h"
#include "game/graphics/opengl_renderer/sprite/sprite_common.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/switch/run_log.h"

namespace dksprite {
namespace {

constexpr int kSpritesPerChunk = 48;               // GL Sprite3::SPRITES_PER_CHUNK
constexpr uint32_t kMaxSprites = 1920 * 12;         // GL SPRITE_RENDERER_MAX_SPRITES
constexpr int kSlots = 3;                           // ring slots, same reason as MercDk

std::vector<Vertex> s_verts;
std::vector<uint32_t> s_idx;
std::vector<Batch> s_batches;
SpriteVertParams s_view_params[2];  // per viewport (Jak X split screen; else only [0])
int s_view = 0;                     // viewport of the bucket being walked
CaptureStats s_stats;
FrameDraws s_frame;

// ---- GL Sprite3 bucketing state (m_sprite_buckets / m_bucket_list) ----
struct Bucket {
  std::vector<uint32_t> ids;
  uint32_t tex_id = 0;
};
std::map<uint64_t, Bucket> s_buckets;
std::vector<uint64_t> s_bucket_order;
DrawMode s_default_mode;
DrawMode s_mode;
uint32_t s_tbp = 0;
LookupFn s_lookup = nullptr;
bool s_logged_mode3 = false;  // FIX 142 probe: first rendermode-3 sprite dump is one-shot
u64 s_mode3_total = 0;        // FIX 142 probe: cumulative rendermode-3 sprites since boot
float s_near_fade_end = 0.f;  // #17: 0 = off (GL behaviour)
LowresMode s_lowres = LowresMode::Off;  // FIX 177
int s_lowres_h = 0;  // 0 = by screen
AnimFn s_anim = nullptr;      // T125: PC_PORT imm-12 -> texture animator
GlowFn s_glow = nullptr;      // T126: jak2 glow section -> GL GlowRenderer via dkgl
DistortFn s_distort = nullptr;  // T127: jak2 distort section -> GL distorter via dkgl
bool s_jak2 = false;          // §7.2 particles: walking GL Sprite3::render_jak2's layout
bool s_jak3 = false;          // J3 (jak3): flag&0x30 corner order (GL Sprite3 render_2d)
bool s_jakx = false;          // Jak X: 2 qw frame setup, TEST_1 in the adgif clamp slot

void init_default_mode() {
  s_default_mode = DrawMode();
  s_default_mode.disable_depth_write();
  s_default_mode.set_depth_test(GsTest::ZTest::GEQUAL);
  s_default_mode.set_alpha_blend(DrawMode::AlphaBlend::SRC_DST_SRC_DST);
  s_default_mode.set_aref(38);
  s_default_mode.set_alpha_test(DrawMode::AlphaTest::GEQUAL);
  s_default_mode.set_alpha_fail(GsTest::AlphaFail::FB_ONLY);
  s_default_mode.set_at(true);
  s_default_mode.set_zt(true);
  s_default_mode.set_ab(true);
}

// GL flush_sprites: close the current buckets into draw batches (first-seen order).
void flush(bool hud) {
  for (uint64_t key : s_bucket_order) {
    Bucket& b = s_buckets[key];
    Batch bt;
    bt.idx_first = (uint32_t)s_idx.size();
    bt.idx_count = (uint32_t)b.ids.size();
    bt.tex_id = b.tex_id;
    bt.view = (uint8_t)s_view;
    bt.mode = (uint32_t)(key & 0xffffffff);
    bt.hud = hud;
    s_idx.insert(s_idx.end(), b.ids.begin(), b.ids.end());
    s_batches.push_back(bt);
  }
  s_buckets.clear();
  s_bucket_order.clear();
}

// GL update_mode_from_alpha1. Unknown combos keep SRC_DST_SRC_DST (GL asserts).
void mode_from_alpha(uint64_t val, DrawMode& mode) {
  GsAlpha reg(val);
  using B = GsAlpha::BlendMode;
  const auto a = reg.a_mode(), b = reg.b_mode(), c = reg.c_mode(), d = reg.d_mode();
  if (a == B::SOURCE && b == B::DEST && c == B::SOURCE && d == B::DEST) {
    mode.set_alpha_blend(DrawMode::AlphaBlend::SRC_DST_SRC_DST);
  } else if (a == B::SOURCE && b == B::ZERO_OR_FIXED && c == B::SOURCE && d == B::DEST) {
    mode.set_alpha_blend(DrawMode::AlphaBlend::SRC_0_SRC_DST);
  } else if (a == B::SOURCE && b == B::ZERO_OR_FIXED && c == B::ZERO_OR_FIXED && d == B::DEST) {
    mode.set_alpha_blend(DrawMode::AlphaBlend::SRC_0_FIX_DST);
  } else if (a == B::SOURCE && b == B::DEST && c == B::ZERO_OR_FIXED && d == B::DEST) {
    mode.set_alpha_blend(DrawMode::AlphaBlend::SRC_DST_FIX_DST);
  } else if (a == B::ZERO_OR_FIXED && b == B::SOURCE && c == B::SOURCE && d == B::DEST) {
    mode.set_alpha_blend(DrawMode::AlphaBlend::ZERO_SRC_SRC_DST);
  } else {
    mode.set_alpha_blend(DrawMode::AlphaBlend::SRC_DST_SRC_DST);
  }
}

// GL do_block_common for one chunk (mode: 1 = 2D, 2 = HUD, 3 = 3D).
void do_block(uint16_t mode, uint32_t count, const SpriteVecData2d* vec, const AdGifData* adgif) {
  s_mode = s_default_mode;
  for (uint32_t i = 0; i < count; i++) {
    // GL do_block_common (version > Jak1): glow sprites carry matrix -1 and are skipped
    // (jak2 microcode: ibltz vi08). They belong to the GlowRenderer, not drawn here.
    if (s_jak2 && SpriteVecData2d(vec[i]).matrix() == -1) {  // matrix() is non-const
      continue;
    }
    const AdGifData& ag = adgif[i];
    GsTex0 tex0(ag.tex0_data);
    s_tbp = tex0.tbp0();
    s_mode.set_tcc(tex0.tcc());
    GsTex1 tex1(ag.tex1_data);
    s_mode.set_filt_enable(tex1.mmag());
    if (GsRegisterAddress(ag.clamp_addr) == GsRegisterAddress::ZBUF_1) {
      GsZbuf z(ag.clamp_data);
      s_mode.set_depth_write_enable(!z.zmsk());
    } else if (s_jakx && GsRegisterAddress(ag.clamp_addr) == GsRegisterAddress::TEST_1) {
      // GL Sprite3::handle_test
      const GsTest reg(ag.clamp_data);
      s_mode.set_depth_test(reg.ztest());
      s_mode.set_depth_write_enable(
          !(reg.alpha_test_enable() && reg.alpha_test() == GsTest::AlphaTest::NEVER));
    } else {
      s_mode.set_clamp_s_enable(ag.clamp_data & 0b001);
      s_mode.set_clamp_t_enable(ag.clamp_data & 0b100);
    }
    mode_from_alpha(ag.alpha_data, s_mode);
    // FIX 142 probe (AI-assisted): the PeaceMaker/Vulcan L2 electric ray (draw-beam,
    // gun-util.gc) draws as 3D sparticles = rendermode 3. Count them and dump the first
    // one -- placed AFTER the adgif state is applied so the mode fields are this
    // sprite's, not the previous one's. The next HW run shows whether beam data reaches
    // SpriteDk and with what texture/state (the 2026-11-20 run had no per-mode view).
    if (mode == 3) {
      s_stats.count_3d++;
      s_mode3_total++;
      if (!s_logged_mode3) {
        s_logged_mode3 = true;
        SpriteVecData2d vdp = vec[i];
        switch_run_logf(
            "[dk] sprite mode3 first: count %u tbp %u tex %u pos %.2f %.2f %.2f sx %.3f "
            "quat %.3f %.3f %.3f sy %.3f rgba %d %d %d %d flag 0x%x matrix %d "
            "mode 0x%08x dwrite %d zt %d ab %d aref %d clamp %d%d",
            count, s_tbp, s_lookup ? s_lookup(s_tbp) : 0, vdp.xyz_sx.x(), vdp.xyz_sx.y(),
            vdp.xyz_sx.z(), vdp.xyz_sx.w(), vdp.flag_rot_sy.x(), vdp.flag_rot_sy.y(),
            vdp.flag_rot_sy.z(), vdp.flag_rot_sy.w(), (int)vdp.rgba.x() & 0xff,
            (int)vdp.rgba.y() & 0xff, (int)vdp.rgba.z() & 0xff, (int)vdp.rgba.w() & 0xff,
            vdp.flag(), vdp.matrix(), s_mode.as_int(), (int)s_mode.get_depth_write_enable(),
            (int)s_mode.get_zt_enable(), (int)s_mode.get_ab_enable(), s_mode.get_aref(),
            (int)s_mode.get_clamp_s_enable(), (int)s_mode.get_clamp_t_enable());
      }
    }

    if (s_verts.size() / 4 >= kMaxSprites) {
      s_stats.capped++;
      continue;
    }
    // AI-assisted: key on the texture resolved NOW, not on the tbp. The game reloads the same
    // tbp with other textures later in the bucket; a tbp key reused the first texture for
    // them (green picture boxes on cannon/gun particles).
    const uint32_t tex_id = s_lookup ? s_lookup(s_tbp) : 0;
    const uint64_t key = ((uint64_t)tex_id << 32) | s_mode.as_int();
    auto it = s_buckets.find(key);
    if (it == s_buckets.end()) {
      it = s_buckets.emplace(key, Bucket()).first;
      it->second.tex_id = tex_id;
      s_bucket_order.push_back(key);
    }
    const uint32_t v0 = (uint32_t)s_verts.size();
    it->second.ids.insert(it->second.ids.end(), {v0, v0 + 1, v0 + 2, v0 + 3, UINT32_MAX});

    SpriteVecData2d vd = vec[i];
    Vertex v = {};
    memcpy(v.xyz_sx, vd.xyz_sx.data(), 16);
    memcpy(v.quat_sy, vd.flag_rot_sy.data(), 16);
    for (int c = 0; c < 4; c++) {
      // ftoi'd in the original game; the VIF drops the upper bits on pack.
      v.rgba[c] = (float)((int)vd.rgba[c] & 0xff) / 255.f;
    }
    v.flags_matrix[0] = (uint16_t)vd.flag();
    v.flags_matrix[1] = (uint16_t)vd.matrix();
    v.info[1] = s_mode.get_tcc_enable();
    v.info[3] = mode;
    // GL corner order 0, 1, 3, 2 (PC swaps the last two for the strip).
    static const uint16_t kCorner[4] = {0, 1, 3, 2};
    // J3 (AI-assisted, jak3): GL Sprite3 render_2d re-maps the corner order from the
    // sprite flag bits 0x30 ("note that PC swaps the last two vertices", Sprite3.cpp).
    // 0x10 is the default 0,1,3,2; 0x20 -> 3,2,0,1; 0x30 -> 2,3,1,0 (GL's "// 2, 3, 0, 1"
    // comment does not match its own code -- port the code, not the comment).
    static const uint16_t kCornerJak3Flag20[4] = {3, 2, 0, 1};
    static const uint16_t kCornerJak3Flag30[4] = {2, 3, 1, 0};
    const uint16_t* corner = kCorner;
    if (s_jak3) {
      switch (vd.flag() & 0x30) {
        case 0x20:
          corner = kCornerJak3Flag20;
          break;
        case 0x30:
          corner = kCornerJak3Flag30;
          break;
        default:
          break;  // 0x00 / 0x10: the default order
      }
    }
    for (int k = 0; k < 4; k++) {
      v.info[2] = corner[k];
      s_verts.push_back(v);
    }
  }
}

bool looks_like_2d_chunk_start(const DmaFollower& d) {
  return d.current_tag().qwc == 1 && d.current_tag().kind == DmaTag::Kind::CNT;
}

// One header + vec + adgif + run chunk. Returns the MSCAL program, -1 on bad data.
int read_chunk(DmaFollower& d, uint32_t* count, SpriteVecData2d* vec, AdGifData* adgif) {
  auto header = d.read_and_advance();
  if (header.size_bytes < 4) {
    return -1;
  }
  memcpy(count, header.data, 4);
  if (*count > (uint32_t)kSpritesPerChunk) {
    return -1;
  }
  auto vd = d.read_and_advance();
  memcpy(vec, vd.data, std::min<uint32_t>(vd.size_bytes, sizeof(SpriteVecData2d) * *count));
  auto ad = d.read_and_advance();
  memcpy(adgif, ad.data, std::min<uint32_t>(ad.size_bytes, sizeof(AdGifData) * *count));
  auto run = d.read_and_advance();
  if (run.vifcode1().kind != VifCode::Kind::MSCAL) {
    return -1;
  }
  return run.vifcode1().immediate;
}

bool looks_like_distort_frame_data(const DmaFollower& d) {
  return d.current_tag().kind == DmaTag::Kind::CNT &&
         d.current_tag_vifcode0().kind == VifCode::Kind::NOP &&
         d.current_tag_vifcode1().kind == VifCode::Kind::UNPACK_V4_32;
}

// GL TextureUploadHandler::render for one bucket: replay the PC_PORT upload packets in order.
// T125: PC_PORT immediate-12 packets hand the following transfers to the texture animator
// (GL: m_texture_animator->handle_texture_anim_data), before any later upload in this bucket.
void walk_tex_bucket(const void* data, uint32_t slot, uint32_t next, UploadFn upload) {
  DmaFollower d(data, slot);
  for (int guard = 0; guard < 100000 && !d.ended() && d.current_tag_offset() != next; guard++) {
    if (d.current_tag().kind == DmaTag::Kind::CALL) {
      break;  // the bucket's closing call to the default-regs chain
    }
    auto t = d.read_and_advance();
    // pc-texture-anim-flag start-anim-array is a qwc-0 cnt (size_bytes 0): match on the
    // vifcode only, like GL TextureUploadHandler::render.
    if (t.vifcode0().kind == VifCode::Kind::PC_PORT && t.vifcode0().immediate == 12 && s_anim) {
      s_stats.uploads++;
      s_anim(d, data);  // walks until its FINISH_ARRAY packet
      continue;
    }
    if (t.size_bytes == 16 && t.vifcode0().kind == VifCode::Kind::PC_PORT && t.vif1() == 3) {
      uint64_t page = 0;
      int64_t mode = 0;
      memcpy(&page, t.data, 8);
      memcpy(&mode, t.data + 8, 8);
      s_stats.uploads++;
      if (upload) {
        upload((uint32_t)page, mode);
      }
    }
  }
}

// GL Sprite3::render_jak1 / render_jak2 minus the draws. Fills s_verts / s_idx / s_batches /
// s_view_params[s_view]. jak2 differences: no CALL when sprites didn't run (the bucket simply ends), the
// bigger SpriteFrameData, matrix -1 glow sprites skipped, and a glow section after the HUD
// (T126: handed to the GL GlowRenderer running through dkgl, see GlowFn).
void walk_sprite_bucket(const void* data, uint32_t slot, uint32_t next) {
  DmaFollower d(data, slot);
  d.read_and_advance();  // NEXT jump from the bucket table
  if (s_jak2 ? d.current_tag_offset() == next : d.current_tag().kind == DmaTag::Kind::CALL) {
    return;  // sprite renderer didn't run
  }
  // pre-sprite DirectRenderer data (not drawn yet)
  while (d.current_tag().qwc != 7 && d.current_tag_offset() != next && !d.ended()) {
    d.read_and_advance();
    s_stats.direct++;
  }
  if (d.current_tag_offset() == next || d.ended()) {
    return;
  }
  s_stats.ran = true;

  // distorter (GL distort_dma): setup, aspect, tables, then frame-data blocks + MSCALF each.
  // T127: with the distort hook the whole section is handed to the GL distorter through dkgl
  // (dk_renderer dk_distort); without it the old skip + count path runs (jak1).
  if (s_distort) {
    s_distort(d);
  } else {
    d.read_and_advance();
    d.read_and_advance();
    d.read_and_advance();
    while (looks_like_distort_frame_data(d)) {
      do {
        const int dest = d.current_tag_vifcode1().immediate;
        auto t = d.read_and_advance();
        if (dest == 511 && t.size_bytes >= 4) {
          uint32_t n = 0;
          memcpy(&n, t.data, 4);
          s_stats.distort += n;
        }
      } while (looks_like_distort_frame_data(d));
      d.read_and_advance();  // MSCALF + FLUSH
    }
  }

  // handle_sprite_frame_setup: direct setup (48 B, jak x 32), frame data, MSCALF, BASE/OFFSET
  auto direct = d.read_and_advance();
  auto frame = d.read_and_advance();
  const int want = s_jak2 ? (int)sizeof(SpriteFrameData) : (int)sizeof(SpriteFrameDataJak1);
  if (direct.size_bytes != (s_jakx ? 32u : 48u) || frame.size_bytes != want) {
    s_stats.bad = true;
    return;
  }
  SpriteFrameData fd;
  if (s_jak2) {
    memcpy(&fd, frame.data, sizeof(fd));
  } else {
    SpriteFrameDataJak1 fd1;
    memcpy(&fd1, frame.data, sizeof(fd1));
    fd.from_jak1(fd1);
  }
  d.read_and_advance();
  d.read_and_advance();

  // render_3d: one-time matrix data
  auto mat = d.read_and_advance();
  if (mat.size_bytes != (int)sizeof(Sprite3DMatrixData)) {
    s_stats.bad = true;
    return;
  }
  Sprite3DMatrixData m3;
  memcpy(&m3, mat.data, sizeof(m3));

  memset(&s_view_params[s_view], 0, sizeof(s_view_params[s_view]));
  memcpy(s_view_params[s_view].hvdf_offset, m3.hvdf_offset.data(), 16);
  memcpy(s_view_params[s_view].camera, m3.camera.data(), 64);
  memcpy(s_view_params[s_view].basis_x, fd.basis_x.data(), 16);
  memcpy(s_view_params[s_view].basis_y, fd.basis_y.data(), 16);
  for (int i = 0; i < 8; i++) {
    memcpy(s_view_params[s_view].xy_array[i], fd.xy_array[i].data(), 16);
  }
  for (int i = 0; i < 4; i++) {
    memcpy(s_view_params[s_view].xyz_array[i], fd.xyz_array[i].data(), 16);
    memcpy(s_view_params[s_view].st_array[i], fd.st_array[i].data(), 16);
  }
  s_view_params[s_view].consts0[0] = fd.pfog0;
  s_view_params[s_view].consts0[1] = fd.fog_min;
  s_view_params[s_view].consts0[2] = fd.fog_max;
  s_view_params[s_view].consts0[3] = fd.min_scale;
  s_view_params[s_view].consts1[0] = fd.max_scale;
  s_view_params[s_view].consts1[1] = fd.deg_to_rad;
  s_view_params[s_view].consts1[2] = fd.inv_area;
  s_view_params[s_view].consts1[3] = s_near_fade_end;

  static SpriteVecData2d vec[kSpritesPerChunk];
  static AdGifData adgif[kSpritesPerChunk];

  // render_2d_group0: world 2D (program 3) and 3D sprites, flushed on program change
  int last_prog = -1;
  while (looks_like_2d_chunk_start(d)) {
    uint32_t count = 0;
    const int prog = read_chunk(d, &count, vec, adgif);
    if (prog < 0) {
      s_stats.bad = true;
      return;
    }
    s_stats.count_2d += count;
    if (prog != last_prog) {
      flush(false);
    }
    do_block(prog == SpriteProgMem::Sprites2dGrp0 ? 1 : 3, count, vec, adgif);
    last_prog = prog;
  }
  flush(false);

  // render_fake_shadow: nop + flushe
  d.read_and_advance();

  // render_2d_group1 (HUD): one-time matrix upload, then chunks
  auto hud = d.read_and_advance();
  if (hud.size_bytes != (int)sizeof(SpriteHudMatrixData)) {
    s_stats.bad = true;
    return;
  }
  SpriteHudMatrixData hm;
  memcpy(&hm, hud.data, sizeof(hm));
  memcpy(s_view_params[s_view].hud_matrix, hm.matrix.data(), 64);
  memcpy(s_view_params[s_view].hud_hvdf_offset, hm.hvdf_offset.data(), 16);
  for (int i = 0; i < 75; i++) {
    memcpy(s_view_params[s_view].hud_hvdf_user[i], hm.user_hvdf[i].data(), 16);
  }
  while (looks_like_2d_chunk_start(d)) {
    uint32_t count = 0;
    if (read_chunk(d, &count, vec, adgif) < 0) {
      s_stats.bad = true;
      return;
    }
    s_stats.count_hud += count;
    do_block(2, count, vec, adgif);
  }
  flush(true);
  // GL render_jak1 ignores the rest of the bucket. On jak2 it is the glow section
  // (render_jak2: nop/flushe packet, then glow_dma_and_draw): T126 hands it to the
  // unchanged GL GlowRenderer through dkgl (dk_renderer dk_glow).
  if (s_jak2 && s_glow && !d.ended() && d.current_tag_offset() != next) {
    d.read_and_advance();  // nop + flushe (GL asserts; soft here)
    s_glow(d);
  }
}

// ---- per-frame GPU ring (verts + indices + params), 3 slots like MercDk ----
struct Slot {
  dkpool::PoolBuffer pb;
  uint32_t used = 0;
  uint32_t want = 0;
};
Slot s_slot[kSlots];
uint32_t s_build = 0;

// need = this frame's bytes: unlike merc, the size is known before filling, so grow now.
Slot* slot_begin(uint32_t need_now) {
  Slot* s = &s_slot[s_build % kSlots];
  s->used = 0;
  s->want = std::max(s->want, need_now);
  dkpool::BufferPool* pool = dkdev::buffer_pool();
  const uint32_t need = std::max<uint32_t>(256u << 10, s->want + s->want / 2);
  if (pool && (!s->pb.ok() || s->pb.capacity < s->want)) {
    if (s->pb.ok()) {
      pool->release(s->pb.id);
    }
    s->pb = pool->acquire(need);
    switch_run_logf("[dk] sprite ring slot %u: %u KB %s", s_build % kSlots, need >> 10,
                    s->pb.ok() ? "ok" : "FAILED");
  }
  s->want = 0;
  return s;
}

uint8_t* slot_alloc(Slot* s, uint32_t bytes, uint64_t* gpu) {
  bytes = (bytes + 0xff) & ~0xffu;
  s->want += bytes;
  if (!s->pb.ok() || s->used + bytes > s->pb.capacity) {
    return nullptr;
  }
  uint8_t* p = s->pb.cpu + s->used;
  *gpu = s->pb.gpu + s->used;
  s->used += bytes;
  return p;
}

uint64_t frag_params(Slot* s, float amin, float amax) {
  uint64_t gpu = 0;
  uint8_t* p = slot_alloc(s, kFragParamBytes, &gpu);
  if (p == nullptr) {
    return 0;
  }
  const float f[4] = {amin, amax, 0.f, 0.f};
  memcpy(p, f, sizeof(f));
  return gpu;
}

// Jak X split screen: player 2 has its own particles bucket with its own camera. No data there
// (single player) = nothing captured.
void walk_second_view(const void* data, uint32_t buckets_base, int bucket) {
  if (bucket < 0) {
    return;
  }
  s_buckets.clear();
  s_bucket_order.clear();
  s_view = 1;
  const uint32_t slot = buckets_base + 16 * bucket;
  walk_sprite_bucket(data, slot, slot + 16);
  s_view = 0;
}

}  // namespace

// J3 (AI-assisted, jak3 bringup): the one jak3-specific sprite behaviour -- the flag&0x30
// corner order (do_block). Everything else (walk list, sprite bucket, frame data, glow /
// distort sections) is a capture_chain parameter or shared with jak2's layout.
void set_game(GameVersion v) {
  s_jak3 = v == GameVersion::Jak3;
  s_jakx = v == GameVersion::JakX;
}

void set_near_fade(float screen_frac_end) {
  s_near_fade_end = screen_frac_end > 0.f ? screen_frac_end : 0.f;
}

void capture_chain(const void* data,
                   uint32_t start_offset,
                   UploadFn upload,
                   LookupFn lookup,
                   BucketHookFn hook,
                   const int* tex_buckets,
                   int tex_bucket_count,
                   int sprite_bucket,
                   bool read_sprites,
                   bool head_call,
                   AnimFn anim,
                   GlowFn glow,
                   DistortFn distort,
                   int sprite_bucket_vp1) {
  s_view = 0;
  s_verts.clear();
  s_idx.clear();
  s_batches.clear();
  s_buckets.clear();
  s_bucket_order.clear();
  s_stats = CaptureStats();
  s_lookup = lookup;
  s_jak2 = !head_call;  // only jak2 chains lack the CALL head (see below)
  s_anim = anim;
  s_glow = glow;
  s_distort = distort;
  init_default_mode();
  if (data == nullptr) {
    return;
  }
  // jak1 chains open with a CALL to the default-regs chain, so the bucket table follows the
  // head quadword (+16). jak2 has no CALL head: the table starts at the offset itself
  // (GL dispatch_buckets_jak2: "buckets_base = dma.current_tag_offset(); // starts at 0").
  DmaFollower d(data, start_offset);
  uint32_t buckets_base;
  if (head_call) {
    if (d.current_tag().kind != DmaTag::Kind::CALL) {
      return;  // not a game frame chain
    }
    buckets_base = d.current_tag_offset() + 16;
  } else {
    buckets_base = d.current_tag_offset();
  }
  // BUG M / green squares (AI-assisted): GL's Sprite3 flushes the sprite bucket at its own
  // bucket id, so its texture_pool->lookup sees VRAM as the upload buckets BELOW it left it.
  // jak2 also has TextureUploadHandler buckets ABOVE the sprite bucket (TEX_ALL_WARP 316,
  // DEBUG_NO_ZBUF1 318, TEX_ALL_MAP 319, SUBTITLE 322 -- kJak2TexBuckets). Reading the
  // sprites only after replaying all of those resolved effect-sprite pages against
  // end-of-frame VRAM, and an effect page reused by a later upload (map / warp / subtitle
  // fonts) drew that texture instead: the green squares near the chimney, on gunshots and
  // on turret hits. Walk the sprite bucket when the replay passes its id, so the lookups
  // run with the same pool state as GL -- the same rule the dkgl buckets already follow
  // (dk_upload_bucket_hook). jak1 has no upload bucket above its sprite bucket (65 < 66),
  // so its walk still lands after the loop.
  bool sprites_at_bucket = false;
  for (int bi = 0; bi < tex_bucket_count; ++bi) {
    const int b = tex_buckets[bi];
    if (!sprites_at_bucket && b > sprite_bucket) {
      sprites_at_bucket = true;
      if (hook) {
        hook(sprite_bucket);
      }
      if (read_sprites) {
        const uint32_t slot = buckets_base + 16 * sprite_bucket;
        walk_sprite_bucket(data, slot, slot + 16);
        walk_second_view(data, buckets_base, sprite_bucket_vp1);
      }
    }
    if (hook) {
      hook(b);
    }
    const uint32_t slot = buckets_base + 16 * b;
    walk_tex_bucket(data, slot, slot + 16, upload);
  }
  if (!sprites_at_bucket) {
    if (hook) {
      // fires even without sprite capture, so the dkgl buckets below the sprite bucket
      // (jak2 ocean-near 310 etc.) still run at their GL position
      hook(sprite_bucket);
    }
    if (read_sprites) {
      const uint32_t slot = buckets_base + 16 * sprite_bucket;
      walk_sprite_bucket(data, slot, slot + 16);
      walk_second_view(data, buckets_base, sprite_bucket_vp1);
    }
  }
}

const CaptureStats& capture_stats() {
  return s_stats;
}
const std::vector<Vertex>& captured_vertices() {
  return s_verts;
}
const std::vector<uint32_t>& captured_indices() {
  return s_idx;
}
const std::vector<Batch>& captured_batches() {
  return s_batches;
}
const SpriteVertParams& captured_params(int view) {
  return s_view_params[view];
}
const FrameDraws& frame_draws() {
  return s_frame;
}
u64 mode3_total() {
  return s_mode3_total;  // FIX 142 probe: cumulative rendermode-3 sprites since boot
}

// ---- FIX 177 (AI-assisted): 540p particle layer, CPU half ----
void set_lowres(LowresMode mode) {
  s_lowres = mode;
}
LowresMode lowres_mode() {
  return s_lowres;
}
void set_lowres_height(int h) {
  s_lowres_h = h;
}
static bool s_lowres_steps = false;
void set_lowres_steps(bool on) {
  s_lowres_steps = on;
}
bool lowres_steps() {
  return s_lowres_steps;
}
int lowres_height(int fb_h) {
  if (s_lowres_h > 0) {
    return s_lowres_h;
  }
  return fb_h > 720 ? 540 : 360;
}

namespace {
struct V4 {
  float x, y, z, w;
};
V4 mat_mul(const float* m, float x, float y, float z) {
  auto row = [&](int i) { return m[12 + i] + m[i] * x + m[4 + i] * y + m[8 + i] * z; };
  return {row(0), row(1), row(2), row(3)};
}
}  // namespace

float sprite_cover(const SpriteVertParams& p, const Vertex* verts) {
  const Vertex& v = verts[0];
  const uint16_t mode = v.info[3];
  if (mode != 1 && mode != 3) {
    return 0.f;
  }
  constexpr float kYScale = 512.f / 448.f;
  const float pfog0 = p.consts0[0];
  const float *pos = v.xyz_sx, *quat = v.quat_sy;
  const float sx = v.xyz_sx[3], sy = v.quat_sy[3];
  float cx[4], cy[4];         // corners in strip order, PS2 screen units
  float ext_x = 0, ext_y = 0;  // near-fade box, as in the shader
  if (mode == 1) {
    const V4 t = mat_mul(p.camera, pos[0], pos[1], pos[2]);
    if (t.w == 0.f) {
      return 0.f;
    }
    const float q = pfog0 / t.w;
    const float z = t.z * q + p.hvdf_offset[2];
    if (!(z >= 0.f && z <= 16777216.f)) {
      return 0.f;
    }
    const float x0 = t.x * q + p.hvdf_offset[0], y0 = t.y * q + p.hvdf_offset[1];
    const float min_scale = p.consts0[3], max_scale = p.consts1[0];
    const float sc_y = std::min(std::max(sy * q, min_scale), max_scale);
    const float sc_x = std::min(std::max(sx * q, min_scale), max_scale);
    const float ang = quat[2] * p.consts1[1];
    const float sn = std::sin(ang), cs = std::cos(ang);
    const float ax = (p.basis_x[0] * cs - p.basis_y[0] * sn) * sc_x;
    const float ay = (p.basis_x[1] * cs - p.basis_y[1] * sn) * sc_x;
    const float bx = (p.basis_x[0] * sn + p.basis_y[0] * cs) * sc_y;
    const float by = (p.basis_x[1] * sn + p.basis_y[1] * cs) * sc_y;
    for (int i = 0; i < 4; i++) {
      const float* xy = p.xy_array[std::min(verts[i].info[2] + (v.flags_matrix[0] & 15), 7)];
      const float dx = ax * xy[0] + bx * xy[1], dy = ay * xy[0] + by * xy[1];
      ext_x = std::max(ext_x, std::fabs(dx));
      ext_y = std::max(ext_y, std::fabs(dy));
      cx[i] = x0 + dx;
      cy[i] = y0 + dy;
    }
  } else {
    const float x = quat[0], y = quat[1], z = quat[2];
    const float r = std::sqrt(std::fabs(1.f - (x * x + y * y + z * z)));
    const float c0[3] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * r), 2 * (x * z - y * r)};
    const float c1[3] = {2 * (x * y - z * r), 1 - 2 * (x * x + z * z), 2 * (y * z + x * r)};
    const float c2[3] = {2 * (x * z + y * r), 2 * (y * z - x * r), 1 - 2 * (x * x + y * y)};
    auto project = [&](const float* off, float* ox, float* oy) {
      float w[3];
      for (int k = 0; k < 3; k++) {
        w[k] = pos[k] + c0[k] * off[0] * sx + c1[k] * off[1] + c2[k] * off[2] * sy;
      }
      const V4 t = mat_mul(p.camera, w[0], w[1], w[2]);
      if (!(-t.w > 0.f)) {
        return false;  // the shader negates the transform: clipped when that w is not positive
      }
      const float q = pfog0 / t.w;
      *ox = t.x * q + p.hvdf_offset[0];
      *oy = t.y * q + p.hvdf_offset[1];
      return true;
    };
    const float zero[4] = {0, 0, 0, 0};
    float mx, my;
    if (!project(zero, &mx, &my)) {
      return 0.f;
    }
    for (int i = 0; i < 4; i++) {
      if (!project(p.xyz_array[verts[i].info[2] & 3], &cx[i], &cy[i])) {
        return 0.f;
      }
      ext_x = std::max(ext_x, std::fabs(cx[i] - mx));
      ext_y = std::max(ext_y, std::fabs(cy[i] - my));
    }
  }
  const float fade_end = p.consts1[3];
  if (fade_end > 0.f && (ext_x / 256.f) * (ext_y / 128.f * kYScale) >= fade_end) {
    return 0.f;  // the shader collapses it
  }
  float lo_x = 1e9f, hi_x = -1e9f, lo_y = 1e9f, hi_y = -1e9f;
  for (int i = 0; i < 4; i++) {
    cx[i] = (cx[i] - 2048.f) / 256.f;
    cy[i] = (cy[i] - 2048.f) / 128.f * kYScale;
    lo_x = std::min(lo_x, cx[i]);
    hi_x = std::max(hi_x, cx[i]);
    lo_y = std::min(lo_y, cy[i]);
    hi_y = std::max(hi_y, cy[i]);
  }
  const float box = (hi_x - lo_x) * (hi_y - lo_y);
  const float vis_x = std::min(hi_x, 1.f) - std::max(lo_x, -1.f);
  const float vis_y = std::min(hi_y, 1.f) - std::max(lo_y, -1.f);
  if (!(box > 0.f) || !(vis_x > 0.f) || !(vis_y > 0.f)) {
    return 0.f;
  }
  // a rotated quad fills only part of its box
  const float quad = std::fabs((cx[1] - cx[0]) * (cy[2] - cy[0]) - (cy[1] - cy[0]) * (cx[2] - cx[0]));
  return vis_x * vis_y / 4.f * std::min(quad / box, 1.f);
}

bool lowres_eligible(const DrawCmd& c) {
  const auto b = (dkpipe::Blend)c.blend;
  return !c.hud && !c.depth_write &&
         (b == dkpipe::Blend::StdAlpha || b == dkpipe::Blend::PremulAdd ||
          b == dkpipe::Blend::Fix128Add);
}

LowresRun pick_lowres_run(const std::vector<DrawCmd>& draws) {
  LowresRun best, cur;
  for (size_t i = 0; i < draws.size(); i++) {
    if (!lowres_eligible(draws[i])) {
      cur = LowresRun();
      continue;
    }
    if (cur.count == 0) {
      cur.first = i;
    }
    cur.count++;
    cur.cover += draws[i].cover;
    if (best.count == 0 || cur.cover >= best.cover) {
      best = cur;
    }
  }
  return best;
}

std::vector<LowresRun> pick_lowres_runs(const std::vector<DrawCmd>& draws,
                                        int fb_w,
                                        int fb_h,
                                        float* left) {
  std::vector<LowresRun> runs;
  const LowresRun best = pick_lowres_run(draws);
  *left = 0.f;
  for (size_t i = 0; i < draws.size();) {
    if (!lowres_eligible(draws[i])) {
      i++;
      continue;
    }
    LowresRun r;
    r.first = i;
    for (; i < draws.size() && lowres_eligible(draws[i]); i++) {
      r.count++;
      r.cover += draws[i].cover;
    }
    if (r.first == best.first || lowres_pays(r.cover, fb_w, fb_h, false)) {
      runs.push_back(r);
    } else {
      *left += r.cover;
    }
  }
  return runs;
}

bool lowres_pays(float cover, int fb_w, int fb_h, bool was_on) {
  if (fb_w <= 0 || fb_h <= lowres_height(fb_h)) {
    return false;
  }
  const float s = (float)lowres_height(fb_h) / (float)fb_h;
  const float ratio = s * s;                    // layer pixels / frame pixels
  const float saved = cover * (1.f - ratio);    // in full screens of pixels
  const float cost = 1.f + ratio;               // blend back + depth copy
  return saved > cost * (was_on ? 0.7f : 1.f);
}

void build_frame() {
  s_frame = FrameDraws();
  if (s_batches.empty()) {
    return;
  }
  s_frame.sprites = (uint32_t)(s_verts.size() / 4);
  s_frame.mode3 = s_stats.count_3d;  // FIX 142 probe
  s_build++;
  const uint32_t vbytes = (uint32_t)(s_verts.size() * sizeof(Vertex));
  const uint32_t ibytes = (uint32_t)(s_idx.size() * 4);
  bool second = false;
  for (const Batch& b : s_batches) {
    second = second || b.view == 1;
  }
  const uint32_t need = vbytes + ibytes + 0x200 + (second ? 2 : 1) * kVertParamBytes +
                        (uint32_t)s_batches.size() * 2 * kFragParamBytes;
  Slot* ring = slot_begin(need);
  uint64_t vgpu = 0, igpu = 0, pgpu = 0;
  uint8_t* v = slot_alloc(ring, vbytes, &vgpu);
  uint8_t* ix = slot_alloc(ring, ibytes, &igpu);
  uint8_t* p = slot_alloc(ring, kVertParamBytes, &pgpu);
  if (v == nullptr || ix == nullptr || p == nullptr) {
    s_frame.dropped = s_frame.sprites;
    return;
  }
  memcpy(v, s_verts.data(), vbytes);
  memcpy(ix, s_idx.data(), ibytes);
  memcpy(p, &s_view_params[0], sizeof(s_view_params[0]));
  if (second) {
    uint64_t pgpu1 = 0;
    uint8_t* p1 = slot_alloc(ring, kVertParamBytes, &pgpu1);
    if (p1 == nullptr) {
      s_frame.dropped = s_frame.sprites;
      return;
    }
    memcpy(p1, &s_view_params[1], sizeof(s_view_params[1]));
    s_frame.params_gpu_vp1 = pgpu1;
  }
  s_frame.vert_gpu = vgpu;
  s_frame.vert_bytes = vbytes;
  s_frame.params_gpu = pgpu;

  for (const Batch& b : s_batches) {
    if (b.tex_id == 0) {
      s_frame.no_tex++;
      continue;
    }
    DrawMode mode;
    mode.as_int() = b.mode;
    dktf::DrawCmd st;
    dktf::fill_draw_state(mode, &st);
    DrawCmd c;
    c.idx_gpu = igpu + (uint64_t)b.idx_first * 4;
    c.idx_count = b.idx_count;
    c.tex_id = b.tex_id;
    c.depth_test = st.depth_test;
    c.depth_op = st.depth_op;
    c.depth_write = st.depth_write;
    c.blend = st.blend;
    c.clamp_s = st.clamp_s;
    c.clamp_t = st.clamp_t;
    c.filt = st.filt;
    c.hud = b.hud;
    c.view = b.view;
    if (s_lowres != LowresMode::Off && lowres_eligible(c)) {  // FIX 177
      for (uint32_t i = 0; i + 4 < b.idx_count; i += 5) {
        c.cover += sprite_cover(s_view_params[b.view], &s_verts[s_idx[b.idx_first + i]]);
      }
    }
    // GL flush_sprites: world sprites alpha_min 0.016; HUD uses aref + AFAIL second pass.
    c.frag_gpu = frag_params(ring, b.hud ? st.alpha_min : 0.016f, 10.f);
    if (c.frag_gpu == 0) {
      s_frame.dropped++;
      continue;
    }
    s_frame.draws.push_back(c);
    if (b.hud && st.afail_second) {
      c.frag_gpu = frag_params(ring, -10.f, st.aref_second);
      c.depth_write = false;
      if (c.frag_gpu == 0) {
        s_frame.dropped++;
        continue;
      }
      s_frame.draws.push_back(c);
    }
  }
}

}  // namespace dksprite
#endif  // __SWITCH__ || DK_HOST_REPLAY
