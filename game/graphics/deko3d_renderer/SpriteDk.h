#pragma once
// deko3d Sprite3 CPU half (AI-assisted, T79). Port of GL sprite/Sprite3.cpp render_jak1 for the
// normal sprites: 3D + 2D world sprites (group 0) and HUD sprites (group 1).
// capture_chain() replays the jak1 texture-upload buckets (so VRAM addresses resolve to textures
// in bucket order, like TextureUploadHandler), then reads the sprite bucket and builds the quads.
// build_frame() copies them into a GPU ring slot for the recorder.
// Not ported yet (counted only): the pre-sprite DirectRenderer data, distort sprites.
// T126: the jak2 glow section is handed to GlowFn (GL GlowRenderer through dkgl).
// Plain C++ header (no deko3d types).
#include <cstdint>
#include <vector>

#include "common/dma/dma_chain_read.h"  // DmaFollower (AnimFn / GlowFn)

#include "game/graphics/deko3d_renderer/dk_jakx_buckets.h"
#include "game/graphics/opengl_renderer/buckets.h"  // jak2::BucketId (phase 1 walk)

enum class GameVersion : int;  // common/versions/versions.h (J3 set_game corner-order pick)

namespace dksprite {

// jak1 buckets.h: TextureUploadHandler buckets (tfrag/shrub/alpha/pris/water l0+l1, common).
inline constexpr int kJak1TexBuckets[11] = {5, 12, 19, 25, 31, 38, 48, 51, 57, 60, 65};
inline constexpr int kJak1SpriteBucket = 66;
// jak2 buckets.h: every TextureUploadHandler bucket of init_bucket_renderers_jak2 in GL
// dispatch order, including the no_anim ones (debug-no-zbuf1 318 / tex-all-map 319 /
// subtitle 322 -- they flush uploads too). No lcom-pris2 entries: GL leaves 248-251
// unregistered. The sprite data lives in PARTICLES (313, GL "particles" Sprite3);
// read_sprites=true also walks it with GL render_jak2's layout (§7.2 particles; the glow
// section after the HUD is skipped).
inline constexpr int kJak2TexBuckets[47] = {
    (int)jak2::BucketId::TEX_LCOM_SKY_PRE,                                   // 4
    (int)jak2::BucketId::TEX_L0_TFRAG,    (int)jak2::BucketId::TEX_L1_TFRAG,
    (int)jak2::BucketId::TEX_L2_TFRAG,    (int)jak2::BucketId::TEX_L3_TFRAG,
    (int)jak2::BucketId::TEX_L4_TFRAG,    (int)jak2::BucketId::TEX_L5_TFRAG,
    (int)jak2::BucketId::TEX_L0_SHRUB,    (int)jak2::BucketId::TEX_L1_SHRUB,
    (int)jak2::BucketId::TEX_L2_SHRUB,    (int)jak2::BucketId::TEX_L3_SHRUB,
    (int)jak2::BucketId::TEX_L4_SHRUB,    (int)jak2::BucketId::TEX_L5_SHRUB,
    (int)jak2::BucketId::TEX_L0_ALPHA,    (int)jak2::BucketId::TEX_L1_ALPHA,
    (int)jak2::BucketId::TEX_L2_ALPHA,    (int)jak2::BucketId::TEX_L3_ALPHA,
    (int)jak2::BucketId::TEX_L4_ALPHA,    (int)jak2::BucketId::TEX_L5_ALPHA,
    (int)jak2::BucketId::TEX_LCOM_TFRAG,  (int)jak2::BucketId::TEX_LCOM_SHRUB,
    (int)jak2::BucketId::TEX_L0_PRIS,     (int)jak2::BucketId::TEX_L1_PRIS,
    (int)jak2::BucketId::TEX_L2_PRIS,     (int)jak2::BucketId::TEX_L3_PRIS,
    (int)jak2::BucketId::TEX_L4_PRIS,     (int)jak2::BucketId::TEX_L5_PRIS,
    (int)jak2::BucketId::TEX_LCOM_PRIS,
    (int)jak2::BucketId::TEX_L0_PRIS2,    (int)jak2::BucketId::TEX_L1_PRIS2,
    (int)jak2::BucketId::TEX_L2_PRIS2,    (int)jak2::BucketId::TEX_L3_PRIS2,
    (int)jak2::BucketId::TEX_L4_PRIS2,    (int)jak2::BucketId::TEX_L5_PRIS2,
    (int)jak2::BucketId::TEX_L0_WATER,    (int)jak2::BucketId::TEX_L1_WATER,
    (int)jak2::BucketId::TEX_L2_WATER,    (int)jak2::BucketId::TEX_L3_WATER,
    (int)jak2::BucketId::TEX_L4_WATER,    (int)jak2::BucketId::TEX_L5_WATER,
    (int)jak2::BucketId::TEX_LCOM_WATER,  (int)jak2::BucketId::TEX_LCOM_SKY_POST,
    (int)jak2::BucketId::TEX_ALL_SPRITE,                                      // 349
    (int)jak2::BucketId::TEX_ALL_WARP,    (int)jak2::BucketId::DEBUG_NO_ZBUF1,
    (int)jak2::BucketId::TEX_ALL_MAP,     (int)jak2::BucketId::SUBTITLE,
};
inline constexpr int kJak2SpriteBucket = (int)jak2::BucketId::PARTICLES;  // 313

// J3 (AI-assisted, jak3 bringup -- docs/deko3d/jak3-bucket-census.md §2/§3): every jak3
// TextureUploadHandler bucket of init_bucket_renderers_jak3 in GL dispatch order (ids
// ascending, 10 levels per block), including DEBUG_NO_ZBUF1 577 (jak2's 318 pattern: its
// uploads replay in this walk and the dkgl hook fires at its position -- it is also in
// dkgl_frame's kJak3Buckets). No TEX_LCOM_PRIS2 456: GL leaves it unregistered
// (census §2). The sprite data lives in PARTICLES (570, GL "particles" Sprite3); jak3
// shares jak2's sprite layout (SpriteFrameData, GL Sprite3 "case Jak2/Jak3") except the
// HUD program immediate (Sprites2dHud_Jak3) and the flag&0x30 corner order (do_block).
inline constexpr int kJak3TexBuckets[71] = {
    (int)jak3::BucketId::TEX_LCOM_SKY_PRE,                                   // 4
    // tfrag block (stride 12)
    (int)jak3::BucketId::TEX_L0_TFRAG,    (int)jak3::BucketId::TEX_L1_TFRAG,
    (int)jak3::BucketId::TEX_L2_TFRAG,    (int)jak3::BucketId::TEX_L3_TFRAG,
    (int)jak3::BucketId::TEX_L4_TFRAG,    (int)jak3::BucketId::TEX_L5_TFRAG,
    (int)jak3::BucketId::TEX_L6_TFRAG,    (int)jak3::BucketId::TEX_L7_TFRAG,
    (int)jak3::BucketId::TEX_L8_TFRAG,    (int)jak3::BucketId::TEX_L9_TFRAG,
    // shrub block (stride 10)
    (int)jak3::BucketId::TEX_L0_SHRUB,    (int)jak3::BucketId::TEX_L1_SHRUB,
    (int)jak3::BucketId::TEX_L2_SHRUB,    (int)jak3::BucketId::TEX_L3_SHRUB,
    (int)jak3::BucketId::TEX_L4_SHRUB,    (int)jak3::BucketId::TEX_L5_SHRUB,
    (int)jak3::BucketId::TEX_L6_SHRUB,    (int)jak3::BucketId::TEX_L7_SHRUB,
    (int)jak3::BucketId::TEX_L8_SHRUB,    (int)jak3::BucketId::TEX_L9_SHRUB,
    // alpha block (stride 11)
    (int)jak3::BucketId::TEX_L0_ALPHA,    (int)jak3::BucketId::TEX_L1_ALPHA,
    (int)jak3::BucketId::TEX_L2_ALPHA,    (int)jak3::BucketId::TEX_L3_ALPHA,
    (int)jak3::BucketId::TEX_L4_ALPHA,    (int)jak3::BucketId::TEX_L5_ALPHA,
    (int)jak3::BucketId::TEX_L6_ALPHA,    (int)jak3::BucketId::TEX_L7_ALPHA,
    (int)jak3::BucketId::TEX_L8_ALPHA,    (int)jak3::BucketId::TEX_L9_ALPHA,
    // lcom tfrag / shrub
    (int)jak3::BucketId::TEX_LCOM_TFRAG,  (int)jak3::BucketId::TEX_LCOM_SHRUB,
    // pris block (stride 5)
    (int)jak3::BucketId::TEX_L0_PRIS,     (int)jak3::BucketId::TEX_L1_PRIS,
    (int)jak3::BucketId::TEX_L2_PRIS,     (int)jak3::BucketId::TEX_L3_PRIS,
    (int)jak3::BucketId::TEX_L4_PRIS,     (int)jak3::BucketId::TEX_L5_PRIS,
    (int)jak3::BucketId::TEX_L6_PRIS,     (int)jak3::BucketId::TEX_L7_PRIS,
    (int)jak3::BucketId::TEX_L8_PRIS,     (int)jak3::BucketId::TEX_L9_PRIS,
    (int)jak3::BucketId::TEX_LCOM_PRIS,
    // pris2 block (stride 5)
    (int)jak3::BucketId::TEX_L0_PRIS2,    (int)jak3::BucketId::TEX_L1_PRIS2,
    (int)jak3::BucketId::TEX_L2_PRIS2,    (int)jak3::BucketId::TEX_L3_PRIS2,
    (int)jak3::BucketId::TEX_L4_PRIS2,    (int)jak3::BucketId::TEX_L5_PRIS2,
    (int)jak3::BucketId::TEX_L6_PRIS2,    (int)jak3::BucketId::TEX_L7_PRIS2,
    (int)jak3::BucketId::TEX_L8_PRIS2,    (int)jak3::BucketId::TEX_L9_PRIS2,
    // sky post + water block (stride 10) + lcom water
    (int)jak3::BucketId::TEX_LCOM_SKY_POST,
    (int)jak3::BucketId::TEX_L0_WATER,    (int)jak3::BucketId::TEX_L1_WATER,
    (int)jak3::BucketId::TEX_L2_WATER,    (int)jak3::BucketId::TEX_L3_WATER,
    (int)jak3::BucketId::TEX_L4_WATER,    (int)jak3::BucketId::TEX_L5_WATER,
    (int)jak3::BucketId::TEX_L6_WATER,    (int)jak3::BucketId::TEX_L7_WATER,
    (int)jak3::BucketId::TEX_L8_WATER,    (int)jak3::BucketId::TEX_L9_WATER,
    (int)jak3::BucketId::TEX_LCOM_WATER,
    // singles after the water block
    (int)jak3::BucketId::TEX_SPRITE,                                       // 568
    (int)jak3::BucketId::TEX_WARP,                                         // 575
    (int)jak3::BucketId::DEBUG_NO_ZBUF1,                                   // 577 (boot logo)
    (int)jak3::BucketId::TEX_HUD_HUD_ALPHA,                                // 578
    (int)jak3::BucketId::TEX_HUD_PRIS2,                                    // 580
};
inline constexpr int kJak3SpriteBucket = (int)jak3::BucketId::PARTICLES;  // 570

// Jak X (AI-assisted), single player: every TextureUploadHandler bucket, and the viewport 0
// particles. Layout differences from jak2 are picked by set_game.
inline constexpr auto& kJakXTexBuckets = dkjakx::kTexBuckets;
inline constexpr int kJakXSpriteBucket = dkjakx::kSpriteBucket;

// std140 mirror of sprite3.vert.glsl SpriteVert (vertex binding 7).
struct SpriteVertParams {
  float hvdf_offset[4];         // @0
  float camera[16];             // @16
  float hud_matrix[16];         // @80
  float hud_hvdf_offset[4];     // @144
  float hud_hvdf_user[75][4];   // @160
  float basis_x[4];             // @1360
  float basis_y[4];             // @1376
  float xy_array[8][4];         // @1392
  float xyz_array[4][4];        // @1520
  float st_array[4][4];         // @1584
  float consts0[4];             // @1648 pfog0, fog_min, fog_max, min_scale
  float consts1[4];             // @1664 max_scale, deg_to_rad, inv_area, 0
};                              // 1680 B
static_assert(sizeof(SpriteVertParams) == 1680, "std140 SpriteVert");
inline constexpr uint32_t kVertParamBytes = 0x700;  // padded to the UBO alignment
inline constexpr uint32_t kFragParamBytes = 0x100;  // SpriteFrag: vec4 (alpha_min, alpha_max)

// GL Sprite3::SpriteVertex3D (64 B).
struct Vertex {
  float xyz_sx[4];
  float quat_sy[4];
  float rgba[4];
  uint16_t flags_matrix[2];
  uint16_t info[4];  // 0, tcc, corner id, mode (1 = 2D, 2 = HUD, 3 = 3D)
  uint8_t pad[4];
};
static_assert(sizeof(Vertex) == 64, "SpriteVertex3D");

// One GL glDrawElements of flush_sprites (a texture + draw-mode bucket).
struct Batch {
  uint32_t idx_first = 0;  // into captured indices
  uint32_t idx_count = 0;
  uint32_t tex_id = 0;     // dktexgpu id, 0 = not resolved
  uint32_t mode = 0;       // DrawMode::as_int()
  bool hud = false;        // flush_sprites(double_draw = true)
  uint8_t view = 0;        // Jak X split screen: which player's sprite bucket
};

struct DrawCmd {
  uint64_t idx_gpu = 0;
  uint32_t idx_count = 0;
  uint32_t tex_id = 0;
  uint64_t frag_gpu = 0;  // SpriteFrag
  bool depth_test = false;
  uint8_t depth_op = 0;
  bool depth_write = false;
  uint8_t blend = 0;
  bool clamp_s = false, clamp_t = false, filt = false;
  bool hud = false;    // HUD icon: always full resolution
  float cover = 0.f;   // FIX 177: estimated screens' worth of pixels (0 when low-res is off)
  uint8_t view = 0;
};

struct FrameDraws {
  std::vector<DrawCmd> draws;
  uint64_t vert_gpu = 0;
  uint32_t vert_bytes = 0;
  uint64_t params_gpu = 0;
  uint64_t params_gpu_vp1 = 0;  // Jak X split screen (0 = no viewport 1 sprites)
  uint32_t sprites = 0;   // quads built
  uint32_t mode3 = 0;     // quads with rendermode 3 (3D sparticles: beams/arcs) this frame
  uint32_t no_tex = 0;    // batches whose VRAM address had no texture (skipped)
  uint32_t dropped = 0;   // GPU ring full / sprite cap
};

struct CaptureStats {
  bool ran = false;          // sprite renderer data present this frame
  bool bad = false;          // DMA did not look like GL expects (capture stopped)
  uint32_t uploads = 0;      // texture-upload packets replayed
  uint32_t direct = 0;       // pre-sprite direct transfers (not drawn yet)
  uint32_t distort = 0;      // distort sprites (not drawn yet)
  uint32_t count_2d = 0;     // group 0 sprites (2D + 3D)
  uint32_t count_3d = 0;     // group 0 sprites with rendermode 3 (beam/arc 3D sparticles)
  uint32_t count_hud = 0;    // group 1 sprites
  uint32_t capped = 0;       // sprites over the per-frame cap
};

// upload(page, mode): TextureUploadHandler::flush_uploads for one packet (page = EE address).
// lookup(tbp): TexturePool::lookup -> dktexgpu id, 0 when nothing (or a placeholder) is there.
using UploadFn = void (*)(uint32_t page, int64_t mode);
using LookupFn = uint32_t (*)(uint32_t tbp);
// T125 (AI-assisted): PC_PORT immediate-12 dispatch -- GL TextureUploadHandler::render hands the
// following transfers to TextureAnimator::handle_texture_anim_data. The callback walks the DMA
// until the animator's FINISH_ARRAY packet and applies the texture anims itself: on the dk
// build the UNCHANGED GL animator runs through dkgl (dk_renderer dk_texture_anim), so skull
// gems and the jak blenders composite on the GPU like on GL. data = EE memory base (same base
// as capture_chain).
using AnimFn = void (*)(DmaFollower& dma, const void* ee_mem);
// T126 (AI-assisted): jak2 glow section (GL Sprite3::glow_dma_and_draw). The callback gets the
// DMA right after the HUD's nop/flushe packet and walks the glow transfers itself (dk_renderer
// dk_glow -> the UNCHANGED GL GlowRenderer through dkgl, occlusion probe included).
using GlowFn = void (*)(DmaFollower& dma);
// T127 (AI-assisted): jak2 distort section (GL Sprite3::render_distorter). The callback gets
// the DMA at the START of the sprite bucket and consumes the whole section (setup, aspect,
// sine tables, frame-data blocks): dk_renderer dk_distort -> the GL distort walk + draw
// through dkgl (scattergun heat haze). When it is null the section is skipped + counted as
// before.
using DistortFn = void (*)(DmaFollower& dma);

// Render thread, before the chain is acked. data = EE memory base (chain base).
// FIX 112: called with the bucket id before each texture-upload bucket is replayed (and
// with the sprite bucket after the last one), so passes that read VRAM mid-frame (sky
// blend, buckets 32/39) see the pool exactly as GL does at that bucket.
using BucketHookFn = void (*)(int bucket);
// §7.2 phase 1 (AI-assisted): the walk list / sprite bucket are parameters so jak2 can
// replay its own (longer) upload list without reading sprites (render_jak1 port only).
// T125: anim (optional) receives the DMA at every PC_PORT immediate-12 packet, like GL
// TextureUploadHandler::render handing over to TextureAnimator (jak2 skull gems etc.).
// T126: glow (optional, jak2) receives the glow section after the HUD sprites.
void capture_chain(const void* data,
                   uint32_t start_offset,
                   UploadFn upload,
                   LookupFn lookup,
                   BucketHookFn hook = nullptr,
                   const int* tex_buckets = kJak1TexBuckets,
                   int tex_bucket_count = (int)(sizeof(kJak1TexBuckets) / sizeof(int)),
                   int sprite_bucket = kJak1SpriteBucket,
                   bool read_sprites = true,
                   bool head_call = true,  // false = jak2: bucket table at the offset itself
                   AnimFn anim = nullptr,
                   GlowFn glow = nullptr,
                   DistortFn distort = nullptr,   // T127: jak2 distort section -> dkgl
                   int sprite_bucket_vp1 = -1);   // Jak X: player 2's particles (split screen)
const CaptureStats& capture_stats();
const std::vector<Vertex>& captured_vertices();
const std::vector<uint32_t>& captured_indices();
const std::vector<Batch>& captured_batches();
const SpriteVertParams& captured_params(int view = 0);

// Render thread, before present: copies the capture into a GPU ring slot.
void build_frame();
const FrameDraws& frame_draws();
u64 mode3_total();  // FIX 142 probe: cumulative rendermode-3 sprites since boot

// #17 (AI-assisted): world 2D sprites fade out as their screen box grows towards
// screen_frac_end (1 = the whole screen) and are skipped beyond it. 0 = off (GL behaviour).
void set_near_fade(float screen_frac_end);

// ---- FIX 177 (AI-assisted): low-res particle layer (jak3) ----
// Heavy particle frames (explosions, desert dust) are drawn into a transparent low-res layer that is
// blended over the full-res frame. The layer has a fixed cost (depth copy + blend back), so it is
// only used when the estimated particle coverage is large enough to win that back.
enum class LowresMode { Off, Auto, Always };
void set_lowres(LowresMode mode);
LowresMode lowres_mode();
// 0 (default) = by screen: 360 in handheld (720p), 540 docked (1080p). Else a fixed height.
void set_lowres_height(int h);
int lowres_height(int fb_h);
// FIX 220 (Jak X): a smaller layer while explosions fill the screen, see dk_particle_steps.h.
void set_lowres_steps(bool on);
bool lowres_steps();
// Fraction of the screen one sprite covers (CPU copy of sprite3.vert's corner maths, clipped to
// the screen, near fade included). verts = the sprite's 4 vertices.
float sprite_cover(const SpriteVertParams& p, const Vertex* verts);
// Draws that a separate layer reproduces: no HUD, no depth write, alpha or additive blend.
bool lowres_eligible(const DrawCmd& c);
struct LowresRun {
  size_t first = 0, count = 0;
  float cover = 0.f;
};
// The contiguous run of eligible draws with the most coverage. One run = one blend back, and the
// draw order against the full-res draws around it stays the game's.
LowresRun pick_lowres_run(const std::vector<DrawCmd>& draws);
// FIX 212: the run above plus every other run that wins its own depth copy + blend back, in draw
// order. left = coverage (in screens) of eligible draws that stay at full resolution.
std::vector<LowresRun> pick_lowres_runs(const std::vector<DrawCmd>& draws,
                                        int fb_w,
                                        int fb_h,
                                        float* left);
// Does the layer save more pixels than it costs? was_on lowers the bar (no flip-flop).
bool lowres_pays(float cover, int fb_w, int fb_h, bool was_on);

// Switch only: records frame_draws() into the frame command buffer (dk_sprite_record.cpp).
// view: only the batches of that viewport (Jak X split screen; everything else is view 0).
void record_world(int fb_w, int fb_h, int view = 0);
// #17 (AI-assisted, Switch only): early-Z shader for sprites without depth write (default on).
void set_early_z(bool on);

// ---- J3 (AI-assisted, jak3 bringup): per-game sprite differences ----
// jak3 re-maps the sprite corner order from the flag bits 0x30 (GL Sprite3 "note that PC
// swaps the last two vertices") and nothing else here: its bucket layout, frame data and
// glow/distort sections are jak2's (walk list + sprite bucket are parameters of
// capture_chain, see kJak3TexBuckets / kJak3SpriteBucket above). Default = off (jak1/jak2
// behaviour); dk_renderer calls set_game at boot, before the first capture.
void set_game(GameVersion v);

}  // namespace dksprite
