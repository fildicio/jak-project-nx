// T107 (AI-assisted): dkgl frame hook. See dkgl_frame.h for the capture/record split.
//
// Review note (deviation from the T107 task text, which ran the GL renderers from the
// record sites): by the time the world recorder runs, dk_renderer.cpp has already acked the
// DMA chain ("read the chain BEFORE the ack below -- after it the EE rewrites that memory",
// T60), and the ocean renderers walk that chain (tag kinds, CALL/RET, end tags), so a
// flattened copy would not do either. They therefore run at capture time, exactly where the
// native ocean captured, and their GPU work goes into dkgl's own command lists, which the
// world recorder calls at buckets 4 and 63 (dkCmdBufCallList).
#include "game/graphics/deko3d_renderer/dk_limits.h"
#include "game/graphics/deko3d_renderer/dkgl/dkgl_frame.h"

#if defined(__SWITCH__)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unistd.h>
#include <vector>

#include <deko3d.h>

#include "common/custom_data/Tfrag3Data.h"
#include "common/dma/dma_chain_read.h"
#include "common/dma/gs.h"  // T127: GifTag/GsZbuf/GsTex0/GsTex1/GsAlpha (distorter setup)
#include "common/goal_constants.h"  // FIX 146: EE memory bounds for the chain check
#include "common/texture/texture_slots.h"
#include "common/util/FileUtil.h"
#include "common/versions/versions.h"  // game_version_names (per-game flag paths)

#include "game/graphics/deko3d_renderer/EyeDk.h"  // #19: dkeye::eye_tex_id for Merc2
#include "game/graphics/deko3d_renderer/dk_effect_test.h"
#include "game/graphics/deko3d_renderer/dk_jakx_bucket_names.h"
#include "game/graphics/deko3d_renderer/dk_jakx_buckets.h"
#include "game/graphics/deko3d_renderer/dk_texture_gpu.h"
#include "game/graphics/deko3d_renderer/dkgl/dkgl_gl_enums.h"
#include "game/graphics/deko3d_renderer/dkgl/dkgl_state.h"
#include "game/graphics/opengl_renderer/BlitDisplays.h"  // §7.0 C: jak2 bucket 3
#include "game/graphics/opengl_renderer/BucketRenderer.h"
#include "game/graphics/opengl_renderer/buckets.h"  // jak2::BucketId (§7.2 phase 1)
#include "game/graphics/opengl_renderer/DepthCue.h"
#include "game/graphics/opengl_renderer/DirectRenderer.h"  // jak2 sky-draw / screen-filter / debug2
#include "game/graphics/opengl_renderer/MovieRenderer.h"   // jak x movies
#include "game/graphics/opengl_renderer/ProgressRenderer.h"  // jak2 progress 320 (loading bars + minimap)
#include "game/graphics/opengl_renderer/Shader.h"
#include "game/graphics/opengl_renderer/SkyViewportRenderer.h"  // jak x sky
#include "game/graphics/opengl_renderer/VisDataHandler.h"       // jak x bucket 2
#include "game/graphics/opengl_renderer/TextureUploadHandler.h"
#include "game/graphics/opengl_renderer/Warp.h"  // T128: jak2 gmerc-warp 317
#include "game/graphics/opengl_renderer/ShadowRenderer.h"
#include "game/graphics/opengl_renderer/background/background_common.h"  // row P: sampler unbind
#include "game/graphics/opengl_renderer/foreground/Shadow2.h"  // §7.2 phase 2
#include "game/graphics/opengl_renderer/foreground/Generic2.h"
#include "game/graphics/opengl_renderer/foreground/Generic2BucketRenderer.h"
#include "game/graphics/opengl_renderer/EyeRenderer.h"
#include "game/graphics/opengl_renderer/foreground/Merc2.h"
#include "game/graphics/opengl_renderer/foreground/Merc2BucketRenderer.h"
#include "game/graphics/opengl_renderer/TextureAnimator.h"  // T125: jak2 skull gems via dkgl
#include "game/graphics/opengl_renderer/background/TFragment.h"  // §7.0 D: tfrag water
#include "game/graphics/opengl_renderer/background/Tie3.h"  // §7.0 E: tie trans/water cats
#include "game/graphics/opengl_renderer/sprite/GlowRenderer.h"  // T126: jak2 glows via dkgl
#include "game/graphics/opengl_renderer/dma_helpers.h"  // T127: distort unpack_to_* helpers
#include "game/graphics/opengl_renderer/loader/GpuBufferPool.h"
#include "game/graphics/opengl_renderer/opengl_utils.h"
#include "game/graphics/opengl_renderer/ocean/OceanMidAndFar.h"
#include "game/graphics/opengl_renderer/ocean/OceanNear.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/graphics/pipelines/dk_device_internal.h"
#include "game/graphics/texture/TexturePool.h"
#include "game/runtime.h"

extern float g_shadow2_darken_scale;  // Shadow2.cpp (gk_dkgl_darkshadow.txt)

// T103 embedded dksh (game/CMakeLists.txt _DKGL_SHADERS)
#include "dksh/dkgl_depth_cue_frag_dksh.h"  // T112
#include "dksh/dkgl_depth_cue_vert_dksh.h"
#include "dksh/dkgl_direct_basic_frag_dksh.h"  // far ocean (GL DirectRenderer)
#include "dksh/dkgl_direct_basic_textured_frag_dksh.h"
#include "dksh/dkgl_direct_basic_textured_fast_frag_dksh.h"  // sky perf: no discard
#include "dksh/dkgl_direct_basic_textured_vert_dksh.h"
#include "dksh/dkgl_direct_basic_vert_dksh.h"
#include "dksh/dkgl_emerc_frag_dksh.h"  // TODO #5: merc envmap shine
#include "dksh/dkgl_emerc_vert_dksh.h"
#include "dksh/dkgl_merc2_fast_frag_dksh.h"
#include "dksh/dkgl_merc2_frag_dksh.h"  // #19: characters (Merc2 normal draws)
#include "dksh/dkgl_merc2_vert_dksh.h"
#include "dksh/dkgl_eye_frag_dksh.h"  // #19: eyes (GL EyeRenderer)
#include "dksh/dkgl_eye_vert_dksh.h"
#include "dksh/dkgl_generic_frag_dksh.h"  // T111
#include "dksh/dkgl_generic_vert_dksh.h"
#include "dksh/dkgl_ocean_common_frag_dksh.h"
#include "dksh/dkgl_ocean_common_vert_dksh.h"
#include "dksh/dkgl_ocean_envmap_frag_dksh.h"
#include "dksh/dkgl_ocean_envmap_haze_frag_dksh.h"
#include "dksh/dkgl_ocean_envmap_haze_vert_dksh.h"
#include "dksh/dkgl_ocean_envmap_vert_dksh.h"
#include "dksh/dkgl_ocean_texture_frag_dksh.h"
#include "dksh/dkgl_ocean_texture_mipmap_frag_dksh.h"
#include "dksh/dkgl_ocean_texture_mipmap_vert_dksh.h"
#include "dksh/dkgl_ocean_texture_vert_dksh.h"
#include "dksh/dkgl_shadow_frag_dksh.h"  // T113
#include "dksh/dkgl_shadow_vert_dksh.h"
#include "dksh/dkgl_shadow2_frag_dksh.h"  // §7.2 phase 2
#include "dksh/dkgl_shadow2_vert_dksh.h"
#include "dksh/dkgl_solid_color_frag_dksh.h"  // blackout fade (GL FullScreenDraw)
#include "dksh/dkgl_solid_color_vert_dksh.h"
#include "dksh/dkgl_tex_anim_frag_dksh.h"  // T125: TextureAnimator (jak2 skull gems)
#include "dksh/dkgl_tex_anim_vert_dksh.h"
#include "dksh/dkgl_tfrag3_frag_dksh.h"  // §7.0 D: tfrag water (GL TFragment)
#include "dksh/dkgl_tfrag3_vert_dksh.h"
#include "dksh/dkgl_etie_frag_dksh.h"  // §7.0 E: tie envmap 2nd pass (GL Tie3AnotherCategory)
#include "dksh/dkgl_etie_vert_dksh.h"
#include "dksh/dkgl_etie_base_frag_dksh.h"  // §7.0 E: tie envmap base draw
#include "dksh/dkgl_etie_base_vert_dksh.h"
#include "dksh/dkgl_glow_depth_copy_frag_dksh.h"  // T126: GlowRenderer (jak2 light glows)
#include "dksh/dkgl_glow_depth_copy_vert_dksh.h"
#include "dksh/dkgl_glow_draw_frag_dksh.h"
#include "dksh/dkgl_glow_draw_vert_dksh.h"
#include "dksh/dkgl_glow_probe_downsample_frag_dksh.h"
#include "dksh/dkgl_glow_probe_downsample_vert_dksh.h"
#include "dksh/dkgl_glow_probe_on_grid_frag_dksh.h"
#include "dksh/dkgl_glow_probe_on_grid_vert_dksh.h"
#include "dksh/dkgl_sprite_distort_frag_dksh.h"  // T127: Sprite3 distorter (heat haze)
#include "dksh/dkgl_sprite_distort_vert_dksh.h"
#include "dksh/dkgl_simple_texture_frag_dksh.h"  // FIX 138: BlitDisplays end-of-frame
#include "dksh/dkgl_simple_texture_vert_dksh.h"  // effects (zoom-blur / color filter)
#include "dksh/dkgl_slow_time_frag_dksh.h"  // FIX 138: SlowTimeEffect (jak3 slow-time)
#include "dksh/dkgl_slow_time_vert_dksh.h"
// Jak X only programs
#include "dksh/dkgl_tex_anim_jakx_frag_dksh.h"
#include "dksh/dkgl_tex_anim_jakx_vert_dksh.h"
#include "dksh/dkgl_sprite_distort_jakx_frag_dksh.h"
#include "dksh/dkgl_sprite_distort_jakx_vert_dksh.h"
#include "dksh/dkgl_sprite_distort_instanced_jakx_frag_dksh.h"
#include "dksh/dkgl_sprite_distort_instanced_jakx_vert_dksh.h"
#include "dksh/dkgl_car_texture_layer_frag_dksh.h"
#include "dksh/dkgl_car_texture_layer_vert_dksh.h"
#include "dksh/dkgl_motion_blur_frag_dksh.h"
#include "dksh/dkgl_movie_yuv_frag_dksh.h"
#include "dksh/dkgl_movie_yuv_vert_dksh.h"
#include "dksh/dkgl_motion_blur_vert_dksh.h"
#include "dksh/dkgl_plain_texture_frag_dksh.h"
#include "dksh/dkgl_plain_texture_vert_dksh.h"
#include "dksh/dkgl_sprite_distort_jakx_frag_jak2_dksh.h"
#include "dksh/dkgl_sprite_distort_jakx_vert_jak2_dksh.h"
#include "dksh/dkgl_sprite_distort_instanced_jakx_frag_jak2_dksh.h"
#include "dksh/dkgl_sprite_distort_instanced_jakx_vert_jak2_dksh.h"
// jak2 screen constants (HEIGHT_SCALE 0.5, SCISSOR_HEIGHT 416), see game/CMakeLists.txt
#include "dksh/dkgl_direct_basic_textured_vert_jak2_dksh.h"
#include "dksh/dkgl_direct_basic_vert_jak2_dksh.h"
#include "dksh/dkgl_emerc_vert_jak2_dksh.h"
#include "dksh/dkgl_generic_vert_jak2_dksh.h"
#include "dksh/dkgl_glow_depth_copy_vert_jak2_dksh.h"  // T126
#include "dksh/dkgl_glow_draw_vert_jak2_dksh.h"
#include "dksh/dkgl_merc2_vert_jak2_dksh.h"
#include "dksh/dkgl_ocean_common_vert_jak2_dksh.h"
#include "dksh/dkgl_shadow_vert_jak2_dksh.h"
#include "dksh/dkgl_shadow2_vert_jak2_dksh.h"  // §7.2 phase 2
#include "dksh/dkgl_sprite_distort_frag_jak2_dksh.h"  // T127: frag SCISSOR_HEIGHT 416
#include "dksh/dkgl_sprite_distort_vert_jak2_dksh.h"
#include "dksh/dkgl_tfrag3_vert_jak2_dksh.h"  // §7.0 D: tfrag water vert HEIGHT_SCALE 0.5
#include "dksh/dkgl_etie_vert_jak2_dksh.h"  // §7.0 E: tie envmap vert HEIGHT_SCALE 0.5
#include "dksh/dkgl_etie_base_vert_jak2_dksh.h"  // §7.0 E: tie envmap base vert

#include "game/switch/run_log.h"

// T126: GL Sprite3_Glow.cpp (compiled into this build; it has no header declaration)
bool glow_math(const SpriteGlowConsts* consts,
               bool skip_uv_clamp,
               const void* vec_data,
               const void* adgif_data,
               SpriteGlowOutput* out);

namespace dkgl {
extern bool g_no_ubo_reuse;  // dkgl_draw.cpp, J18 A/B
namespace {

// ---- memory: one CPU-visible memblock ----------------------------------------------------
// kSlots frame slots (each: command memory + vertex/index ring + UBO ring) + one persistent
// region (init-time glBufferData). A slot is rewritten kSlots captures later and only after
// the fence signalled by the last frame that called its lists (record_bucket).
constexpr u32 kSlots = 3;
constexpr u32 kCmdBytes = 512 * 1024;
constexpr u32 kCmdSpareBytes = 256 * 1024;   // handed to deko3d if a slot's command memory fills
constexpr u32 kDataBytes = 8 * 1024 * 1024;  // ocean + Generic2 (T111) re-upload per bucket
// one <=512 B slice per draw; #19: 1.5 MB = ocean (~190 KB) + ~2400 merc draws
constexpr u32 kUboBytes = 1536 * 1024;
constexpr u32 kSlotBytes = kCmdBytes + kCmdSpareBytes + kDataBytes + kUboBytes;
constexpr u32 kPersistBytes = 2 * 1024 * 1024;
constexpr u32 kMemBytes = kSlots * kSlotBytes + kPersistBytes;
constexpr u32 kCodeBytes = 64 * 1024;
constexpr u32 kTexImages = dklimits::kTexSlots;  // FIX 119: matches dkdev kMaxTexImages (store slots, dktexgpu descriptor slots)

struct Ring {
  u32 base = 0;  // offset into s_mem
  u32 size = 0;
  u32 used = 0;
  u32 high = 0;
  u32 fails = 0;
};

bool s_active = false;
DkMemBlock s_mem = nullptr;
DkMemBlock s_code = nullptr;
u8* s_cpu = nullptr;
DkGpuAddr s_gpu = 0;
DkCmdBuf s_cb = nullptr;
DkFence s_fence[kSlots];
bool s_fence_armed[kSlots] = {};
// J7: set by record_bucket when this frame actually called dkgl lists; record_frame_fence
// signals the slot fence once per frame instead of per bucket (see record_bucket comment).
bool s_frame_lists_called = false;
Ring s_data[kSlots], s_ubo[kSlots], s_persist;
u32 s_slot = 0;          // slot being recorded / last recorded
// J18 (AI-assisted): bumped on every UBO ring reset. Row I slice reuse is keyed on this,
// not on s_slot: s_captures % kSlots repeats, so a program idle for kSlots-1 frames (or a
// capture that aborted after the reset) could re-bind a slice whose memory was recycled.
u32 s_ubo_gen = 0;
u64 s_captures = 0;
bool s_recording = false;
bool s_spare_used = false;
u64 s_cmd_overflows = 0;
int s_fb_w = 1280, s_fb_h = 720;

// #19 eye probe (AI-assisted), gated by gk_dkgl_eyeprobe.txt on the SD: after the eye
// bucket replayed, copy ALL 40 eye slots into a CPU buffer and log a per-slot content map
// two frames later ('#' content, '+' partial, '.' black, 'x' no image). Black NPC slots +
// Jak's working means the eye pass skips those slots; content everywhere means Merc2's
// sampling is the suspect. EyeRenderer::run_gpu also logs which iris/pupil/lid source
// textures the pool missed (with their tbps) during the probe window -- skipped quads
// leave the slot black because glClearBufferfv is not implemented in dkgl, so the
// pristine image is black, not red.
dkpool::PoolBuffer s_eyeprobe_buf;
DkFence s_eyeprobe_fence;
bool s_eyeprobe_armed = false;
bool s_eyeprobe_on = false;
bool s_eyeprobe_have[40] = {};
int s_src_probe_frames = 0;  // capture frames in which run_gpu logs source misses
int s_src_probe_budget = 0;  // max miss lines per window
u64 s_eyeprobe_at = 0, s_eyeprobe_last = 0, s_eyeprobe_rounds = 0;

// #J12 map probe (AI-assisted), gated by gk_dkgl_mapprobe.txt on the SD: the jak3 HUD
// minimap renders off-screen into the ProgressRenderer FBO ("PC-MAP", fbp 126 ->
// VRAM 4032; minimap.gc's frame-1 sets :fbp (-> *map-texture-base* vram-page) and the
// no-"Unknown fbp" HW log proves that address still lands on jak2's 126/4032 pair),
// then the HUD samples it inside the circular frame. If the off-screen capture or the
// texture re-publish breaks, the square map content ends up wrong while the circle
// frame stays put -- the "circle on one side, square on the other" report. This
// copies the 128x128 FBO texture after the frame's dkgl lists ran and logs a content
// summary with the same two-present safety as the eye probe.
dkpool::PoolBuffer s_mapprobe_buf;
DkFence s_mapprobe_fence;
bool s_mapprobe_armed = false;
bool s_mapprobe_on = false;
u64 s_mapprobe_at = 0, s_mapprobe_last = 0, s_mapprobe_rounds = 0;

struct Segment {
  DkCmdList list = 0;
  bool frame_target = false;  // the caller re-binds the frame target before calling it
  // T112: a blit segment has no list -- the frame image is only known at record time, so
  // record_bucket copies frame -> blit_dst_tex there (glBlitFramebuffer in DepthCue).
  bool blit = false;
  u32 blit_dst_tex = 0;
  DkImageRect blit_src{}, blit_dst{};
  bool blit_linear = false;
  bool blit_prev = false;  // §7.0 C: copy from last frame's image (jak2 BlitDisplays, bucket 3)
  // §7.2 half-res sky (AI-assisted): the reverse direction -- blit_dst_tex is the SOURCE
  // image, copied into the frame colour target (the sky composite). No list.
  bool blit_to_frame = false;
  // FIX 136 (AI-assisted, J13): the FBO -> FBO direction -- blit_src_tex is the SOURCE
  // image, blit_dst_tex the destination (glBlitFramebuffer with both fbos nonzero).
  u32 blit_src_tex = 0;
  // T129a (AI-assisted): glGenerateMipmap -- level L-1 -> L blits inside blit_dst_tex.
  // blit_src holds the level-0 rect; the replay halves it per level.
  u32 blit_mips = 0;
};
struct BucketLists {
  std::vector<Segment> segs;
  bool valid = false;
  u64 draws = 0;  // draws recorded by the last run (eye lists skip their barrier when 0)
};
// dkgl buckets, in GL bucket order (OpenGLRenderer.cpp init_bucket_renderers_jakN).
// Jak 1: 4 ocean-mid-far, the 10 Generic2 buckets (T111), 47 shadow (T113), 63 ocean-near,
// 64 depth-cue (T112). kBlackoutList is not a GOAL bucket: it is the pmode_alp fade that
// OpenGLRenderer::do_pcrtc_effects draws over the finished frame.
// TODO #5 / #19: the 8 merc buckets (10 17 45 49 52 55 58 61, MercDk.h kJak1Buckets) run the
// GL Merc2: characters (merc2) and their shine (emerc). gk_dkgl_nativemerc.txt makes the
// merc2 program inert, so only emerc reaches the GPU and the native MercDk draws characters.
// #19: bucket 54 "common-pris-eyes" runs the GL EyeRenderer, so Merc2 samples eye textures
// through its normal eye_renderer lookup (gk_dkgl_nativeeyes.txt: native deko3d eye pass).
constexpr int kBlackoutList = 1000;
// T125 (AI-assisted): the TextureAnimator dispatches (PC_PORT imm-12 in the jak2 tex
// buckets) record into their OWN list, like the blackout -- not a GOAL bucket. It is
// called by record_tex_anim() right before the native sprite bucket 313 draws, which
// samples the animator's pool textures (skull gems).
constexpr int kTexAnimList = 1001;
// T126 (AI-assisted): the GlowRenderer flush (probe FBOs + final additive draws) records into
// its own list too; record_glow() calls it right after the native sprite bucket.
constexpr int kGlowList = 1002;
// T127 (AI-assisted): the Sprite3 distorter (scattergun heat haze) draws into its own list;
// record_distort() calls it right BEFORE the native sprite bucket (GL render_jak2 order).
constexpr int kDistortList = 1003;
// FIX 138 (AI-assisted): BlitDisplays' end-of-frame effects (do_copy_back -- the 0x11
// copy-back restore, do_zoom_blur, do_slow_time). GL runs them from OpenGLRenderer::render
// AFTER every bucket and BEFORE do_pcrtc_effects; dkgl captures them at capture_end into
// this list and record_copy_back() replays it right before record_blackout(), the same
// position. A/B flag: gk_dkgl_copyback.txt (absent = the pendings are never consumed, the
// exact pre-FIX-138 behavior).
constexpr int kCopyBackList = 1004;
// Jak X movies (AI-assisted): a movie frame replaces the whole bucket walk; capture_movie()
// records it here and record_movie() plays it.
constexpr int kMovieList = 1005;
constexpr int kJak1Buckets[] = {4,  10, 11, 17, 18, 24, 30, 45, 46, 47, 48, 49, 50, 51,
                                52, 53, 54, 55, 56, 58, 59, 61, 62, 63, 64, kBlackoutList};
// 48 / 51 (pris-tex) only run the level NPC eyes found there (PrisTexEyes, #19).
// Jak 2 (§7.2 phase 1, DKGL_TODO #14): every jak2 bucket whose GL renderer already runs
// through dkgl -- the 40 Merc2 buckets, 38 Generic2 + effects 315 (LIGHTNING), ocean 6/310,
// sky-draw 5 and screen-filter 321 (DirectRenderer, direct_basic_textured), shadow 195 +
// shadow2 314 (§7.2 phase 2: Shadow2, same two instances GL registers), progress 320 +
// debug2 / debug-no-zbuf2 / debug3 (§7.2 phase 2: the menus -- ProgressRenderer loading bars
// + pause minimap and the DirectRenderer menu/HUD-text buckets, jak1 debug 67 equivalents).
// T128 (AI-assisted): gmerc-warp 317 runs GL Warp (FramebufferCopier frame copy via
// blit_framebuffer + Generic2 WARP) -- the scattergun's red cone (skel-gun-red-cone).
// Still inert on
// purpose: particles 313 (Sprite3 works for
// jak2 too, but the sprite3 program is not in the T103 dkgl table yet -- a later phase)
// and the tfrag/tie/shrub
// buckets the native passes take over in later phases. Ascending = GL dispatch order.
constexpr int kJak2Buckets[] = {
    (int)jak2::BucketId::BUCKET_3,  // §7.0 C: GL BlitDisplays (menu backdrop copy)
    (int)jak2::BucketId::SKY_DRAW,       (int)jak2::BucketId::OCEAN_MID_FAR,
    (int)jak2::BucketId::MERC_L0_TFRAG,  (int)jak2::BucketId::GMERC_L0_TFRAG,
    (int)jak2::BucketId::MERC_L1_TFRAG,  (int)jak2::BucketId::GMERC_L1_TFRAG,
    (int)jak2::BucketId::MERC_L2_TFRAG,  (int)jak2::BucketId::GMERC_L2_TFRAG,
    (int)jak2::BucketId::MERC_L3_TFRAG,  (int)jak2::BucketId::GMERC_L3_TFRAG,
    (int)jak2::BucketId::MERC_L4_TFRAG,  (int)jak2::BucketId::GMERC_L4_TFRAG,
    (int)jak2::BucketId::MERC_L5_TFRAG,  (int)jak2::BucketId::GMERC_L5_TFRAG,
    (int)jak2::BucketId::MERC_L0_SHRUB,  (int)jak2::BucketId::GMERC_L0_SHRUB,
    (int)jak2::BucketId::MERC_L1_SHRUB,  (int)jak2::BucketId::GMERC_L1_SHRUB,
    (int)jak2::BucketId::MERC_L2_SHRUB,  (int)jak2::BucketId::GMERC_L2_SHRUB,
    (int)jak2::BucketId::MERC_L3_SHRUB,  (int)jak2::BucketId::GMERC_L3_SHRUB,
    (int)jak2::BucketId::MERC_L4_SHRUB,  (int)jak2::BucketId::GMERC_L4_SHRUB,
    (int)jak2::BucketId::MERC_L5_SHRUB,  (int)jak2::BucketId::GMERC_L5_SHRUB,
    (int)jak2::BucketId::MERC_L0_ALPHA,  (int)jak2::BucketId::GMERC_L0_ALPHA,
    (int)jak2::BucketId::MERC_L1_ALPHA,  (int)jak2::BucketId::GMERC_L1_ALPHA,
    (int)jak2::BucketId::MERC_L2_ALPHA,  (int)jak2::BucketId::GMERC_L2_ALPHA,
    (int)jak2::BucketId::MERC_L3_ALPHA,  (int)jak2::BucketId::GMERC_L3_ALPHA,
    (int)jak2::BucketId::MERC_L4_ALPHA,  (int)jak2::BucketId::GMERC_L4_ALPHA,
    (int)jak2::BucketId::MERC_L5_ALPHA,  (int)jak2::BucketId::GMERC_L5_ALPHA,
    (int)jak2::BucketId::MERC_LCOM_TFRAG, (int)jak2::BucketId::GMERC_LCOM_TFRAG,
    (int)jak2::BucketId::MERC_LCOM_SHRUB, (int)jak2::BucketId::SHADOW,  // §7.2 phase 2
    (int)jak2::BucketId::MERC_L0_PRIS,   (int)jak2::BucketId::GMERC_L0_PRIS,
    (int)jak2::BucketId::MERC_L1_PRIS,   (int)jak2::BucketId::GMERC_L1_PRIS,
    (int)jak2::BucketId::MERC_L2_PRIS,   (int)jak2::BucketId::GMERC_L2_PRIS,
    (int)jak2::BucketId::MERC_L3_PRIS,   (int)jak2::BucketId::GMERC_L3_PRIS,
    (int)jak2::BucketId::MERC_L4_PRIS,   (int)jak2::BucketId::GMERC_L4_PRIS,
    (int)jak2::BucketId::MERC_L5_PRIS,   (int)jak2::BucketId::GMERC_L5_PRIS,
    (int)jak2::BucketId::MERC_LCOM_PRIS, (int)jak2::BucketId::GMERC_LCOM_PRIS,
    (int)jak2::BucketId::MERC_L0_PRIS2,  (int)jak2::BucketId::GMERC_L0_PRIS2,
    (int)jak2::BucketId::MERC_L1_PRIS2,  (int)jak2::BucketId::GMERC_L1_PRIS2,
    (int)jak2::BucketId::MERC_L2_PRIS2,  (int)jak2::BucketId::GMERC_L2_PRIS2,
    (int)jak2::BucketId::MERC_L3_PRIS2,  (int)jak2::BucketId::GMERC_L3_PRIS2,
    (int)jak2::BucketId::MERC_L4_PRIS2,  (int)jak2::BucketId::GMERC_L4_PRIS2,
    (int)jak2::BucketId::MERC_L5_PRIS2,  (int)jak2::BucketId::GMERC_L5_PRIS2,
    (int)jak2::BucketId::MERC_L0_WATER,  (int)jak2::BucketId::GMERC_L0_WATER,
    (int)jak2::BucketId::TFRAG_W_L0_WATER,  // §7.0 D: tfrag water
    (int)jak2::BucketId::MERC_L1_WATER,  (int)jak2::BucketId::GMERC_L1_WATER,
    (int)jak2::BucketId::TFRAG_W_L1_WATER,  // §7.0 D: tfrag water
    (int)jak2::BucketId::MERC_L2_WATER,  (int)jak2::BucketId::GMERC_L2_WATER,
    (int)jak2::BucketId::TFRAG_W_L2_WATER,  // §7.0 D: tfrag water
    (int)jak2::BucketId::MERC_L3_WATER,  (int)jak2::BucketId::GMERC_L3_WATER,
    (int)jak2::BucketId::TFRAG_W_L3_WATER,  // §7.0 D: tfrag water
    (int)jak2::BucketId::MERC_L4_WATER,  (int)jak2::BucketId::GMERC_L4_WATER,
    (int)jak2::BucketId::TFRAG_W_L4_WATER,  // §7.0 D: tfrag water
    (int)jak2::BucketId::MERC_L5_WATER,  (int)jak2::BucketId::GMERC_L5_WATER,
    (int)jak2::BucketId::TFRAG_W_L5_WATER,  // §7.0 D: tfrag water
    (int)jak2::BucketId::MERC_LCOM_WATER,
    (int)jak2::BucketId::OCEAN_NEAR,      (int)jak2::BucketId::SHADOW2,  // §7.2 phase 2
    (int)jak2::BucketId::EFFECTS,
    (int)jak2::BucketId::GMERC_WARP,  // T128
    (int)jak2::BucketId::DEBUG_NO_ZBUF1,  // 318: boot logo (GL TextureUploadHandler + direct)
    (int)jak2::BucketId::PROGRESS,    // §7.2 phase 2: menus (loading bars + pause minimap)
    (int)jak2::BucketId::SCREEN_FILTER,
    (int)jak2::BucketId::DEBUG2,      // §7.2 phase 2: menus + HUD text (jak1 debug 67 equiv)
    (int)jak2::BucketId::DEBUG_NO_ZBUF2,
    (int)jak2::BucketId::DEBUG3,
    kBlackoutList,
    kTexAnimList,   // T125: stays above every real bucket id, like the blackout
    kGlowList,      // T126
    kDistortList,   // T127
    kCopyBackList};  // FIX 138
constexpr int kJak1Count = sizeof(kJak1Buckets) / sizeof(kJak1Buckets[0]);
constexpr int kJak2Count = sizeof(kJak2Buckets) / sizeof(kJak2Buckets[0]);
// jak2 eye.gc: vu1-bucket-map with (merc-mode eye) puts a character's eye DMA in its level's
// tex-lN-{tfrag,shrub,alpha,pris,pris2,water} or tex-lcom-{tfrag,shrub,pris,water} bucket
// (lcom-pris2 has no GL renderer). GL's TextureUploadHandler draws eyes in all of them, so
// init_jak2 merges these 40 into the table as PrisTexEyes lists.
constexpr int kJak2EyeTexCount = 6 * 6 + 4;
// §7.0 E (AI-assisted): the tie buckets GL registers Tie3 renderers on. The 24 category
// buckets (TIE_T/ETIE_T alpha, TIE_W/ETIE_W water) carry EMPTY chains -- all data comes
// from the level's Tie3 master on TIE_L{n}_TFRAG, which is why the masters are in the
// table too (their chain holds the per-frame setup). Stride arithmetic = GL
// GET_BUCKET_ID_FOR_LIST, so the ids cannot drift from init_bucket_renderers_jak2.
constexpr int jak2_tie_lvl(jak2::BucketId a, jak2::BucketId b, int i) {
  return (int)a + ((int)b - (int)a) * i;
}
bool is_jak2_tie_bucket(int b) {
  for (int l = 0; l < 6; l++) {
    if (b == jak2_tie_lvl(jak2::BucketId::TIE_L0_TFRAG, jak2::BucketId::TIE_L1_TFRAG, l) ||
        b == jak2_tie_lvl(jak2::BucketId::TIE_T_L0_ALPHA, jak2::BucketId::TIE_T_L1_ALPHA, l) ||
        b == jak2_tie_lvl(jak2::BucketId::ETIE_T_L0_ALPHA, jak2::BucketId::ETIE_T_L1_ALPHA, l) ||
        b == jak2_tie_lvl(jak2::BucketId::TIE_W_L0_WATER, jak2::BucketId::TIE_W_L1_WATER, l) ||
        b == jak2_tie_lvl(jak2::BucketId::ETIE_W_L0_WATER, jak2::BucketId::ETIE_W_L1_WATER, l)) {
      return true;
    }
  }
  return false;
}
constexpr int kJak2TieExtra = 5 * 6;  // 6 masters + 4 categories x 6 levels
constexpr int kJak2TableMax = kJak2Count + kJak2EyeTexCount + kJak2TieExtra;
// J2 (AI-assisted, jak3 bringup -- docs/deko3d/jak3-bucket-census.md): the jak3 fixed
// table, GL dispatch order (OpenGLRenderer::init_bucket_renderers_jak3 511-786).
// Everything here runs a GL renderer class that already works through dkgl: blit
// (BlitDisplays), sky + progress-hack (DirectRenderer), ocean x2, the lcom merc/generic
// rows (incl. the PRIM gmerc2 row), generic-sprite-1/2 (PRIM) + generic-sprite-3
// (LIGHTNING), shadow x3 (three Shadow2 instances, the §7.2 phase-2 pattern), warp
// (T128 pattern), debug-no-zbuf1, the HUD progress trio (ProgressRenderer) + debug
// trio (DirectRenderer).
// Deliberately NOT here (census §2 / G-gaps): vis 2 (CPU-side, like jak2), hfrag 8
// (native HfragDk takes it, J3), particles 570 (Sprite3 -- G1, no sprite3 program in
// the dkgl table yet), the per-level NORMAL/TRANS tfrag + shrub DRAW buckets (the
// native passes decide, J3) and the lcom-pris2 ids 456-460 (GL registers nothing
// there either -- verified by grep 2026-11-18).
// The per-level merc/gmerc/gmerc2 rows (16/level, water = merc + gmerc + gmerc2 +
// tfrag-w) are added by init_jak3's stride loops, never hardcoded (10 levels,
// GET_BUCKET_ID_FOR_LIST arithmetic -- the census stride rule).
constexpr int kJak3Buckets[] = {
    (int)jak3::BucketId::BLIT_START,
    (int)jak3::BucketId::SKY,
    (int)jak3::BucketId::OCEAN_MID_FAR,
    (int)jak3::BucketId::PROGRESS_HACK,  // GL bucket 7 "progress-hack" (menu box hack)
    (int)jak3::BucketId::MERC_LCOM_TFRAG,  (int)jak3::BucketId::GMERC_LCOM_TFRAG,
    (int)jak3::BucketId::MERC_LCOM_SHRUB,
    (int)jak3::BucketId::SHADOW,   // §7.2 phase-2 pattern: three Shadow2 instances
    (int)jak3::BucketId::MERC_LCOM_PRIS,   (int)jak3::BucketId::GMERC_LCOM_PRIS,
    (int)jak3::BucketId::GMERC2_LCOM_PRIS,  // "gmerc2-lcom-pris" (PRIM)
    (int)jak3::BucketId::OCEAN_NEAR,
    (int)jak3::BucketId::MERC_LCOM_WATER,  (int)jak3::BucketId::GMERC2_LCOM_WATER,
    (int)jak3::BucketId::GENERIC_SPRITE_1,  // "generic-sprite-1" (PRIM)
    (int)jak3::BucketId::GENERIC_SPRITE_2,  // "generic-sprite-2" (PRIM)
    (int)jak3::BucketId::GENERIC_SPRITE_3,  // "generic-sprite-3" (LIGHTNING)
    (int)jak3::BucketId::SHADOW2,           (int)jak3::BucketId::SHADOW3,
    (int)jak3::BucketId::GENERIC_WARP,  // T128: "generic-warp"
    (int)jak3::BucketId::DEBUG_NO_ZBUF1,  // 577 uploads (jak2 bucket 318 pattern)
    (int)jak3::BucketId::HUD_DRAW_HUD_ALPHA,  // "hud-draw-hud-alpha"
    (int)jak3::BucketId::HUD_DRAW_PRIS2,      // "hud-draw-pris2"
    (int)jak3::BucketId::BUCKET582,           // "progress"
    (int)jak3::BucketId::DEBUG,               (int)jak3::BucketId::DEBUG_NO_ZBUF2,
    (int)jak3::BucketId::DEBUG_MENU,
    kBlackoutList,
    kTexAnimList,  // T125 pattern: above every real bucket id, like the blackout
    kGlowList,    // T126
    kDistortList,
    kCopyBackList};  // FIX 138: BlitDisplays do_copy_back / zoom-blur / slow-time
constexpr int kJak3Count = sizeof(kJak3Buckets) / sizeof(kJak3Buckets[0]);
// jak3 eye.gc: like jak2, the level NPC eye DMA rides the tex buckets, so every tex id
// GL gives a TextureUploadHandler becomes a PrisTexEyes list here: 6/level x 10,
// lcom tfrag/shrub/pris/water + the singles 4 461 568 575 578 580. The lcom-pris2 tex
// id 456 is unregistered in GL too (census §2), so it is not in the table at all.
constexpr int kJak3EyeTexCount = 6 * 10 + 4 + 6;
// §7.0 E pattern: the tie ids GL registers Tie3 renderers on. Per level the master
// (TIE_Ln_TFRAG) + FIVE categories -- jak3 gives NORMAL_ENVMAP its own ETIE_Ln_TFRAG
// bucket, jak2 has four categories.
constexpr int jak3_tie_lvl(jak3::BucketId a, jak3::BucketId b, int i) {
  return (int)a + ((int)b - (int)a) * i;
}
bool is_jak3_tie_bucket(int b) {
  for (int l = 0; l < 10; l++) {
    if (b == jak3_tie_lvl(jak3::BucketId::TIE_L0_TFRAG, jak3::BucketId::TIE_L1_TFRAG, l) ||
        b == jak3_tie_lvl(jak3::BucketId::ETIE_L0_TFRAG, jak3::BucketId::ETIE_L1_TFRAG, l) ||
        b == jak3_tie_lvl(jak3::BucketId::TIE_L0_ALPHA, jak3::BucketId::TIE_L1_ALPHA, l) ||
        b == jak3_tie_lvl(jak3::BucketId::ETIE_L0_ALPHA, jak3::BucketId::ETIE_L1_ALPHA, l) ||
        b == jak3_tie_lvl(jak3::BucketId::TIE_L0_WATER, jak3::BucketId::TIE_L1_WATER, l) ||
        b == jak3_tie_lvl(jak3::BucketId::ETIE_L0_WATER, jak3::BucketId::ETIE_L1_WATER, l)) {
      return true;
    }
  }
  return false;
}
// The 16 per-level merc/generic/tfrag-water stride families init_jak3 registers
// (census §3): the eye-list pass in init_jak3_foreground must skip exactly these.
bool is_jak3_merc_bucket(int b) {
  const struct {
    jak3::BucketId a, b;
  } fam[] = {
      {jak3::BucketId::MERC_L0_TFRAG, jak3::BucketId::MERC_L1_TFRAG},
      {jak3::BucketId::GMERC_L0_TFRAG, jak3::BucketId::GMERC_L1_TFRAG},
      {jak3::BucketId::MERC_L0_SHRUB, jak3::BucketId::MERC_L1_SHRUB},
      {jak3::BucketId::GMERC_L0_SHRUB, jak3::BucketId::GMERC_L1_SHRUB},
      {jak3::BucketId::MERC_L0_ALPHA, jak3::BucketId::MERC_L1_ALPHA},
      {jak3::BucketId::GMERC_L0_ALPHA, jak3::BucketId::GMERC_L1_ALPHA},
      {jak3::BucketId::MERC_L0_PRIS, jak3::BucketId::MERC_L1_PRIS},
      {jak3::BucketId::GMERC_L0_PRIS, jak3::BucketId::GMERC_L1_PRIS},
      {jak3::BucketId::GMERC2_L0_PRIS, jak3::BucketId::GMERC2_L1_PRIS},
      {jak3::BucketId::MERC_L0_PRIS2, jak3::BucketId::MERC_L1_PRIS2},
      {jak3::BucketId::GMERC_L0_PRIS2, jak3::BucketId::GMERC_L1_PRIS2},
      {jak3::BucketId::GMERC2_L0_PRIS2, jak3::BucketId::GMERC2_L1_PRIS2},
      {jak3::BucketId::MERC_L0_WATER, jak3::BucketId::MERC_L1_WATER},
      {jak3::BucketId::GMERC_L0_WATER, jak3::BucketId::GMERC_L1_WATER},
      {jak3::BucketId::GMERC2_L0_WATER, jak3::BucketId::GMERC2_L1_WATER},
      {jak3::BucketId::TFRAG_L0_WATER, jak3::BucketId::TFRAG_L1_WATER},
  };
  for (const auto& f : fam) {
    for (int l = 0; l < 10; l++) {
      if (jak3_tie_lvl(f.a, f.b, l) == b) {
        return true;
      }
    }
  }
  return false;
}
constexpr int kJak3TieExtra = 6 * 10;   // master + 5 categories x 10 levels
constexpr int kJak3MercExtra = 16 * 10;  // 16 merc/generic/tfrag-water rows per level
constexpr int kJak3TableMax = kJak3Count + kJak3EyeTexCount + kJak3TieExtra + kJak3MercExtra;
// FIX 138: +1 for kCopyBackList (a dkgl side list, not a GOAL bucket -- census counts
// the blackout/texanim/glow/distort side lists the same way).
static_assert(kJak3TableMax == 322, "jak3-bucket-census.md section 3");
// Jak X: dk_jakx_buckets.h plus the five side lists (the largest table: both viewports).
constexpr int kJakXSideLists[] = {kBlackoutList, kTexAnimList, kGlowList, kDistortList,
                                  kCopyBackList, kMovieList};
constexpr int kJakXTableMax =
    dkjakx::kNumDkgl + (int)(sizeof(kJakXSideLists) / sizeof(kJakXSideLists[0]));
constexpr int kMaxBuckets =
    std::max({kJak1Count, kJak2TableMax, kJak3TableMax, kJakXTableMax});
int s_jak2_ids[kJak2TableMax];
int s_jak3_ids[kJak3TableMax];
// Jak X (AI-assisted): dk_jakx_buckets.h (checked against the GL renderer by
// test/test_dk_jakx_buckets.cpp) plus the five side lists.
int s_jakx_ids[kJakXTableMax];
// Jak X: GL m_bucket_viewports for the buckets in the table (by GOAL bucket id).
int8_t s_jakx_view[(int)jakx::BucketId::MAX_BUCKETS];
// The active table (selected in init; defaults to jak1 so the file is safe pre-init).
const int* s_bucket_ids = kJak1Buckets;
int s_bucket_count = kJak1Count;
BucketLists s_lists[kMaxBuckets];
bool s_eye_list[kMaxBuckets] = {};  // lists that write eye textures (barrier before merc)
int list_index(int bucket) {
  for (int i = 0; i < s_bucket_count; ++i) {
    if (s_bucket_ids[i] == bucket) {
      return i;
    }
  }
  return -1;
}
int s_cur_bucket = -1;
// FIX 135 (AI-assisted): s_sky_menu_entry is set when the jak2 menu-entry frame capture
// (fx-copy-buf: bucket 3's PC_PORT 0x10, blit-displays.gc's menu-mode branch) runs THIS
// frame. Bucket 3 runs before the sky bucket, so the flag is readable when the half-res
// decision is made; it forces the entry frame full-res even when coming from gameplay
// (FIX 134's prev-draw detector is one frame late there and lets the 720->360->720
// round-trip blur the frame the menu captures its frozen picture from). One-shot:
// cleared in capture_begin. s_sky_menu_late counts frames where half-res DID run but the
// sky bucket turned out menu-sized (drew <= kSkyMenuDrawMax) -- an exemption miss that
// would blur the backdrop; pure diagnostic, logged as `late` in the dkgl stats line.
bool s_sky_menu_entry = false;
bool s_sky_cleared = false;  // FIX 211: this frame's sky layer started with a clear, not a copy
u64 s_sky_menu_late = 0;
// FIX 143 probe (AI-assisted): jak3's sky bucket had NO counter -- "sky halfres" is
// jak2-gated (sky_halfres_wants), so a sky that stopped drawing on jak3 (desert "kinda
// black", 2026-11-20) was invisible in the stats line. Cumulative SKY-bucket draws.
u64 s_sky_draws = 0;
// FIX 165 (AI-assisted): provably-empty dkgl buckets skipped whole (see bucket_chain_inert
// below run_bucket's FIX 146 walker). Cumulative since boot, printed in the [dkgl] ocean
// census line as `empty skip` -- a healthy mission run should show roughly
// (s_bucket_count - ~20 live buckets) per frame here.
u64 s_empty_skips = 0;
// §7.0 E HW debug (AI-assisted): per-bucket draw/index census. The tie category buckets
// draw through the shared emitter like everything else; on the 98878af1 HW run bucket 266
// (ETIE_W_L1_WATER) burned ~15.6 ms/frame of GPU while its plain-water twin 265 (same
// geometry, same visibility, tfrag3 single pass) stayed under 0.14 ms. The counts below
// discriminate "far too many draws" (category-range bug) from "degenerate index counts"
// (vertex/index bug). Totals accumulate between census lines and reset on each.
u64 s_census_draws[kMaxBuckets] = {};
u64 s_census_idx[kMaxBuckets] = {};
u32 s_census_idx_max[kMaxBuckets] = {};
// Row I (AI-assisted): glDraw* attempts per list since the last [dkgl] perf line.
// Merc2's cost is CPU-side, so the b201/b205 draw counts give the per-draw divisor
// for the glUniform / bone-UBO / int-skip counters printed next to them.
u64 s_win_draws[kMaxBuckets] = {};
int s_tie_census_idx[6 * 10];  // §7.0 E census: jak2 5/level, J2 jak3 6/level x 10
int s_tie_census_n = 0;
bool s_seg_open = false;
bool s_seg_frame = false;
u32 s_color_mask = DkColorMask_RGBA;  // T113: last glColorMask emitted (segments re-apply it)

bool ring_take(Ring& r, u32 bytes, u32 align, void** cpu, u64* gpu) {
  const u32 a = align ? align : 1;
  const u32 off = (r.used + a - 1) & ~(a - 1);
  if (off + bytes > r.size) {
    r.fails++;
    return false;
  }
  r.used = off + bytes;
  r.high = r.used > r.high ? r.used : r.high;
  *cpu = s_cpu + r.base + off;
  *gpu = s_gpu + r.base + off;
  return true;
}

// deko3d asks for more command memory when a slot's region is full: give it the slot's
// spare region once, then stop recording for the frame (lists stay valid, the frame just
// loses the rest of the ocean).
void cmd_add_mem(void*, DkCmdBuf cb, size_t min_size) {
  s_cmd_overflows++;
  if (!s_spare_used && min_size <= kCmdSpareBytes) {
    s_spare_used = true;
    dkCmdBufAddMemory(cb, s_mem, s_slot * kSlotBytes + kCmdBytes, kCmdSpareBytes);
    return;
  }
  // No memory left: give it the spare again would corrupt the lists. Log; the caller
  // notices s_cmd_overflows and drops this frame's lists.
  switch_run_logf("[dkgl] command memory exhausted (need %u B)", (unsigned)min_size);
  dkCmdBufAddMemory(cb, s_mem, s_slot * kSlotBytes + kCmdBytes, kCmdSpareBytes);
}

// ---- shaders: own code memblock, same .dksh layout as dk_device.cpp load_shader --------
struct DkshHeader {
  uint32_t magic;
  uint32_t header_sz;
  uint32_t control_sz;
  uint32_t code_sz;
  uint32_t programs_off;
  uint32_t num_programs;
};

bool load_shader(DkShader* out, const uint8_t* blob, uint32_t size, uint32_t* offset) {
  if (size < sizeof(DkshHeader)) {
    return false;
  }
  DkshHeader hdr;
  memcpy(&hdr, blob, sizeof(hdr));
  if (hdr.control_sz + hdr.code_sz > size) {
    return false;
  }
  *offset = (*offset + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
  if (*offset + hdr.code_sz > kCodeBytes) {
    switch_run_logf("[dkgl] shader code pool full (%u + %u > %u)", *offset, hdr.code_sz,
                    kCodeBytes);
    return false;
  }
  memcpy((uint8_t*)dkMemBlockGetCpuAddr(s_code) + *offset, blob + hdr.control_sz, hdr.code_sz);
  DkShaderMaker sm;
  dkShaderMakerDefaults(&sm, s_code, *offset);
  sm.control = blob;
  sm.programId = 0;
  dkShaderInitialize(out, &sm);
  if (!dkShaderIsValid(out)) {
    return false;
  }
  *offset += hdr.code_sz;
  return true;
}

struct ProgramShaders {
  const char* name;
  const uint8_t* vert;
  uint32_t vert_size;
  const uint8_t* frag;
  uint32_t frag_size;
  DkShader vsh, fsh;
  bool ok;
  bool jakx_only = false;  // only loaded (and only takes code memory) on Jak X
};
ProgramShaders s_programs[] = {
    {"ocean_common", dkgl_ocean_common_vert_dksh, dkgl_ocean_common_vert_dksh_size,
     dkgl_ocean_common_frag_dksh, dkgl_ocean_common_frag_dksh_size, {}, {}, false},
    {"ocean_envmap", dkgl_ocean_envmap_vert_dksh, dkgl_ocean_envmap_vert_dksh_size,
     dkgl_ocean_envmap_frag_dksh, dkgl_ocean_envmap_frag_dksh_size, {}, {}, false},
    {"ocean_envmap_haze", dkgl_ocean_envmap_haze_vert_dksh,
     dkgl_ocean_envmap_haze_vert_dksh_size, dkgl_ocean_envmap_haze_frag_dksh,
     dkgl_ocean_envmap_haze_frag_dksh_size, {}, {}, false},
    {"ocean_texture", dkgl_ocean_texture_vert_dksh, dkgl_ocean_texture_vert_dksh_size,
     dkgl_ocean_texture_frag_dksh, dkgl_ocean_texture_frag_dksh_size, {}, {}, false},
    {"ocean_texture_mipmap", dkgl_ocean_texture_mipmap_vert_dksh,
     dkgl_ocean_texture_mipmap_vert_dksh_size, dkgl_ocean_texture_mipmap_frag_dksh,
     dkgl_ocean_texture_mipmap_frag_dksh_size, {}, {}, false},
    {"generic", dkgl_generic_vert_dksh, dkgl_generic_vert_dksh_size, dkgl_generic_frag_dksh,
     dkgl_generic_frag_dksh_size, {}, {}, false},  // T111
    {"shadow", dkgl_shadow_vert_dksh, dkgl_shadow_vert_dksh_size, dkgl_shadow_frag_dksh,
     dkgl_shadow_frag_dksh_size, {}, {}, false},  // T113
    {"shadow2", dkgl_shadow2_vert_dksh, dkgl_shadow2_vert_dksh_size, dkgl_shadow2_frag_dksh,
     dkgl_shadow2_frag_dksh_size, {}, {}, false},  // §7.2 phase 2: jak2 shadow volumes
    {"depth_cue", dkgl_depth_cue_vert_dksh, dkgl_depth_cue_vert_dksh_size,
     dkgl_depth_cue_frag_dksh, dkgl_depth_cue_frag_dksh_size, {}, {}, false},  // T112
    {"direct_basic", dkgl_direct_basic_vert_dksh, dkgl_direct_basic_vert_dksh_size,
     dkgl_direct_basic_frag_dksh, dkgl_direct_basic_frag_dksh_size, {}, {}, false},
    {"direct_basic_textured", dkgl_direct_basic_textured_vert_dksh,
     dkgl_direct_basic_textured_vert_dksh_size, dkgl_direct_basic_textured_frag_dksh,
     dkgl_direct_basic_textured_frag_dksh_size, {}, {}, false},  // far ocean
    // Switch perf (AI-assisted): direct_basic_textured with the scissor + alpha-test
    // discards removed (hand-written, see the .glsl header). dkgl_draw.cpp binds it
    // only for draws whose alpha window rejects nothing and whose scissor is off --
    // same UBO/vertex interface, so it reuses the base program's vert blobs.
    {"direct_basic_textured_fast", dkgl_direct_basic_textured_vert_dksh,
     dkgl_direct_basic_textured_vert_dksh_size, dkgl_direct_basic_textured_fast_frag_dksh,
     dkgl_direct_basic_textured_fast_frag_dksh_size, {}, {}, false},
    {"solid_color", dkgl_solid_color_vert_dksh, dkgl_solid_color_vert_dksh_size,
     dkgl_solid_color_frag_dksh, dkgl_solid_color_frag_dksh_size, {}, {}, false},  // blackout
    {"emerc", dkgl_emerc_vert_dksh, dkgl_emerc_vert_dksh_size, dkgl_emerc_frag_dksh,
     dkgl_emerc_frag_dksh_size, {}, {}, false},  // TODO #5: merc envmap shine
    {"merc2", dkgl_merc2_vert_dksh, dkgl_merc2_vert_dksh_size, dkgl_merc2_frag_dksh,
     dkgl_merc2_frag_dksh_size, {}, {}, false},  // #19: characters
    // merc2 without the alpha test, bound by dkgl_draw.cpp when ignore_alpha is on (Jak X)
    {"merc2_fast", dkgl_merc2_vert_dksh, dkgl_merc2_vert_dksh_size, dkgl_merc2_fast_frag_dksh,
     dkgl_merc2_fast_frag_dksh_size, {}, {}, false},
    {"eye", dkgl_eye_vert_dksh, dkgl_eye_vert_dksh_size, dkgl_eye_frag_dksh,
     dkgl_eye_frag_dksh_size, {}, {}, false},  // #19: eyes
    {"tex_anim", dkgl_tex_anim_vert_dksh, dkgl_tex_anim_vert_dksh_size,
     dkgl_tex_anim_frag_dksh, dkgl_tex_anim_frag_dksh_size, {}, {}, false},  // T125
    // §7.0 D (AI-assisted): jak2 tfrag WATER buckets -- the GL TFragment running
    // unchanged through dkgl ("tfrag3" in the GL ShaderLibrary). tfrag3_no_tex is never
    // selected on Switch (the water trees always have a tod palette).
    {"tfrag3", dkgl_tfrag3_vert_dksh, dkgl_tfrag3_vert_dksh_size, dkgl_tfrag3_frag_dksh,
     dkgl_tfrag3_frag_dksh_size, {}, {}, false},
    // §7.0 E (AI-assisted): jak2 tie TRANS/TRANS_ENVMAP/WATER/WATER_ENVMAP buckets -- the
    // GL Tie3AnotherCategory running unchanged through dkgl. TRANS/WATER base draws use
    // tfrag3 (above); the envmap base draws use etie_base and the additive envmap second
    // pass uses etie. tie_wind is never selected (wind draws only happen in the native
    // NORMAL pass).
    {"etie", dkgl_etie_vert_dksh, dkgl_etie_vert_dksh_size, dkgl_etie_frag_dksh,
     dkgl_etie_frag_dksh_size, {}, {}, false},
    {"etie_base", dkgl_etie_base_vert_dksh, dkgl_etie_base_vert_dksh_size,
     dkgl_etie_base_frag_dksh, dkgl_etie_base_frag_dksh_size, {}, {}, false},
    // T126: GlowRenderer (new_mode path: depth copy, probe on grid, downsample, draw)
    {"glow_depth_copy", dkgl_glow_depth_copy_vert_dksh, dkgl_glow_depth_copy_vert_dksh_size,
     dkgl_glow_depth_copy_frag_dksh, dkgl_glow_depth_copy_frag_dksh_size, {}, {}, false},
    {"glow_probe_on_grid", dkgl_glow_probe_on_grid_vert_dksh,
     dkgl_glow_probe_on_grid_vert_dksh_size, dkgl_glow_probe_on_grid_frag_dksh,
     dkgl_glow_probe_on_grid_frag_dksh_size, {}, {}, false},
    {"glow_probe_downsample", dkgl_glow_probe_downsample_vert_dksh,
     dkgl_glow_probe_downsample_vert_dksh_size, dkgl_glow_probe_downsample_frag_dksh,
     dkgl_glow_probe_downsample_frag_dksh_size, {}, {}, false},
    {"glow_draw", dkgl_glow_draw_vert_dksh, dkgl_glow_draw_vert_dksh_size,
     dkgl_glow_draw_frag_dksh, dkgl_glow_draw_frag_dksh_size, {}, {}, false},
    // T127: Sprite3 distorter (GL render_distorter, jak2 scattergun heat haze)
    {"sprite_distort", dkgl_sprite_distort_vert_dksh, dkgl_sprite_distort_vert_dksh_size,
     dkgl_sprite_distort_frag_dksh, dkgl_sprite_distort_frag_dksh_size, {}, {}, false},
    // FIX 138 (AI-assisted): BlitDisplays' end-of-frame effects. simple_texture is
    // FullScreenTexDraw (the zoom-blur old/new composite and the color filter);
    // slow_time is SlowTimeEffect (the jak3 light-jak / gun slow-time overlay).
    // Both draw with GL_INT index attribs, so their call sites run inside
    // set_int_attrib_draws(true) like the TextureAnimator composite.
    {"simple_texture", dkgl_simple_texture_vert_dksh, dkgl_simple_texture_vert_dksh_size,
     dkgl_simple_texture_frag_dksh, dkgl_simple_texture_frag_dksh_size, {}, {}, false},
    {"slow_time", dkgl_slow_time_vert_dksh, dkgl_slow_time_vert_dksh_size,
     dkgl_slow_time_frag_dksh, dkgl_slow_time_frag_dksh_size, {}, {}, false},
    // Jak X (AI-assisted)
    {"tex_anim_jakx", dkgl_tex_anim_jakx_vert_dksh, dkgl_tex_anim_jakx_vert_dksh_size,
     dkgl_tex_anim_jakx_frag_dksh, dkgl_tex_anim_jakx_frag_dksh_size, {}, {}, false, true},
    {"sprite_distort_jakx", dkgl_sprite_distort_jakx_vert_dksh, dkgl_sprite_distort_jakx_vert_dksh_size,
     dkgl_sprite_distort_jakx_frag_dksh, dkgl_sprite_distort_jakx_frag_dksh_size, {}, {}, false, true},
    {"sprite_distort_instanced_jakx", dkgl_sprite_distort_instanced_jakx_vert_dksh, dkgl_sprite_distort_instanced_jakx_vert_dksh_size,
     dkgl_sprite_distort_instanced_jakx_frag_dksh, dkgl_sprite_distort_instanced_jakx_frag_dksh_size, {}, {}, false, true},
    {"car_texture_layer", dkgl_car_texture_layer_vert_dksh, dkgl_car_texture_layer_vert_dksh_size,
     dkgl_car_texture_layer_frag_dksh, dkgl_car_texture_layer_frag_dksh_size, {}, {}, false, true},
    {"motion_blur", dkgl_motion_blur_vert_dksh, dkgl_motion_blur_vert_dksh_size,
     dkgl_motion_blur_frag_dksh, dkgl_motion_blur_frag_dksh_size, {}, {}, false, true},
    {"plain_texture", dkgl_plain_texture_vert_dksh, dkgl_plain_texture_vert_dksh_size,
     dkgl_plain_texture_frag_dksh, dkgl_plain_texture_frag_dksh_size, {}, {}, false, true},
    {"movie_yuv", dkgl_movie_yuv_vert_dksh, dkgl_movie_yuv_vert_dksh_size,
     dkgl_movie_yuv_frag_dksh, dkgl_movie_yuv_frag_dksh_size, {}, {}, false, true},
};

// Vertex shaders whose y-scale differs per game: the jak2 build replaces the jak1 blob.
struct Jak2Vert {
  const char* name;
  const uint8_t* vert;
  uint32_t vert_size;
};
const Jak2Vert kJak2Verts[] = {
    {"ocean_common", dkgl_ocean_common_vert_jak2_dksh, dkgl_ocean_common_vert_jak2_dksh_size},
    {"generic", dkgl_generic_vert_jak2_dksh, dkgl_generic_vert_jak2_dksh_size},
    {"shadow", dkgl_shadow_vert_jak2_dksh, dkgl_shadow_vert_jak2_dksh_size},
    {"shadow2", dkgl_shadow2_vert_jak2_dksh, dkgl_shadow2_vert_jak2_dksh_size},
    {"direct_basic", dkgl_direct_basic_vert_jak2_dksh, dkgl_direct_basic_vert_jak2_dksh_size},
    {"direct_basic_textured", dkgl_direct_basic_textured_vert_jak2_dksh,
     dkgl_direct_basic_textured_vert_jak2_dksh_size},
    {"direct_basic_textured_fast", dkgl_direct_basic_textured_vert_jak2_dksh,
     dkgl_direct_basic_textured_vert_jak2_dksh_size},
    {"emerc", dkgl_emerc_vert_jak2_dksh, dkgl_emerc_vert_jak2_dksh_size},
    {"merc2", dkgl_merc2_vert_jak2_dksh, dkgl_merc2_vert_jak2_dksh_size},
    {"merc2_fast", dkgl_merc2_vert_jak2_dksh, dkgl_merc2_vert_jak2_dksh_size},
    {"glow_depth_copy", dkgl_glow_depth_copy_vert_jak2_dksh,
     dkgl_glow_depth_copy_vert_jak2_dksh_size},  // T126: SCISSOR_HEIGHT 416
    {"glow_draw", dkgl_glow_draw_vert_jak2_dksh, dkgl_glow_draw_vert_jak2_dksh_size},
    {"sprite_distort", dkgl_sprite_distort_vert_jak2_dksh,
     dkgl_sprite_distort_vert_jak2_dksh_size},  // T127
    {"tfrag3", dkgl_tfrag3_vert_jak2_dksh, dkgl_tfrag3_vert_jak2_dksh_size},  // §7.0 D
    {"etie", dkgl_etie_vert_jak2_dksh, dkgl_etie_vert_jak2_dksh_size},  // §7.0 E
    {"etie_base", dkgl_etie_base_vert_jak2_dksh, dkgl_etie_base_vert_jak2_dksh_size},  // §7.0 E
    {"sprite_distort_jakx", dkgl_sprite_distort_jakx_vert_jak2_dksh,
     dkgl_sprite_distort_jakx_vert_jak2_dksh_size},  // Jak X
    {"sprite_distort_instanced_jakx", dkgl_sprite_distort_instanced_jakx_vert_jak2_dksh,
     dkgl_sprite_distort_instanced_jakx_vert_jak2_dksh_size},  // Jak X
};

// T127: sprite_distort.frag also differs per game (SCISSOR_HEIGHT), so the frag blob is
// swapped the same way as the verts above.
const Jak2Vert kJak2Frags[] = {
    {"sprite_distort", dkgl_sprite_distort_frag_jak2_dksh, dkgl_sprite_distort_frag_jak2_dksh_size},
    {"sprite_distort_jakx", dkgl_sprite_distort_jakx_frag_jak2_dksh,
     dkgl_sprite_distort_jakx_frag_jak2_dksh_size},  // Jak X
    {"sprite_distort_instanced_jakx", dkgl_sprite_distort_instanced_jakx_frag_jak2_dksh,
     dkgl_sprite_distort_instanced_jakx_frag_jak2_dksh_size},  // Jak X
};

void use_jak2_verts() {
  for (const auto& j : kJak2Verts) {
    for (auto& p : s_programs) {
      if (strcmp(p.name, j.name) == 0) {
        p.vert = j.vert;
        p.vert_size = j.vert_size;
      }
    }
  }
  for (const auto& j : kJak2Frags) {
    for (auto& p : s_programs) {
      if (strcmp(p.name, j.name) == 0) {
        p.frag = j.vert;
        p.frag_size = j.vert_size;
      }
    }
  }
}

const ProgramShaders* find_program(const char* name) {
  for (const auto& p : s_programs) {
    if (p.ok && strcmp(p.name, name) == 0) {
      return &p;
    }
  }
  return nullptr;
}

// ---- segments ------------------------------------------------------------------------
// GPU state that the dkgl diff cache never emits: bound once per segment (natives may have
// changed it in between, and the cache is reset per bucket anyway).
bool s_blend_enabled = true;  // the enable bit in the color state bound last

void bind_blend_enable(DkCmdBuf cb, bool on) {
  DkColorState cs;
  dkColorStateDefaults(&cs);
  dkColorStateSetBlendEnable(&cs, 0, on);
  dkCmdBufBindColorState(cb, &cs);
  s_blend_enabled = on;
}

void emit_fixed_state(DkCmdBuf cb) {
  const DkGpuAddr data = dkMemBlockGetGpuAddr(dkdev::data_mem());
  dkCmdBufBindImageDescriptorSet(cb, data + dkdev::desc_off() + 0x100, kTexImages);
  if (const uint32_t inv = dktexgpu::desc_invalidate_flags()) {  // FIX 159
    dkCmdBufBarrier(cb, DkBarrier_None, inv);
  }
  dkCmdBufBindSamplerDescriptorSet(cb, data + dkdev::sampler_set_off(),
                                   dkdev::dkgl_sampler_slot(kSamplerCombos - 1) + 1);
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;  // GL default: culling off (the ocean never enables it)
  dkCmdBufBindRasterizerState(cb, &rs);
  // DkBlendState has no enable bit: dkgl encodes "blend off" as ONE/ZERO, so blending stays
  // enabled for target 0 here (dkgl_draw.cpp header note).
  // (Jak X: set_blend really turns it off for those draws.)
  bind_blend_enable(cb, true);
  DkColorWriteState cw;
  dkColorWriteStateDefaults(&cw);
  dkColorWriteStateSetMask(&cw, 0, s_color_mask);  // T113: keep the diff cache truthful
  dkCmdBufBindColorWriteState(cb, &cw);
  DkMultisampleState ms;
  dkMultisampleStateDefaults(&ms);
  dkCmdBufBindMultisampleState(cb, &ms);
}

void open_segment(bool frame_target) {
  s_seg_open = true;
  s_seg_frame = frame_target;
  emit_fixed_state(s_cb);
}

void close_segment() {
  if (!s_seg_open || s_cur_bucket < 0) {
    return;
  }
  if (scissor_used()) {  // never leave a split-screen box on for whoever draws next
    const DkScissor sc = {0, 0, kScissorUnclipped, kScissorUnclipped};
    dkCmdBufSetScissors(s_cb, 0, &sc, 1);
  }
  if (!s_blend_enabled) {  // whoever draws next expects it on, as it always was
    bind_blend_enable(s_cb, true);
  }
  Segment seg;
  seg.list = dkCmdBufFinishList(s_cb);
  seg.frame_target = s_seg_frame;
  s_lists[s_cur_bucket].segs.push_back(seg);
  s_seg_open = false;
}

// ---- the Switch emitter --------------------------------------------------------------
class SwitchEmitter final : public Emitter {
 public:
  void bind_shaders(u32, const char* name) override {
    if (!s_recording) {
      return;
    }
    const ProgramShaders* p = find_program(name);
    if (!p) {
      return;  // unknown programs are inert upstream; nothing to bind
    }
    DkShader const* sh[] = {&p->vsh, &p->fsh};
    dkCmdBufBindShaders(s_cb, DkStageFlag_GraphicsMask, sh, 2);
  }
  void set_depth(const DkDepthStencilState& st) override {
    if (s_recording) {
      dkCmdBufBindDepthStencilState(s_cb, &st);
    }
  }
  void set_blend(const DkBlendState& st) override {
    if (s_recording) {
      dkCmdBufBindBlendStates(s_cb, 0, &st, 1);
      const bool on = !dkeffect::g_fast_paths || !blend_is_copy(st);
      if (g_game_version == GameVersion::JakX && on != s_blend_enabled) {
        bind_blend_enable(s_cb, on);  // off = the GPU need not read the old pixels back
      }
    }
  }
  void set_viewport(const DkViewport& vp) override {
    if (s_recording) {
      dkCmdBufSetViewports(s_cb, 0, &vp, 1);
    }
  }
  void set_scissor(const DkScissor& sc) override {
    if (s_recording) {
      dkCmdBufSetScissors(s_cb, 0, &sc, 1);
    }
  }
  void set_vtx_format(const DkVtxAttribState* attribs, u32 n_attribs, const DkVtxBufferState* bufs,
                      const u64* buf_gpu, const u32* buf_bytes, u32 n_bufs) override {
    if (!s_recording) {
      return;
    }
    dkCmdBufBindVtxAttribState(s_cb, attribs, n_attribs);
    dkCmdBufBindVtxBufferState(s_cb, bufs, n_bufs);
    for (u32 b = 0; b < n_bufs; ++b) {
      dkCmdBufBindVtxBuffer(s_cb, b, buf_gpu[b], buf_bytes[b]);
    }
  }
  void bind_idx_buffer(u64 gpu, DkIdxFormat fmt) override {
    m_idx_fmt = fmt;
    if (s_recording) {
      dkCmdBufBindIdxBuffer(s_cb, fmt, gpu);
    }
  }
  void bind_ubo(DkStage stage, u32 slot, u64 gpu, u32 bytes) override {
    if (s_recording) {
      dkCmdBufBindUniformBuffer(s_cb, stage, slot, gpu, (bytes + 15u) & ~15u);
    }
  }
  void bind_tex(u32 binding, u32 dk_tex_id, u32 combo) override {
    if (!s_recording) {
      return;
    }
    const u32 image = dk_tex_id ? dktexgpu::slot_of(dk_tex_id) : 0;
    const DkResHandle h = dkMakeTextureHandle(image, dkdev::dkgl_sampler_slot(combo));
    dkCmdBufBindTexture(s_cb, DkStage_Fragment, binding, h);
    // T126: glow_draw.vert samples tex_T1 (the probe result) in the VERTEX shader
    dkCmdBufBindTexture(s_cb, DkStage_Vertex, binding, h);
  }
  void set_blend_color(const float rgba[4]) override {
    if (s_recording) {
      dkCmdBufSetBlendConst(s_cb, rgba[0], rgba[1], rgba[2], rgba[3]);
    }
  }
  void set_stencil(u8 write_mask, u8 ref, u8 func_mask) override {
    if (s_recording) {
      dkCmdBufSetStencil(s_cb, DkFace_FrontAndBack, write_mask, ref, func_mask);
    }
  }
  void set_color_mask(u32 mask) override {
    s_color_mask = mask & DkColorMask_RGBA;
    if (s_recording) {
      DkColorWriteState cw;
      dkColorWriteStateDefaults(&cw);
      dkColorWriteStateSetMask(&cw, 0, s_color_mask);
      dkCmdBufBindColorWriteState(s_cb, &cw);
    }
  }
  void blit_frame_to_tex(u32 dk_tex_id, const DkImageRect& src, const DkImageRect& dst,
                         bool linear) override {
    if (!s_recording || s_cur_bucket < 0) {
      return;
    }
    // end the list, queue the blit, continue on the same target (the 2D engine does not
    // touch the 3D render-target binding)
    const bool frame = s_seg_frame;
    close_segment();
    Segment seg;
    seg.blit = true;
    seg.blit_dst_tex = dk_tex_id;
    seg.blit_src = src;
    seg.blit_dst = dst;
    seg.blit_linear = linear;
    // §7.0 C (jak2 BUCKET_3) + the jak3 menu backdrop (BLIT_START, registered in
    // init_jak3): the copy is captured before the current frame is drawn, so it
    // must replay from LAST frame's presented image -- without blit_prev it
    // copies the not-yet-drawn current frame target and the backdrop shows the
    // sepia tint only (the "yellow menu background" on jak3 HW, NRO 9e7a86a2).
    const bool jak2_menu_capture =
        (s_bucket_ids == s_jak2_ids &&
         s_bucket_ids[s_cur_bucket] == (int)jak2::BucketId::BUCKET_3);
    seg.blit_prev =
        jak2_menu_capture ||
        (s_bucket_ids == s_jak3_ids &&
         s_bucket_ids[s_cur_bucket] == (int)jak3::BucketId::BLIT_START) ||
        (s_bucket_ids == s_jakx_ids &&
         s_bucket_ids[s_cur_bucket] == (int)jakx::BucketId::BLIT);
    if (seg.blit_prev) {  // FIX 148: jak3's BLIT_START capture is its menu entry too
      // FIX 135: this is the fx-copy-buf menu-entry capture; the same frame's sky bucket
      // must run full-res (see the s_sky_menu_entry comment near the top).
      s_sky_menu_entry = true;
    }
    s_lists[s_cur_bucket].segs.push_back(seg);
    open_segment(frame);
  }
  // §7.2 half-res sky (AI-assisted): blit_tex_to_frame -- same shape as blit_frame_to_tex,
  // but the blit runs image -> frame colour target at record time (the sky composite).
  void blit_tex_to_frame(u32 dk_tex_id, const DkImageRect& src, const DkImageRect& dst,
                         bool linear) override {
    if (!s_recording || s_cur_bucket < 0) {
      return;
    }
    const bool frame = s_seg_frame;
    close_segment();
    Segment seg;
    seg.blit = true;
    seg.blit_to_frame = true;
    seg.blit_dst_tex = dk_tex_id;  // the SOURCE image in this direction
    seg.blit_src = src;
    seg.blit_dst = dst;
    seg.blit_linear = linear;
    s_lists[s_cur_bucket].segs.push_back(seg);
    open_segment(frame);
  }
  // FIX 136 (AI-assisted, J13 jak3 visuals): FBO -> FBO -- both images are dkgl offscreen
  // targets, replayed as image -> image blits at record time. Same queue shape as the
  // other blit directions.
  void blit_tex_to_tex(u32 src_dk_tex_id, u32 dst_dk_tex_id, const DkImageRect& src,
                       const DkImageRect& dst, bool linear) override {
    if (!s_recording || s_cur_bucket < 0) {
      return;
    }
    const bool frame = s_seg_frame;
    close_segment();
    Segment seg;
    seg.blit = true;
    seg.blit_src_tex = src_dk_tex_id;
    seg.blit_dst_tex = dst_dk_tex_id;
    seg.blit_src = src;
    seg.blit_dst = dst;
    seg.blit_linear = linear;
    s_lists[s_cur_bucket].segs.push_back(seg);
    open_segment(frame);
  }
  // T129a (AI-assisted): glGenerateMipmap on a dkgl render target. Same shape as
  // blit_frame_to_tex: end the list, queue a blit segment (record_bucket replays it as
  // level -> level blits inside the image), continue on the same target.
  void generate_mips(u32 dk_tex_id, u32 levels, u32 w, u32 h) override {
    if (!s_recording || s_cur_bucket < 0 || levels <= 1 || w == 0 || h == 0) {
      return;
    }
    const bool frame = s_seg_frame;
    close_segment();
    Segment seg;
    seg.blit = true;
    seg.blit_mips = levels;
    seg.blit_dst_tex = dk_tex_id;
    seg.blit_src = DkImageRect{0, 0, 0, w, h, 1};  // level-0 rect; the replay halves it
    seg.blit_linear = true;                        // ~ GL's box filter
    s_lists[s_cur_bucket].segs.push_back(seg);
    open_segment(frame);
  }
  void set_primitive_restart(bool enable, u32 index) override {
    if (s_recording) {
      dkCmdBufSetPrimitiveRestart(s_cb, enable, index);
    }
  }
  void bind_frame_target() override {
    if (!s_recording) {
      return;
    }
    // the frame's colour+depth views are only known in the world recorder: end this list,
    // the caller re-binds the frame target before calling the next one
    close_segment();
    open_segment(true);
    m_offscreen = false;
    m_offscreen_depth = false;
  }
  void bind_offscreen_target(u32 dk_tex_id, u32 level, u32 depth_dk_tex_id) override {
    if (!s_recording) {
      return;
    }
    const DkImage* img = (const DkImage*)dktexgpu::image_of(dk_tex_id);
    if (!img) {
      return;
    }
    DkImageView view;
    dkImageViewDefaults(&view, img);
    view.mipLevelOffset = (uint8_t)level;
    view.mipLevelCount = 1;
    // T126: GlowRenderer's first downsample FBO has a Z24S8 renderbuffer
    const DkImage* dimg =
        depth_dk_tex_id ? (const DkImage*)dktexgpu::image_of(depth_dk_tex_id) : nullptr;
    DkImageView dview;
    if (dimg) {
      dkImageViewDefaults(&dview, dimg);
    }
    m_offscreen_depth = dimg != nullptr;
    dkCmdBufBindRenderTarget(s_cb, &view, dimg ? &dview : nullptr);
    DkScissor sc = {0, 0, 4096, 4096};  // the target clips; GL has no scissor here
    dkCmdBufSetScissors(s_cb, 0, &sc, 1);
    m_offscreen = true;
  }
  void clear(bool color, bool depth, bool stencil, u8 stencil_mask, u8 stencil_value,
             const float rgba[4]) override {
    if (!s_recording) {
      return;
    }
    if (!m_offscreen) {
      // Colour/depth clears of the frame target would wipe the native passes drawn before
      // them: never emitted (as before).
      if (color || depth) {
        if (!m_logged_frame_clear) {
          switch_run_logf("[dkgl] glClear on the frame target ignored (color=%d depth=%d)",
                          (int)color, (int)depth);
          m_logged_frame_clear = true;
        }
      }
      // §7.2 phase 2: a STENCIL-ONLY clear is safe mid-frame -- the native passes never
      // write stencil, and clearDepth=false leaves the world's depth buffer alone (Shadow2
      // resets the stencil buffer between its two instances). Full-target scissors: the
      // clear must not be clipped by whatever box the previous segment left bound.
      if (stencil && stencil_mask) {
        DkScissor sc = {0, 0, (uint32_t)s_fb_w, (uint32_t)s_fb_h};
        dkCmdBufSetScissors(s_cb, 0, &sc, 1);
        dkCmdBufClearDepthStencil(s_cb, false, 0.0f, stencil_mask, stencil_value);
      }
      return;
    }
    // The ocean's offscreen targets are colour-only; T126: the glow grid FBO has depth.
    if (color) {
      dkCmdBufClearColorFloat(s_cb, 0, DkColorMask_RGBA, rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    if (m_offscreen_depth && (depth || (stencil && stencil_mask))) {
      dkCmdBufClearDepthStencil(s_cb, depth, 1.0f, stencil ? stencil_mask : 0, stencil_value);
    }
  }
  void barrier_before_sample() override {
    if (s_recording) {
      dkCmdBufBarrier(s_cb, DkBarrier_Fragments,
                      DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    }
  }
  bool ring_alloc(u32 bytes, u32 align, void** cpu, u64* gpu) override {
    return ring_take(s_data[s_slot], bytes, align, cpu, gpu);
  }
  bool persistent_alloc(u32 bytes, u32 align, void** cpu, u64* gpu) override {
    return ring_take(s_persist, bytes, align, cpu, gpu);
  }
  bool ubo_alloc(u32 bytes, void** cpu, u64* gpu) override {
    return ring_take(s_ubo[s_slot], bytes, DK_UNIFORM_BUF_ALIGNMENT, cpu, gpu);
  }
  u32 ubo_ring_slot() const override { return s_ubo_gen; }  // Row I: slice-reuse validity
  void draw_arrays(DkPrimitive prim, u32 first, u32 count) override {
    if (s_recording) {
      if (s_cur_bucket >= 0) {  // §7.0 E census
        s_census_draws[s_cur_bucket]++;
        s_census_idx[s_cur_bucket] += count;
        if (count > s_census_idx_max[s_cur_bucket]) {
          s_census_idx_max[s_cur_bucket] = count;
        }
      }
      dkCmdBufDraw(s_cb, prim, count, 1, first, 0);
    }
  }
  void draw_elements(DkPrimitive prim, u32 count, u32 index_offset_bytes) override {
    if (s_recording) {
      if (s_cur_bucket >= 0) {  // §7.0 E census
        s_census_draws[s_cur_bucket]++;
        s_census_idx[s_cur_bucket] += count;
        if (count > s_census_idx_max[s_cur_bucket]) {
          s_census_idx_max[s_cur_bucket] = count;
        }
      }
      const u32 isz = m_idx_fmt == DkIdxFormat_Uint16 ? 2 : 4;
      dkCmdBufDrawIndexed(s_cb, prim, count, 1, index_offset_bytes / isz, 0, 0);
    }
  }

  void bucket_start() {
    m_offscreen = false;
    m_offscreen_depth = false;
  }
  void frame_target_bound() { m_offscreen = false; }

 private:
  DkIdxFormat m_idx_fmt = DkIdxFormat_Uint32;
  bool m_offscreen = false;
  bool m_offscreen_depth = false;  // T126: the bound offscreen target has a depth view
  bool m_logged_frame_clear = false;
};

SwitchEmitter s_emitter;

// ---- GL renderers + shared state ---------------------------------------------------------
std::unique_ptr<SharedRenderState> s_srs;
std::unique_ptr<OceanMidAndFar> s_mid_far;
std::unique_ptr<OceanNear> s_near;
std::shared_ptr<Generic2> s_generic2;                                // T111
std::unique_ptr<Generic2BucketRenderer> s_generic_buckets[kMaxBuckets];  // by list index
std::unique_ptr<ShadowRenderer> s_shadow;  // T113
std::unique_ptr<Shadow2> s_shadow2_a;      // §7.2 phase 2: jak2 bucket 195 ("shadow")
std::unique_ptr<Shadow2> s_shadow2_b;      // §7.2 phase 2: jak2 bucket 314 ("shadow2")
std::unique_ptr<Shadow2> s_shadow2_c;      // J2: jak3 "shadow3" (GL registers Shadow2 x3)
std::unique_ptr<DepthCue> s_depth_cue;     // T112
std::shared_ptr<Merc2> s_merc2;            // TODO #5 / #19 (see kJak1Buckets)
bool s_merc_native = false;                // #19: gk_dkgl_nativemerc.txt -> MercDk draws
std::unique_ptr<EyeRenderer> s_eyes;       // #19: GL eyes, bucket 54 (jak2: via Merc2)
std::unique_ptr<Merc2BucketRenderer> s_merc_buckets[kMaxBuckets];  // by list index
std::unique_ptr<DirectRenderer> s_sky_draw;       // §7.2 phase 1: jak2 bucket 5
std::unique_ptr<DirectRenderer> s_screen_filter;  // §7.2 phase 1: jak2 bucket 321
// §7.2 phase 2: jak2 menu/HUD late buckets (GL tail: progress 320, debug2 324,
// debug-no-zbuf2 325, debug3 326). J2: jak3 reuses s_progress (BUCKET582) and the
// debug trio members ("debug" / "debug-no-zbuf2" / "debug-menu") -- one game per
// process, so the storage is shared, only the instances differ.
std::unique_ptr<ProgressRenderer> s_progress;     // loading bars + pause-menu minimap
std::unique_ptr<DirectRenderer> s_debug2;         // menus + HUD text
std::unique_ptr<TextureUploadHandler> s_debug_no_zbuf1;  // 318: Dolby logo + black box
std::unique_ptr<DirectRenderer> s_debug_no_zbuf2;
std::unique_ptr<DirectRenderer> s_debug3;
std::unique_ptr<DirectRenderer> s_progress_hack;  // J2: jak3 bucket 7 "progress-hack"
std::unique_ptr<ProgressRenderer> s_hud_progress_a;  // J2: jak3 "hud-draw-hud-alpha"
std::unique_ptr<ProgressRenderer> s_hud_progress_b;  // J2: jak3 "hud-draw-pris2"
std::unique_ptr<Warp> s_warp;  // T128: jak2 gmerc-warp 317
std::unique_ptr<BlitDisplays> s_blit;  // §7.0 C: jak2 bucket 3 (menu backdrop = last frame)
// §7.0 D: jak2 tfrag-w-l{0..5}-water; J2: jak3 tfrag-l{0..9}-water (TFRAG_Ln_WATER).
// Jak X: 6 levels per viewport (like GL, each viewport has its own renderers).
constexpr int kLevelSlots = std::max(10, dkjakx::kViewports * dkjakx::kLevels);
std::unique_ptr<TFragment> s_water_tfrags[kLevelSlots];

// §7.0 E (AI-assisted): jak2 tie categories. The master Tie3 runs on the TIE_L{n}_TFRAG
// bucket (setup only -- the native TieDk draws NORMAL + wind there), and the four
// Tie3AnotherCategory buckets (TIE_T/ETIE_T alpha, TIE_W/ETIE_W water) draw through
// render_from_another, exactly like GL init_bucket_renderers_jak2 -- except the master
// itself draws nothing.
class Tie3SetupOnly final : public Tie3 {
 public:
  using Tie3::Tie3;
  void render(DmaFollower& dma, SharedRenderState* render_state,
              ScopedProfilerNode& prof) override {
    render_setup_only(dma, render_state, prof);
  }
};
// §7.0 E: jak2 masters tie-l{0..5}; J2: jak3 tie-l{0..9}. Only one game is active per
// process, so jak2 leaves slots 6-9 null and jak3 uses them all.
std::unique_ptr<Tie3> s_tie_masters[kLevelSlots];
// §7.0 E: jak2 4 cats x 6 levels; J2: jak3 5 cats (NORMAL_ENVMAP gets its own
// ETIE_Ln_TFRAG bucket) x 10 levels.
std::unique_ptr<Tie3AnotherCategory> s_tie_cats[5][kLevelSlots];


// #19 (AI-assisted): jak1 eye.gc puts each level's NPC eyes in that level's pris-tex bucket
// (48 / 51), right after the page holding their iris/pupil/lid; only common characters (Jak,
// Daxter) use bucket 54. GL's TextureUploadHandler spots that eye DMA (qwc 8) and runs
// EyeRenderer::handle_eye_dma2 there. The upload replay (SpriteDk walk_tex_bucket) already
// did this bucket's uploads, so this is TextureUploadHandler::render minus the uploads.
class PrisTexEyes : public BucketRenderer {
 public:
  PrisTexEyes(const std::string& name, int my_id) : BucketRenderer(name, my_id) {}
  void render(DmaFollower& dma, SharedRenderState* render_state,
              ScopedProfilerNode& prof) override {
    for (int guard = 0; guard < 100000 && !dma.ended() &&
                        dma.current_tag_offset() != render_state->next_bucket;
         guard++) {
      auto dma_tag = dma.current_tag();
      if (dma_tag.qwc == (128 / 16)) {
        render_state->eye_renderer->handle_eye_dma2(dma, render_state, prof);
      }
      auto data = dma.read_and_advance();
      if (data.size_bytes == 0 && data.vif0() == 0 && data.vif1() == 0) {
        continue;
      }
      if (dma_tag.kind == DmaTag::Kind::CALL) {
        dma.read_and_advance();  // call
        dma.read_and_advance();  // cnt
        dma.read_and_advance();  // ret
      }
    }
  }
  void draw_debug_window() override {}
};
std::unique_ptr<PrisTexEyes> s_pris_tex_eyes[2];  // buckets 48, 51
std::vector<std::unique_ptr<PrisTexEyes>> s_jak2_tex_eyes;  // jak2 eye-capable tex buckets
std::vector<std::unique_ptr<PrisTexEyes>> s_jak3_tex_eyes;  // J2: jak3 eye-capable tex buckets
// Merc2 reads m_anim_slot_array->at(slot) for animated textures (jak2+ only; jak1 never uses
// them). Zeros = "no texture", sized past jak1's slot count so at() never throws.
const std::vector<GLuint> s_no_anim_slots(256, 0);
// jak2 (AI-assisted, stopgap until the TextureAnimator phase): the clut-blender slots
// (Jak's face/hair/eyebrow/eyelid/finger) hold the blender's default output -- index data
// through the first ("-norm"/"-start") palette, exactly ClutBlender's constructor run.
// No Dark Jak morph yet, but the head draws instead of sampling texture 0.
std::vector<GLuint> s_jak2_anim_slots(256, 0);
// J2 (AI-assisted): jak3 Merc2 animated-texture slots. Zeros for now (the pre-T125
// jak2 stopgap); the clut-blender fill (§7.0 F pattern, jak3 groups) is a J3 follow-up.
std::vector<GLuint> s_jak3_anim_slots(256, 0);
const tfrag3::Level* s_common_level = nullptr;

const tfrag3::IndexTexture* find_itex(const std::string& name, const char* dgo) {
  for (const auto& t : s_common_level->index_textures) {
    if (t.name == name &&
        (!dgo || std::find(t.level_names.begin(), t.level_names.end(), dgo) !=
                     t.level_names.end())) {
      return &t;
    }
  }
  return nullptr;
}

// TextureAnimatorDefs.cpp setup_texture_anims_jak2/jak3: the clut-blender groups, first
// palette. J4 (AI-assisted): shared body -- a slot's static default is the dest texture's
// indices coloured by its group's FIRST palette (GL: whichever group ran last that frame;
// here the first fill wins).
struct ClutSlotGroup {
  const char* suffix;
  const char* dgo;
  std::vector<const char*> names;
};
int fill_clut_slots(const ClutSlotGroup* groups,
                    size_t group_count,
                    const std::vector<std::string>& slot_names,
                    std::vector<GLuint>& slots) {
  if (!s_common_level) {
    return 0;
  }
  int filled = 0;
  std::vector<u32> rgba;
  for (size_t gi = 0; gi < group_count; gi++) {
    const ClutSlotGroup& g = groups[gi];
    for (const char* name : g.names) {
      const auto it = std::find(slot_names.begin(), slot_names.end(), name);
      const size_t slot = (size_t)(it - slot_names.begin());
      if (it == slot_names.end() || slots[slot] != 0) {
        continue;  // first group wins (GL: whichever group ran last that frame)
      }
      const auto* dest = find_itex(name, g.dgo);
      const auto* clut = find_itex(std::string(name) + g.suffix, g.dgo);
      if (!dest || !clut || dest->index_data.size() < (size_t)dest->w * dest->h) {
        continue;
      }
      rgba.resize((size_t)dest->w * dest->h);
      for (size_t i = 0; i < rgba.size(); i++) {
        memcpy(&rgba[i], clut->color_table[dest->index_data[i]].data(), 4);
      }
      const u32 id = dktexgpu::upload_rgba8_mipped(dest->w, dest->h, rgba.data());
      if (id != 0) {
        slots[slot] = id;
        filled++;
      }
    }
  }
  return filled;
}
int fill_jak2_clut_slots() {
  const ClutSlotGroup groups[] = {
      {"-norm", nullptr, {"jakbsmall-eyebrow", "jakbsmall-face", "jakbsmall-finger",
                          "jakbsmall-hair"}},
      {"-start", "LDJAKBRN.DGO", {"jak-orig-arm-formorph", "jak-orig-eyebrow-formorph",
                                  "jak-orig-finger-formorph"}},
      {"-norm", "LDJAKBRN.DGO", {"jakb-facelft", "jakb-facert", "jakb-hairtrans"}},
      {"-norm", "ORACLE.DGO", {"jakb-eyebrow", "jakb-eyelid", "jakb-facelft", "jakb-facert",
                               "jakb-hairtrans"}},
      {"-norm", "NEB.DGO", {"jakb-eyebrow", "jakb-eyelid", "jakb-facelft", "jakb-facert",
                            "jakb-hairtrans"}},
  };
  return fill_clut_slots(groups, sizeof(groups) / sizeof(groups[0]),
                         jak2_animated_texture_slots(), s_jak2_anim_slots);
}
// J4 (AI-assisted, jak3 bringup): the jak3 clut-blender groups (TextureAnimatorDefs.cpp
// setup_texture_anims_jak3 -- the J2/J3 leftover folded into the J4 wiring): dark-jak's
// body textures + the MHCTYCST high-res head, both groups' first palette is "-norm".
// Without these the dark-jak clut blenders sample slot 0 (jak2's pre-T125 stopgap).
int fill_jak3_clut_slots() {
  const ClutSlotGroup groups[] = {
      {"-norm", nullptr,
       {"jakc-arm", "jakc-eyebrow", "jakc-face", "jakc-finger", "jakc-hair"}},
      {"-norm", "MHCTYCST.DGO",
       {"jakchires-arm", "jakchires-eye", "jakchires-eyebrow", "jakchires-eyelid",
        "jakchires-facelft", "jakchires-facert", "jakchires-hair"}},
  };
  return fill_clut_slots(groups, sizeof(groups) / sizeof(groups[0]),
                         jak3_animated_texture_slots(), s_jak3_anim_slots);
}
std::unique_ptr<FullScreenDraw> s_blackout;  // pmode_alp fade (OpenGLRenderer m_blackout_renderer)
// T125 (AI-assisted): the UNCHANGED GL TextureAnimator, run through dkgl like Merc2/Shadow2
// (AI_ROLES.md wrapper rule). Dispatched from the SpriteDk tex-bucket walk (PC_PORT imm-12);
// its FBO draws record into the kTexAnimList segments at capture time.
std::unique_ptr<TextureAnimator> s_tex_anim;
bool s_tex_anim_frame = false;   // a dispatch opened the list in this capture
u64 s_tex_anim_dispatches = 0;   // log only
GLuint s_tex_anim_dummy = 0;     // the animator's "no output" id (all slots at construction)
// Jak X (AI-assisted): every GL renderer of the jak x set, by no particular order.
std::vector<std::unique_ptr<BucketRenderer>> s_jakx_renderers;
std::vector<GLuint> s_jakx_no_anim_slots(256, 0);  // only with gk_dkgl_notexanim.txt
// GL hands Merc2/TFragment the animator's public slots; here they also hold the static
// clut defaults, so copy every real animator output over them after each dispatch.
void merge_tex_anim_slots() {
  if (g_game_version == GameVersion::JakX) {
    return;  // jak x renderers read the animator's slots directly, as in GL
  }
  const auto& pub = *s_tex_anim->slots();
  // J4 (jak3): the gen-2 games each have their own slot vector (their slot name lists
  // differ -- Merc2's anim_slot_array is the active game's).
  auto& dst = g_game_version == GameVersion::Jak3 ? s_jak3_anim_slots : s_jak2_anim_slots;
  for (size_t i = 0; i < pub.size() && i < dst.size(); i++) {
    if (pub[i] != s_tex_anim_dummy) {
      dst[i] = pub[i];
    }
  }
}
// T126 (AI-assisted): the UNCHANGED GL GlowRenderer. Its probe depth texture is the frame
// depth image itself (dktexgpu alias, see dkgl_state.h set_frame_depth_tex).
std::unique_ptr<GlowRenderer> s_glow;
bool s_glow_frame = false;       // glow_begin opened the list in this capture
u32 s_frame_depth_alias = 0;     // dktexgpu id aliasing dkdev::frame_depth_image()
u64 s_glow_sprites = 0, s_glow_bad = 0;  // log only
bool s_side_list_call = false;   // record_bucket called from record_tex_anim / record_glow

// ---- T127 (AI-assisted): Sprite3 distorter (jak2 scattergun heat haze) ----------------
// GL Sprite3::render_distorter's NON-INSTANCED path (distort_dma + distort_setup +
// distort_draw), with its ASSERTs turned into soft checks like glow_dma above. The walk
// fills the frame data from the bucket 313 distort section; the draw snapshots the frame
// into an FBO texture (blit_framebuffer, the DepthCue T112 path) and draws the refraction
// strips over it through the sprite_distort program. Runs at capture time from the SpriteDk
// walk; the segment plays from record_distort() right BEFORE the native sprite bucket --
// GL render_jak2 draws the distorter first, sprites on top, glow last.
namespace {
// layout mirrors the Sprite3.h nested structs (the static_asserts pin the same sizes)
struct DistortSetup {
  GifTag gif_tag;
  GsZbuf zbuf;
  u64 zbuf_addr;
  GsTex0 tex0;
  u64 tex0_addr;
  GsTex1 tex1;
  u64 tex1_addr;
  u64 miptbp;
  u64 miptbp_addr;
  u64 clamp;
  u64 clamp_addr;
  GsAlpha alpha;
  u64 alpha_addr;
};
static_assert(sizeof(DistortSetup) == (7 * 16));

struct DistortSineTables {
  math::Vector4f entry[128];
  math::Vector<u32, 4> ientry[9];
  GifTag gs_gif_tag;
  math::Vector<u32, 4> color;
};
static_assert(sizeof(DistortSineTables) == (0x8b * 16));

struct DistortFrameData {
  math::Vector3f xyz;   // position
  float num_255;        // always 255.0
  math::Vector2f st;    // texture coords
  float num_1;          // always 1.0
  u32 flag;             // 'resolution' of the sprite
  math::Vector4f rgba;  // ? (doesn't seem to be color)
};
static_assert(sizeof(DistortFrameData) == (16 * 3));

struct DistortVertex {
  math::Vector3f xyz;
  math::Vector2f st;
};

constexpr int kMaxDistortSprites = 256 * 12;  // SPRITE_RENDERER_MAX_DISTORT_SPRITES

DistortSetup s_distort_setup;
DistortSineTables s_distort_tables;
std::vector<DistortFrameData> s_distort_frame_data;
std::vector<DistortVertex> s_distort_verts;
std::vector<u32> s_distort_idx;
int s_distort_sprites = 0;
bool s_distort_frame = false;  // distort_begin opened the list in this capture
bool s_distort_armed = false;  // segment open: distort_dma may draw
bool s_distort_on = true;      // A/B flag gk_dkgl_nodistort.txt
u64 s_distort_draws = 0, s_distort_bad = 0;
// FIX 138 (AI-assisted): the BlitDisplays end-of-frame effects (do_copy_back family).
// s_copyback_on = gk_dkgl_copyback.txt on the SD (checked once, first capture); without it
// the pendings are never consumed -- the exact pre-FIX-138 behavior, and the one-shot
// probe logs (g_dkgl_copyprobe, set from BlitDisplays.cpp) still report what the game
// issues. Counters: frames each effect actually replayed.
bool s_copyback_on = false;
u64 s_copyback_frames = 0, s_zoomblur_frames = 0, s_slowtime_frames = 0, s_colorfilt_frames = 0;
// dkgl::g_dkgl_copyprobe is declared in BlitDisplays.h (the anonymous-namespace region
// here cannot extern-declare it -- the first build attempt proved that the hard way).
// GL objects (created on first use)
u32 s_distort_fbo = 0, s_distort_tex = 0, s_distort_vao = 0, s_distort_vbo = 0, s_distort_ibo = 0;
int s_distort_fbo_w = 0, s_distort_fbo_h = 0;

bool looks_like_distort_frame_data(const DmaFollower& dma) {
  return dma.current_tag().kind == DmaTag::Kind::CNT &&
         dma.current_tag_vifcode0().kind == VifCode::Kind::NOP &&
         dma.current_tag_vifcode1().kind == VifCode::Kind::UNPACK_V4_32;
}

// one-time GL objects: VAO (loc 0 vec3 + loc 1 vec2, interleaved), FBO + its color texture
void distort_make_objects() {
  gen_vertex_arrays(1, &s_distort_vao);
  gen_buffers(1, &s_distort_vbo);
  gen_buffers(1, &s_distort_ibo);
  gen_framebuffers(1, &s_distort_fbo);
  gen_textures(1, &s_distort_tex);
  bind_framebuffer(s_distort_fbo);
  framebuffer_texture_2d(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, s_distort_tex, 0);
  bind_framebuffer(0);
  bind_vertex_array(s_distort_vao);
  bind_buffer(gl::ARRAY_BUFFER, s_distort_vbo);
  enable_vertex_attrib_array(0);
  vertex_attrib_pointer(0, 3, gl::FLOAT, false, sizeof(DistortVertex), (void*)0);
  enable_vertex_attrib_array(1);
  vertex_attrib_pointer(1, 2, gl::FLOAT, false, sizeof(DistortVertex), (void*)12);
}
}  // namespace

std::atomic<float> s_pmode_alp{1.f};         // GOAL set_pmode_alp, written on the EE thread
BucketRenderer* s_renderers[kMaxBuckets] = {};
// §7.0 I (AI-assisted): CPU ms each dkgl bucket's GL renderer spent in capture_until.
double s_cap_cpu_ms[kMaxBuckets] = {};
u64 s_dma_mismatch = 0;
u64 s_dma_bad = 0;  // FIX 146: buckets skipped because their chain would trip a DmaFollower ASSERT
u64 s_blackout_frames = 0;  // FIX 148 probe: frames run_blackout drew its fade quad
u64 s_last_log_capture = 0;
u64 s_eye_draws = 0, s_interleaved_frames = 0;
// capture_begin/until/end state (#16/#19)
bool s_cap_open = false;
std::unique_ptr<MovieRenderer> s_movie;            // jak x only, made in init_jakx
std::unique_ptr<DirectRenderer> s_movie_captions;  // GL "movie-caption"
bool s_movie_capture = false;                      // capture_begin: no bucket table to read
const void* s_cap_chain = nullptr;
u32 s_cap_base = 0;
int s_cap_next = 0;
u64 s_cap_overflows_before = 0;

// TODO #5: Loader buffer ids (lev->merc_vertices / merc_indices) are dkpool chunk ids
bool loader_buffer(u32 name, BufferObj* out) {
  const dkpool::PoolBuffer* pb = dk_loader_buffer_find(name);
  if (!pb || !pb->ok()) {
    return false;
  }
  out->cpu = pb->cpu;
  out->gpu = pb->gpu;
  out->bytes = pb->capacity;
  out->valid = true;
  return true;
}

bool flag(const char* name) {
  char path[96];
  snprintf(path, sizeof(path), "sdmc:/switch/%s/%s", game_version_names[g_game_version], name);
  return access(path, F_OK) == 0;
}

// ---- §7.2 half-res sky (AI-assisted) ---------------------------------------------------------
// The jak2 sky-draw bucket (DirectRenderer, GL bucket 5) is the top GPU item at ~3 ms/frame:
// ~25 alpha-blended full-screen layers filling the whole 1280x720 frame target, every frame,
// even with the in-game low-res cloud setting (that only lowers texture detail, not fill).
// This renders the bucket into a half-res colour-only FBO instead (distort T127 object
// pattern): downscale-blit the frame into it first (so the sky blends over the SAME content
// as GL -- bucket 3's backdrop copy / the clear colour), bind it + a half viewport, run the
// captured draws (direct.vert maps GOAL window coords to NDC, so the same vertices fill the
// half-res target exactly), then blit the result back over the frame with a linear filter.
// ~4x less fill on the 3D engine for ~0.6 ms of 2D-engine blits.
// Semantics notes:
// - the sky writes depth at the far plane (DirectRenderer.cpp sky-draw fast path); the
//   half-res target has NO depth attachment, so those writes are dropped. Unobservable in
//   practice: the frame depth is still at its clear value 0.0 (P5, GEQUAL) when the sky
//   draws, and "every later z-tested draw still passes" against the far plane (the original
//   fast-path argument) holds a fortiori against the clear value.
// - orientation: no FlipY on the composite blit -- the sky image receives the frame content
//   through blit_frame_to (unflipped) and 3D draws with the same GL-style origin as the frame
//   target, so copying back with aligned origins preserves orientation (P4 only bites when
//   one side is a swapchain image, as in present_frame).
// - A/B kill switch: sdmc:/switch/jak2/gk_dkgl_fullsky.txt restores the full-res path.
u32 s_sky_fbo = 0, s_sky_tex = 0;   // GL objects, created on first use (distort pattern)
int s_sky_w = 0, s_sky_h = 0;       // current half-res target size
int s_sky_fullres = -1;             // gk_dkgl_fullsky.txt: 1 = keep the full-res path
u64 s_sky_halfres_frames = 0, s_sky_halfres_fail = 0, s_sky_halfres_nodraw = 0;
u64 s_sky_menu_frames = 0;         // FIX 134: sky-bucket frames kept full-res (menu backdrop)
constexpr u64 kSkyMenuDrawMax = 8;  // menu mode = 3 backdrop quads; in-game sky = 20+
u64 s_sky_prev_draws = ~0ull;      // last SKY_DRAW bucket draw count (menu detector)
// FIX 149 (AI-assisted): draws the DirectRenderer sky fold merged away (one per folded
// draw). The menu detector adds them back so it still sees the pre-fold count: jak3's
// in-game sky averages ~9 draws before the fold, the fold would push it under
// kSkyMenuDrawMax and silently send every frame down the full-res path.
u64 s_sky_fold_draws = 0;

void sky_make_objects() {
  gen_framebuffers(1, &s_sky_fbo);
  gen_textures(1, &s_sky_tex);
  bind_framebuffer(s_sky_fbo);
  framebuffer_texture_2d(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, s_sky_tex, 0);
  bind_framebuffer(0);
}

bool sky_halfres_wants(int bucket) {
  // FIX 148 (AI-assisted): jak3 too. Its SKY bucket is the same DirectRenderer and was the
  // top GPU item on HW (b5 4.5-6.2 ms/frame vs jak2's ~3 ms), drawn after BLIT_START (3)
  // like jak2's BUCKET_3, so the menu-entry exemption (s_sky_menu_entry) carries over.
  const bool jak2_sky =
      g_game_version == GameVersion::Jak2 && bucket == (int)jak2::BucketId::SKY_DRAW;
  const bool jak3_sky = g_game_version == GameVersion::Jak3 && bucket == (int)jak3::BucketId::SKY;
  // Jak X (AI-assisted): same renderer and same place. Not in split screen: its sky sets a viewport
  // in frame pixels for each player.
  const bool jakx_sky = g_game_version == GameVersion::JakX &&
                        bucket == (int)jakx::BucketId::SKY && s_srs->num_viewports <= 1;
  if (!jak2_sky && !jak3_sky && !jakx_sky) {
    return false;
  }
  if (s_sky_fullres < 0) {
    s_sky_fullres = flag("gk_dkgl_fullsky.txt") ? 1 : 0;
    if (!s_sky_fullres) {
      switch_run_logf("[dkgl] sky half-res on (gk_dkgl_fullsky.txt to disable)");
    }
  }
  return s_sky_fullres == 0;
}

// Called instead of the normal viewport+bind_framebuffer(0) prologue of run_bucket. On
// success the half-res FBO is bound (the target switch flushes at the bucket's first draw,
// like the ocean's) and the frame snapshot blit is queued; the caller must NOT call
// pending_target_consumed() in that case -- the pending switch is the offscreen bind.
bool sky_halfres_begin() {
  if (!s_sky_fbo) {
    sky_make_objects();
  }
  const int hw = s_fb_w / 2, hh = s_fb_h / 2;
  if (hw <= 0 || hh <= 0) {
    return false;
  }
  if (s_sky_w != hw || s_sky_h != hh) {
    bind_texture(s_sky_tex);
    if (!tex_image_2d(0, gl::RGBA, hw, hh, gl::RGBA, gl::UNSIGNED_BYTE, nullptr)) {
      s_sky_halfres_fail++;
      return false;  // nothing bound yet: run_bucket falls back to the full-res path
    }
    s_sky_w = hw;
    s_sky_h = hh;
  }
  // FIX 211 (AI-assisted): Jak X draws its sky first and starts it with a layer over the whole
  // screen, so there is no picture underneath worth copying: clear instead. Only when the bucket
  // before it (the menu backdrop) drew nothing this frame.
  s_sky_cleared = false;
  if (g_game_version == GameVersion::JakX) {
    const int blit = list_index((int)jakx::BucketId::BLIT);
    if (blit >= 0 && s_lists[blit].draws == 0) {
      bind_framebuffer(s_sky_fbo);
      clear_color(0.f, 0.f, 0.f, 1.f);
      clear(gl::COLOR_BUFFER_BIT);  // emitted by the first draw
      viewport(0, 0, hw, hh);
      s_sky_cleared = true;
      s_sky_halfres_frames++;
      return true;
    }
  }
  // read FBO 0 = the frame target (like the distort snapshot); bind the sky FBO so the
  // blit's dst resolves to its attached texture, then downscale the frame into it.
  bind_framebuffer_target(gl::READ_FRAMEBUFFER, 0);
  bind_framebuffer(s_sky_fbo);
  if (!blit_framebuffer(0, 0, s_fb_w, s_fb_h, 0, 0, hw, hh, gl::COLOR_BUFFER_BIT, gl::LINEAR)) {
    bind_framebuffer(0);
    pending_target_consumed();
    s_sky_halfres_fail++;
    return false;
  }
  viewport(0, 0, hw, hh);
  s_sky_halfres_frames++;
  return true;
}

// Called right after the sky renderer ran: back to the frame target and queue the composite
// blit (replayed at record time, after the bucket's draw list). `drew` = the bucket emitted at
// least one draw this frame; a zero-draw frame must NOT composite: GL leaves the frame
// untouched, while round-tripping it through the half-res target (720 -> 360 -> 720, linear)
// would blur the whole frame. Menus/loads/fades hit this path.
void sky_halfres_end(bool drew) {
  if (s_sky_cleared) {
    if (!drew) {
      consume_pending_clear();  // must not hit whatever target is bound next
    }
    clear_color(0.f, 0.f, 0.f, 0.f);  // back to the GL default
  }
  bind_framebuffer(0);  // leaves the sky FBO: T106 marks its texture rendered-to
  if (!drew) {
    // GL no-op frame: skip the composite (the downscale snapshot already ran and is
    // harmless -- the offscreen image is scratch nobody samples this frame).
    s_sky_halfres_nodraw++;
  } else {
    const u32 dk = materialized_dk_tex(s_sky_tex);
    if (dk != 0) {
      const DkImageRect src{0, 0, 0, (u32)s_sky_w, (u32)s_sky_h, 1};
      const DkImageRect dst{0, 0, 0, (u32)s_fb_w, (u32)s_fb_h, 1};
      s_emitter.blit_tex_to_frame(dk, src, dst, true);
    } else {
      s_sky_halfres_fail++;
    }
  }
  // the queued frame-target switch is handled by the reopened segment's frame_target flag
  pending_target_consumed();
}

// FIX 146 (AI-assisted): jak3 hardware runs 2026-11-20 died twice with
// "[ASSERT] 'tag.addr == 0' dma_chain_read.h:68" -> _exit(1). Symbolized against the
// deployed ELF, both came from GL OceanEnvmap::handle_ocean_envmap_jak2 (main loop and
// find_sky_color) on the OCEAN_MID_FAR bucket -- not hfrag as FIX 145 assumed. A GL renderer
// walking the live EE chain ASSERT-exits on the first bad tag (and a wild REF addr reads past
// EE memory). Walk the bucket once with the same semantics, without asserting, and skip the
// bucket for this frame if any read would fail. Cost: one extra tag walk per dkgl bucket.
const char* bucket_chain_problem(const void* data, u32 slot, u32 next_bucket, u32* bad_off,
                                 u64* bad_tag) {
  constexpr u32 kMem = (u32)EE_MAIN_MEM_SIZE;
  u32 off = slot;
  u32 stack[2] = {0, 0};
  int sp = 0;
  for (int i = 0; i < (1 << 20); i++) {
    if (off == next_bucket) {
      return nullptr;
    }
    *bad_off = off;
    if (off < (u32)EE_MAIN_MEM_LOW_PROTECT || off > kMem - 16 || (off & 15)) {
      *bad_tag = 0;
      return "tag offset";
    }
    u64 raw;
    memcpy(&raw, (const u8*)data + off, 8);
    *bad_tag = raw;
    const DmaTag tag(raw);
    if (tag.spr) {
      return "spr";
    }
    const u32 bytes = (u32)tag.qwc * 16;
    u32 data_off = off + 16;
    u32 next = 0;
    switch (tag.kind) {
      case DmaTag::Kind::CNT:
        if (tag.addr != 0) {
          return "cnt addr";
        }
        next = data_off + bytes;
        break;
      case DmaTag::Kind::NEXT:
        next = tag.addr;
        break;
      case DmaTag::Kind::REF:
      case DmaTag::Kind::REFS:
        data_off = tag.addr;
        next = off + 16;
        break;
      case DmaTag::Kind::CALL:
        if (sp > 1) {
          return "call depth";
        }
        stack[sp++] = data_off + bytes;
        next = tag.addr;
        break;
      case DmaTag::Kind::RET:
        if (sp == 0) {
          return "ret empty";
        }
        next = stack[--sp];
        break;
      default:  // END / REFE: the follower ends; the bucket's next read would ASSERT
        return "chain ends";
    }
    if (data_off > kMem || bytes > kMem - data_off) {
      return "data range";
    }
    off = next;
  }
  *bad_tag = 0;
  return "too long";
}

// FIX 165 (AI-assisted): the empty-bucket skip predicate. jak3 runs 322 dkgl buckets a
// frame and only ~20 carry data; every other one still paid the full GL prologue
// (begin_bucket + emit_fixed_state's ~8 command-buffer writes + a finished command list + a
// segment) plus the FIX 146 validation walk plus the renderer's own empty-chain walk.
// The 2026-11-23 mission census put `dkgl` at 4.4-4.8 ms/frame while the top-10 buckets
// only sum to ~2.4 -- the rest is this fixed cost spread over ~300 empty buckets.
// A chain is PROVABLY inert when the walk reaches the next bucket's slot through
// payload-free tags (qwc == 0, no REF data) whose VIF pairs are all zero: VifCode(0) is
// NOP, and every renderer action (PC_PORT imms, eye/tex-anim dispatch, ocean/sky/blit
// captures) is keyed on those VIF codes, so GL itself would have run the renderer and
// emitted nothing. An inert bucket skips everything except the stale-segment drop and
// the draws = 0 stamp. The walk carries the same bounds checks as bucket_chain_problem,
// so a corrupt chain is never mistaken for inert -- the full path reports it as before.
bool bucket_chain_inert(const void* data, u32 slot, u32 next_bucket) {
  constexpr u32 kMem = (u32)EE_MAIN_MEM_SIZE;
  u32 off = slot;
  u32 stack[2] = {0, 0};
  int sp = 0;
  for (int i = 0; i < 16; i++) {  // inert chains are 1-2 tags; 16 is a generous bound
    if (off == next_bucket) {
      return true;
    }
    if (off < (u32)EE_MAIN_MEM_LOW_PROTECT || off > kMem - 16 || (off & 15)) {
      return false;  // bad chain: let the full path handle/report it
    }
    u64 raw, vif;
    memcpy(&raw, (const u8*)data + off, 8);
    memcpy(&vif, (const u8*)data + off + 8, 8);
    const DmaTag tag(raw);
    if (tag.spr || tag.qwc != 0 || vif != 0) {
      return false;  // payload or VIF codes: a renderer may act, take the full path
    }
    switch (tag.kind) {
      case DmaTag::Kind::CNT:
        if (tag.addr != 0) {
          return false;
        }
        off += 16;  // qwc == 0 here, so the next tag is the following slot
        break;
      case DmaTag::Kind::NEXT:
        off = tag.addr;
        break;
      case DmaTag::Kind::CALL:
        if (sp > 1) {
          return false;
        }
        stack[sp++] = off + 16;  // qwc == 0 here
        off = tag.addr;
        break;
      case DmaTag::Kind::RET:
        if (sp == 0) {
          return false;
        }
        off = stack[--sp];
        break;
      default:  // REF/REFS/REFE/END: references data or ends the chain
        return false;
    }
  }
  return false;  // longer than any inert chain: treat as non-empty
}

void log_bad_bucket(const void* data, int bucket, u32 slot, u32 off, u64 tag, const char* why) {
  static int s_logged = 0;
  if (s_logged >= 8) {
    return;
  }
  s_logged++;
  switch_run_logf("[dkgl] FIX146 bad dma bucket %d (%s) slot 0x%x tag@0x%x = %016llx: %s -- "
                  "bucket skipped this frame",
                  bucket, s_renderers[list_index(bucket)]
                              ? s_renderers[list_index(bucket)]->name_and_id().c_str()
                              : "?",
                  slot, off, (unsigned long long)tag, why);
  // a few quads around the bad tag, so the next HW log shows what overwrote the chain
  if (off >= 0x100 && off <= (u32)EE_MAIN_MEM_SIZE - 0x40) {
    for (u32 q = off - 0x30; q < off + 0x40; q += 16) {
      u64 lo, hi;
      memcpy(&lo, (const u8*)data + q, 8);
      memcpy(&hi, (const u8*)data + q + 8, 8);
      switch_run_logf("[dkgl] FIX146   %08x: %016llx %016llx%s", q, (unsigned long long)lo,
                      (unsigned long long)hi, q == off ? "  <-- tag" : "");
    }
  }
}

// FIX 185 (AI-assisted): jak2's tie TRANS / WATER category buckets have an empty chain by design:
// Tie3AnotherCategory draws from its master's data. FIX 165 skipped them as empty, so jak2 lost
// every semi-transparent TIE (the Drill Platform mesh floors, water shine). jak3 stays skipped:
// the native TieDk draws those categories there.
bool draws_without_dma(const BucketRenderer* r) {
  // Jak X (AI-assisted): like jak2, the native TieDk does not draw the tie categories.
  if (g_game_version != GameVersion::Jak2 && g_game_version != GameVersion::JakX) {
    return false;
  }
  for (const auto& cat : s_tie_cats) {
    for (const auto& tie : cat) {
      if (tie.get() == r) {
        return tie->has_draws(s_srs.get());
      }
    }
  }
  return false;
}

void run_bucket(BucketRenderer* r, const void* data, u32 buckets_base, int bucket, int list_idx) {
  s_cur_bucket = list_idx;
  s_lists[list_idx].segs.clear();
  s_lists[list_idx].valid = false;
  // FIX 165 (AI-assisted): provably-empty buckets skip the whole GL prologue + validation
  // walk + renderer run + segment (see bucket_chain_inert above). Excluded:
  // - the SKY buckets (sky_halfres_wants): the half-res snapshot blit and the FIX 134/135
  //   menu-mode detectors act BEFORE render, so those buckets must run their prologue even
  //   when the chain is inert;
  // - jak3 TEX_HUD_HUD_ALPHA: the FIX 138 color filter runs AFTER render and can act even
  //   on an inert chain, matching GL (dispatch_buckets_jak3 calls apply_color_filter
  //   unconditionally after the bucket);
  // - the pseudo lists (ids >= 1000): never real table slots (their s_renderers stay null,
  //   so run_bucket is not reached for them -- the guard is defensive only).
  // begin_bucket dirty-flags ALL state, so every non-empty segment re-emits its own
  // prologue from scratch: dropping empty segments cannot change what the next dkgl
  // segment or an interleaved native pass sees.
  const u32 slot165 = buckets_base + 16 * (u32)bucket;
  if (bucket < 1000 && !sky_halfres_wants(bucket) &&
      !(s_bucket_ids == s_jak3_ids && bucket == (int)jak3::BucketId::TEX_HUD_HUD_ALPHA) &&
      !(s_bucket_ids == s_jakx_ids && (bucket == (int)jakx::BucketId::TEX_HUD_HUD_ALPHA ||
                                       bucket == (int)jakx::BucketId::BUCKET784)) &&
      bucket_chain_inert(data, slot165, slot165 + 16) && !draws_without_dma(r)) {
    s_lists[list_idx].draws = 0;
    s_empty_skips++;
    s_cur_bucket = -1;
    return;
  }
  begin_bucket();
  s_emitter.bucket_start();
  // OpenGLRenderer::setup_frame: glViewport(0, 0, game_res_w, game_res_h) before dispatch;
  // the frame target is FBO 0 at every bucket boundary. (The §7.2 half-res sky bucket skips
  // this prologue: sky_halfres_begin binds the half-res FBO instead, below open_segment.)
  const bool sky_wants = sky_halfres_wants(bucket);
  // FIX 134 (AI-assisted): jak2's pause/save menu draws its frozen-frame
  // backdrop (the bucket-3 capture, tbp #x4c0) through the SKY_DRAW bucket
  // itself -- sky-tng's menu-mode branch (sky-tng.gc ~line 869) is 3
  // full-screen quads, so the zero-draw guard can never protect it (nodraw
  // 1 across the whole 2026-11-18 session) and the 720 -> 360 -> 720
  // round-trip blurs the whole menu picture. Menu mode is told apart from
  // the in-game sky (20+ draws) by the PREVIOUS sky bucket's draw count,
  // since the half-res decision must be made before the renderer runs.
  // The title-screen backdrop takes the same path and is fixed with it.
  // FIX 135 (AI-assisted): the prev-draw detector is one frame late at menu
  // ENTRY from gameplay (prev = 20+), so the entry frame rode at half-res and
  // the frame the menu captures its frozen picture from was the blurred one
  // (the "invisible behind the fade-in" claim was wrong: the capture side
  // bakes it). s_sky_menu_entry -- set by this frame's bucket-3 fx-copy-buf
  // capture, which runs before the sky bucket -- plugs that hole: the entry
  // frame runs full-res too.
  const bool sky_menu =
      sky_wants && (s_sky_prev_draws <= kSkyMenuDrawMax || s_sky_menu_entry);
  if (sky_menu) {
    s_sky_menu_frames++;
  }
  if (!sky_wants || sky_menu) {
    viewport(0, 0, s_fb_w, s_fb_h);
    if (bound_framebuffer() != 0) {
      bind_framebuffer(0);
    }
    pending_target_consumed();  // the caller binds the frame target before the first list
  }
  if (bucket == 64) {
    // T112: DepthCue never sets blend / depth test itself; on GL it inherits what
    // CommonOceanRenderer::flush_near left (ocean-near 63 runs right before). Here 63 is
    // native deko3d, so recreate that state: blend on, depth test GEQUAL.
    enable(gl::BLEND);
    enable(gl::DEPTH_TEST);
    depth_func(gl::GEQUAL);
  }
  s_color_mask = DkColorMask_RGBA;  // begin_bucket reset the cache: start from GL defaults
  open_segment(true);
  // §7.2 half-res sky: bind the half-res FBO + queue the frame snapshot blit (after
  // open_segment, so blit_frame_to_tex has a segment to close). On failure fall back to
  // the normal full-res prologue.
  bool sky_halfres = sky_wants && !sky_menu;
  if (sky_halfres && !sky_halfres_begin()) {
    sky_halfres = false;
    viewport(0, 0, s_fb_w, s_fb_h);
    if (bound_framebuffer() != 0) {
      bind_framebuffer(0);
    }
    pending_target_consumed();
  }
  // Jak X split screen: GL dispatch_buckets_jakx selects the bucket's viewport (camera,
  // occlusion, viewport and scissor). Back to the whole screen right after the bucket.
  const bool split = s_bucket_ids == s_jakx_ids && bucket < (int)jakx::BucketId::MAX_BUCKETS &&
                     s_srs->num_viewports > 1;
  if (split) {
    s_srs->select_viewport(s_jakx_view[bucket]);
  }
  const u32 slot = buckets_base + 16 * (u32)bucket;
  s_srs->next_bucket = slot + 16;
  DmaFollower dma(data, slot);
  const u64 draws_before = draw_count();
  const u64 folds_before = s_sky_fold_draws;
  u32 bad_off = 0;
  u64 bad_tag = 0;
  const char* bad_why = bucket_chain_problem(data, slot, s_srs->next_bucket, &bad_off, &bad_tag);
  if (bad_why) {
    s_dma_bad++;
    log_bad_bucket(data, bucket, slot, bad_off, bad_tag, bad_why);
  } else {
    ProfilerNode node(r->name_and_id());
    ScopedProfilerNode prof(&node);
    r->render(dma, s_srs.get(), prof);
  }
  if (split) {
    s_srs->select_viewport(-1);  // nothing outside this bucket inherits the player's box
  }
  // §7.2 half-res sky: back to the frame target + queue the composite blit (replayed after
  // this bucket's draw list, before the next segment). A zero-draw bucket is a GL no-op.
  if (sky_wants) {
    // FIX 134 menu-mode stamp; FIX 149: + folded draws = the pre-fold count
    s_sky_prev_draws = draw_count() - draws_before + (s_sky_fold_draws - folds_before);
    if (sky_halfres && s_sky_prev_draws <= kSkyMenuDrawMax) {
      // FIX 135 evidence: this frame's sky turned out menu-sized while half-res ran (the
      // prev-draw detector missed it -- e.g. a menu screen whose own sky draws exceed the
      // threshold, or the menu quads landing a frame after the capture). The composite
      // already queued, so this frame's backdrop is blurred; count it so the HW log can
      // tell the save-menu case apart. If `late` climbs while the picture is broken, the
      // exemption needs the retro-detect skip; if it stays 0 the display is fine and any
      // remaining blur is baked on the capture side.
      s_sky_menu_late++;
    }
  }
  // FIX 143 probe: count jak3's sky-bucket draws (jak2's are stamped above; the halfres
  // counters are jak2-gated). skydraw 0 while standing in the desert = the sky bucket
  // never draws (registration/dispatch bug); skydraw climbing with a black sky = the
  // draws happen and the [skytex] lines say what they sampled.
  if (g_game_version == GameVersion::Jak3 && bucket == (int)jak3::BucketId::SKY) {
    s_sky_draws += draw_count() - draws_before;
  }
  if (sky_halfres) {
    sky_halfres_end(draw_count() != draws_before);
  }
  // Row P (AI-assisted): like OpenGLRenderer FIX 43, never leave a background sampler bound
  // into the next bucket or the texture animator; it overrides their texture wrap/filter
  // (cloud noise lost GL_REPEAT -> hard-edged sky quads).
  background_sampler_unbind();
  // FIX 138 (AI-assisted): GL dispatch_buckets runs BlitDisplays::apply_color_filter right
  // after the TEX_HUD_HUD_ALPHA bucket's renderer (OpenGLRenderer.cpp:1994) -- the 0x14
  // color filter (jak3 desaturation tints). Same position here, still inside this bucket's
  // open segment and before restore_bucket_end_state, so the recorded state is exactly the
  // state GL inherits. Gated on gk_dkgl_copyback.txt (the s_copyback_on one-shot check
  // happens in capture_begin, which always runs before this).
  if (s_copyback_on && s_blit && s_bucket_ids == s_jak3_ids &&
      bucket == (int)jak3::BucketId::TEX_HUD_HUD_ALPHA) {
    const BlitPendingInfo pi = s_blit->pending_effects();
    if (pi.color_filter) {
      static bool s_logged_cf = false;  // one-shot probe log (params for the HW readout)
      if (!s_logged_cf) {
        s_logged_cf = true;
        switch_run_logf("[dkgl] copyprobe: color_filter rgba %.2f %.2f %.2f %.2f",
                        pi.color_filter_rgba.x(), pi.color_filter_rgba.y(),
                        pi.color_filter_rgba.z(), pi.color_filter_rgba.w());
      }
      s_colorfilt_frames++;
      ProfilerNode node("color-filter");
      ScopedProfilerNode cfprof(&node);
      set_int_attrib_draws(true);  // FullScreenTexDraw draws with a GL_INT index attrib
      s_blit->apply_color_filter(s_srs.get(), cfprof);
      set_int_attrib_draws(false);
    }
  }
  // Jak X (AI-assisted): dispatch_buckets_jakx runs these two right after their bucket.
  if (s_blit && s_bucket_ids == s_jakx_ids &&
      (bucket == (int)jakx::BucketId::BUCKET784 ||
       bucket == (int)jakx::BucketId::TEX_HUD_HUD_ALPHA)) {
    ProfilerNode node("jakx-fx");
    ScopedProfilerNode fxprof(&node);
    set_int_attrib_draws(true);  // FullScreenTexDraw draws with a GL_INT index attrib
    if (bucket == (int)jakx::BucketId::BUCKET784) {
      s_blit->apply_motion_blur(s_srs.get(), fxprof);
    } else {
      s_blit->apply_color_filter(s_srs.get(), fxprof);
    }
    set_int_attrib_draws(false);
  }
  s_lists[list_idx].draws = draw_count() - draws_before;
  s_win_draws[list_idx] += s_lists[list_idx].draws;  // Row I: per-window draw profile
  restore_bucket_end_state();  // T113: no colour mask / stencil leaks into native passes
  if (!bad_why && dma.current_tag_offset() != s_srs->next_bucket) {
    s_dma_mismatch++;  // OpenGLRenderer asserts here; dkgl only counts (logged per 10 s)
  }
  close_segment();
  s_lists[list_idx].valid = true;
  s_cur_bucket = -1;
}

// OpenGLRenderer::do_pcrtc_effects: when alp < 1, a black quad with alpha 1 - alp goes over
// the whole frame (the game fades to black for loads and cutscene cuts).
void run_blackout(float alp) {
  const int idx = list_index(kBlackoutList);
  s_lists[idx].segs.clear();
  s_lists[idx].valid = false;
  if (!s_blackout || !(alp < 1.f)) {
    return;
  }
  s_blackout_frames++;  // FIX 148 probe: frames covered by the fade quad (10 s stats line)
  s_cur_bucket = idx;
  begin_bucket();
  s_emitter.bucket_start();
  viewport(0, 0, s_fb_w, s_fb_h);
  if (bound_framebuffer() != 0) {
    bind_framebuffer(0);
  }
  pending_target_consumed();
  disable(gl::DEPTH_TEST);
  enable(gl::BLEND);
  blend_func_separate(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA, gl::ONE, gl::ZERO);
  blend_equation(gl::FUNC_ADD);
  s_color_mask = DkColorMask_RGBA;
  open_segment(true);
  {
    ProfilerNode node("blackout");
    ScopedProfilerNode prof(&node);
    s_blackout->draw(math::Vector4f(0, 0, 0, 1.f - alp), s_srs.get(), prof);
  }
  restore_bucket_end_state();
  close_segment();
  s_lists[idx].valid = true;
  s_cur_bucket = -1;
}

// OpenGLRenderer::render's movie branch: letterboxed movie, then the captions on top. The
// black bars are the frame clear.
void run_movie(const std::shared_ptr<const VideoFrame>& frame,
               const void* ee_mem,
               u32 caption_chain) {
  const int idx = list_index(kMovieList);
  s_lists[idx].segs.clear();
  s_lists[idx].valid = false;
  s_cur_bucket = idx;
  begin_bucket();
  s_emitter.bucket_start();
  if (bound_framebuffer() != 0) {
    bind_framebuffer(0);
  }
  pending_target_consumed();
  s_color_mask = DkColorMask_RGBA;
  open_segment(true);
  {
    ProfilerNode node("movie");
    ScopedProfilerNode prof(&node);
    const MovieRect r = movie_letterbox(s_fb_w, s_fb_h, (float)s_fb_w / (float)s_fb_h);
    viewport(r.x, r.y, r.w, r.h);
    set_int_attrib_draws(true);  // FullScreenTexDraw draws with a GL_INT index attrib
    s_movie->draw(frame, false, false, 1.f, s_srs.get(), prof);
    set_int_attrib_draws(false);
    viewport(0, 0, s_fb_w, s_fb_h);
    if (caption_chain) {
      // OpenGLRenderer::draw_movie_captions
      constexpr int kMaxTransfers = 4096;
      s_movie_captions->reset_state();
      DmaFollower dma(ee_mem, caption_chain);
      for (int i = 0; i < kMaxTransfers; i++) {
        const auto kind = dma.current_tag().kind;
        if (kind != DmaTag::Kind::CNT && kind != DmaTag::Kind::REF &&
            kind != DmaTag::Kind::NEXT) {
          break;
        }
        auto data = dma.read_and_advance();
        const auto vif1 = data.vifcode1().kind;
        if (data.size_bytes && (vif1 == VifCode::Kind::DIRECT || vif1 == VifCode::Kind::DIRECTHL)) {
          s_movie_captions->render_gif(data.data, data.size_bytes, s_srs.get(), prof);
        }
      }
      s_movie_captions->flush_pending(s_srs.get(), prof);
    }
  }
  restore_bucket_end_state();
  close_segment();
  s_lists[idx].valid = true;
  s_cur_bucket = -1;
}

}  // namespace

bool capture_movie(const std::shared_ptr<const VideoFrame>& frame,
                   const void* ee_mem,
                   u32 caption_chain) {
  if (!s_movie || !frame) {
    return false;
  }
  s_movie_capture = true;
  const bool open = capture_begin(ee_mem, 0);
  s_movie_capture = false;
  if (!open) {
    return false;
  }
  s_cap_next = s_bucket_count;  // no buckets this frame
  run_movie(frame, ee_mem, caption_chain);
  // GL shows a movie at pmode_alp 1: no fade over it
  const float alp = s_pmode_alp.exchange(1.f, std::memory_order_relaxed);
  capture_end();
  s_pmode_alp.store(alp, std::memory_order_relaxed);
  return true;
}

void note_sky_fold_draw() {
  s_sky_fold_draws++;
}

void set_pmode_alp(float alp) {
  const float prev = s_pmode_alp.exchange(alp, std::memory_order_relaxed);
  // FIX 148 probe (AI-assisted): jak3 "black after losing" -- log every blackout state change
  // (0 = black, 0..1 = fading, 1 = visible) so the HW log shows whether the fade ever lifts.
  auto state = [](float a) { return a <= 0.f ? 0 : (a >= 1.f ? 2 : 1); };
  static std::atomic<int> s_budget{300};
  if (state(prev) != state(alp) && s_budget.fetch_sub(1) > 0) {
    switch_run_logf("[dkgl] blackout alp %.3f -> %.3f", prev, alp);
  }
}

void set_common_level(const tfrag3::Level* level) {
  s_common_level = level;
}

bool active() {
  return s_active;
}

bool merc_active() {
  return s_active && s_merc2 && !s_merc_native;
}

bool eyes_active() {
  return s_active && s_eyes != nullptr;
}

void note_interleaved_frame() {
  s_interleaved_frames++;
}

void set_frame_size(int w, int h) {
  if (w <= 0 || h <= 0) {
    return;
  }
  // FIX 155 (AI-assisted; Switch 1 subset of the Switch 2 fork): dkdev::resize() re-creates the
  // frame depth image, so the glow probe's alias must point at the new one before anything
  // samples it -- the stale alias references freed memory (Switch 2 fork run 12: GPU fault,
  // DkResult_Fail 0x367, right after every resize). This is the single choke point every frame
  // size change goes through (init + resize); it runs on the render thread (the dktexgpu
  // owner) and does nothing while the size does not change.
  if (s_frame_depth_alias != 0 && (w != s_fb_w || h != s_fb_h)) {
    if (dktexgpu::alias_external_image(s_frame_depth_alias, dkdev::frame_depth_image(), w, h) ==
        0) {
      switch_run_logf("[dkgl] glow: frame depth re-alias FAILED, glow disabled");
      s_glow.reset();
    } else {
      switch_run_logf("[dkgl] glow: frame depth re-aliased %dx%d -> %dx%d", s_fb_w, s_fb_h, w, h);
    }
  }
  s_fb_w = w;
  s_fb_h = h;
}

int bucket_count() {
  return s_active ? s_bucket_count : 0;
}

int bucket_at(int i) {
  return (i >= 0 && i < s_bucket_count) ? s_bucket_ids[i] : -1;
}

// The merc2/generic2 half of init_jak2 (split out only to keep each edit small).
bool init_jak2_foreground(TexturePool* pool, int loaded) {
  s_generic2 = std::make_shared<Generic2>(s_srs->shaders);
  const int anim_slots = fill_jak2_clut_slots();
  switch_run_logf("[dkgl] jak2 anim slots: %d/%d static clut textures (common level %s)",
                  anim_slots, (int)jak2_animated_texture_slots().size(),
                  s_common_level ? "ok" : "MISSING");
  set_anim_slots(s_jak2_anim_slots.data(), s_jak2_anim_slots.size());  // §7.0 F
  s_merc2 = std::make_shared<Merc2>(s_srs->shaders, &s_jak2_anim_slots);
  s_eyes = std::make_unique<EyeRenderer>("eyes", 0);
  s_eyes->init_shaders(s_srs->shaders);
  s_eyes->init_textures(*pool, GameVersion::Jak2);
  s_srs->eye_renderer = s_eyes.get();
  char name[32];
  int eye_lists = 0;
  for (int i = 0; i < s_bucket_count; i++) {
    const int b = s_bucket_ids[i];
    const bool listed = (std::find(kJak2Buckets, kJak2Buckets + kJak2Count, b) !=
                         kJak2Buckets + kJak2Count) ||
                        is_jak2_tie_bucket(b);  // §7.0 E: tie master/category buckets
    if (!listed) {  // the merged-in tex buckets (init_jak2)
      snprintf(name, sizeof(name), "tex-eyes-%d", b);
      s_jak2_tex_eyes.push_back(std::make_unique<PrisTexEyes>(name, b));
      s_renderers[i] = s_jak2_tex_eyes.back().get();
      s_eye_list[i] = true;
      eye_lists++;
    }
  }
  switch_run_logf("[dkgl] jak2 eyes: %d tex-bucket eye lists", eye_lists);
  int mercs = 0, generics = 0;
  auto add_generic = [&](int bucket, const char* pattern, int level, Generic2::Mode mode) {
    const int i = list_index(bucket);
    if (i >= 0) {
      snprintf(name, sizeof(name), pattern, level);
      s_generic_buckets[i] =
          std::make_unique<Generic2BucketRenderer>(name, bucket, s_generic2, mode);
      s_generic_buckets[i]->init_shaders(s_srs->shaders);
      s_generic_buckets[i]->init_textures(*pool, GameVersion::Jak2);
      s_renderers[i] = s_generic_buckets[i].get();
      generics++;
    } else {
      switch_run_logf("[dkgl] jak2: bucket %d (%s) missing from kJak2Buckets", bucket, pattern);
    }
  };
  auto add_merc = [&](int bucket, const char* pattern, int level) {
    const int i = list_index(bucket);
    if (i >= 0) {
      snprintf(name, sizeof(name), pattern, level);
      s_merc_buckets[i] = std::make_unique<Merc2BucketRenderer>(name, bucket, s_merc2);
      s_renderers[i] = s_merc_buckets[i].get();
      mercs++;
    } else {
      switch_run_logf("[dkgl] jak2: bucket %d (%s) missing from kJak2Buckets", bucket, pattern);
    }
  };
  // GET_BUCKET_ID_FOR_LIST(bkt1, bkt2, i) from OpenGLRenderer::init_bucket_renderers_jak2:
  // per-level ids from the L0/L1 enum pair, so the stride arithmetic cannot drift from GL.
  auto lvl = [](jak2::BucketId a, jak2::BucketId b, int i) {
    return (int)a + ((int)b - (int)a) * i;
  };
  for (int l = 0; l < 6; l++) {
    add_generic(lvl(jak2::BucketId::GMERC_L0_TFRAG, jak2::BucketId::GMERC_L1_TFRAG, l),
                "gmerc-l%d-tfrag", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak2::BucketId::MERC_L0_TFRAG, jak2::BucketId::MERC_L1_TFRAG, l),
             "merc-l%d-tfrag", l);
    add_generic(lvl(jak2::BucketId::GMERC_L0_SHRUB, jak2::BucketId::GMERC_L1_SHRUB, l),
                "gmerc-l%d-shrub", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak2::BucketId::MERC_L0_SHRUB, jak2::BucketId::MERC_L1_SHRUB, l),
             "merc-l%d-shrub", l);
    add_generic(lvl(jak2::BucketId::GMERC_L0_ALPHA, jak2::BucketId::GMERC_L1_ALPHA, l),
                "gmerc-l%d-alpha", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak2::BucketId::MERC_L0_ALPHA, jak2::BucketId::MERC_L1_ALPHA, l),
             "merc-l%d-alpha", l);
    add_generic(lvl(jak2::BucketId::GMERC_L0_PRIS, jak2::BucketId::GMERC_L1_PRIS, l),
                "gmerc-l%d-pris", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak2::BucketId::MERC_L0_PRIS, jak2::BucketId::MERC_L1_PRIS, l),
             "merc-l%d-pris", l);
    add_generic(lvl(jak2::BucketId::GMERC_L0_PRIS2, jak2::BucketId::GMERC_L1_PRIS2, l),
                "gmerc-l%d-pris2", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak2::BucketId::MERC_L0_PRIS2, jak2::BucketId::MERC_L1_PRIS2, l),
             "merc-l%d-pris2", l);
    add_generic(lvl(jak2::BucketId::GMERC_L0_WATER, jak2::BucketId::GMERC_L1_WATER, l),
                "gmerc-l%d-water", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak2::BucketId::MERC_L0_WATER, jak2::BucketId::MERC_L1_WATER, l),
             "merc-l%d-water", l);
  }
  // §7.0 D (AI-assisted): the tfrag WATER buckets (GL init_bucket_renderers_jak2
  // "tfrag-w-l%d-water"). The GL TFragment runs unchanged through the glad override:
  // its render() self-drives the level setup from the real Loader, the tod palettes go
  // through tex_image_2d + tex_sub_image_2d, and no_multidraw picks the per-draw path
  // (dkgl has no EXT_indexed_multi_draw -- TFragment would call a null pointer).
  s_srs->no_multidraw = true;
  int water_tfrags = 0;
  for (int l = 0; l < 6; l++) {
    const int bucket = lvl(jak2::BucketId::TFRAG_W_L0_WATER, jak2::BucketId::TFRAG_W_L1_WATER, l);
    const int i = list_index(bucket);
    if (i >= 0) {
      snprintf(name, sizeof(name), "tfrag-w-l%d-water", l);
      // GL passes &m_texture_animators; in dkgl the T125 registry of animated-texture
      // GL ids (s_jak2_anim_slots) fills the same anim_slot_array role.
      s_water_tfrags[l] = std::make_unique<TFragment>(
          name, bucket, std::vector{tfrag3::TFragmentTreeKind::WATER}, false, l,
          &s_jak2_anim_slots);
      s_water_tfrags[l]->init_shaders(s_srs->shaders);
      s_renderers[i] = s_water_tfrags[l].get();
      water_tfrags++;
    } else {
      switch_run_logf("[dkgl] jak2: bucket %d (tfrag-w-l%d-water) missing from kJak2Buckets",
                      bucket, l);
    }
  }
  // §7.0 E (AI-assisted): the tie TRANS / TRANS_ENVMAP / WATER / WATER_ENVMAP buckets. GL
  // registers a Tie3 master on TIE_L{n}_TFRAG (which also draws NORMAL) plus a
  // Tie3AnotherCategory per category bucket. On Switch the native TieDk draws NORMAL +
  // NORMAL_ENVMAP on the master's bucket, so the dkgl master is a Tie3SetupOnly (setup,
  // no draw) and only the four categories draw, through tfrag3 / etie_base / etie -- the
  // same shared draw path (setup_tfrag_shader + per-draw elements) as the §7.0 D tfrag
  // water, which already runs. A/B flag: gk_dkgl_notie.txt.
  int tie_masters = 0, tie_cats = 0;
  if (!flag("gk_dkgl_notie.txt")) {
    const struct {
      jak2::BucketId a, b;
      const char* pattern;
      tfrag3::TieCategory cat;
    } cats[] = {
        {jak2::BucketId::TIE_T_L0_ALPHA, jak2::BucketId::TIE_T_L1_ALPHA, "tie-t-l%d-alpha",
         tfrag3::TieCategory::TRANS},
        {jak2::BucketId::ETIE_T_L0_ALPHA, jak2::BucketId::ETIE_T_L1_ALPHA, "etie-t-l%d-alpha",
         tfrag3::TieCategory::TRANS_ENVMAP},
        {jak2::BucketId::TIE_W_L0_WATER, jak2::BucketId::TIE_W_L1_WATER, "tie-w-l%d-water",
         tfrag3::TieCategory::WATER},
        {jak2::BucketId::ETIE_W_L0_WATER, jak2::BucketId::ETIE_W_L1_WATER, "etie-w-l%d-water",
         tfrag3::TieCategory::WATER_ENVMAP},
    };
    for (int l = 0; l < 6; l++) {
      const int mb = lvl(jak2::BucketId::TIE_L0_TFRAG, jak2::BucketId::TIE_L1_TFRAG, l);
      const int mi = list_index(mb);
      if (mi < 0) {
        switch_run_logf("[dkgl] jak2: bucket %d (tie-l%d-tfrag master) missing from the table",
                        mb, l);
        continue;
      }
      snprintf(name, sizeof(name), "tie-l%d-tfrag", l);
      s_tie_masters[l] = std::make_unique<Tie3SetupOnly>(name, mb, l, &s_jak2_anim_slots,
                                                         tfrag3::TieCategory::NORMAL);
      s_tie_masters[l]->init_shaders(s_srs->shaders);
      // §7.0 E HW debug: gk_dkgl_noenvmap2.txt drops only the additive envmap second pass
      // (the etie_base draw stays). A/B for the 266-vs-265 GPU asymmetry.
      if (flag("gk_dkgl_noenvmap2.txt")) {
        s_tie_masters[l]->set_draw_envmap_second_draw(false);
      }
      s_renderers[mi] = s_tie_masters[l].get();
      if (s_tie_census_n < (int)(sizeof(s_tie_census_idx) / sizeof(s_tie_census_idx[0]))) {
        s_tie_census_idx[s_tie_census_n++] = mi;  // §7.0 E census: master first
      }
      tie_masters++;
      for (int c = 0; c < 4; c++) {
        const int bucket = lvl(cats[c].a, cats[c].b, l);
        const int i = list_index(bucket);
        if (i < 0) {
          switch_run_logf("[dkgl] jak2: bucket %d (%s) missing from the table", bucket,
                          cats[c].pattern);
          continue;
        }
        snprintf(name, sizeof(name), cats[c].pattern, l);
        s_tie_cats[c][l] =
            std::make_unique<Tie3AnotherCategory>(name, bucket, s_tie_masters[l].get(),
                                                  cats[c].cat);
        s_renderers[i] = s_tie_cats[c][l].get();
        if (s_tie_census_n < (int)(sizeof(s_tie_census_idx) / sizeof(s_tie_census_idx[0]))) {
          s_tie_census_idx[s_tie_census_n++] = i;  // §7.0 E census: 4 categories after
        }
        tie_cats++;
      }
    }
    switch_run_logf("[dkgl] jak2 tie categories: %d masters + %d category buckets",
                    tie_masters, tie_cats);
  }
  add_merc((int)jak2::BucketId::MERC_LCOM_TFRAG, "merc-lcom-tfrag", 0);
  add_generic((int)jak2::BucketId::GMERC_LCOM_TFRAG, "gmerc-lcom-tfrag", 0,
              Generic2::Mode::NORMAL);
  add_merc((int)jak2::BucketId::MERC_LCOM_SHRUB, "merc-lcom-shrub", 0);
  add_merc((int)jak2::BucketId::MERC_LCOM_PRIS, "merc-lcom-pris", 0);
  add_generic((int)jak2::BucketId::GMERC_LCOM_PRIS, "gmerc-lcom-pris", 0,
              Generic2::Mode::NORMAL);
  add_merc((int)jak2::BucketId::MERC_LCOM_WATER, "merc-lcom-water", 0);
  add_generic((int)jak2::BucketId::EFFECTS, "effects", 0, Generic2::Mode::LIGHTNING);
  {
    // T128: same as GL init_bucket_renderers_jak2 ("warp", GMERC_WARP, m_generic2). Its
    // FramebufferCopier's GL calls go through dkgl (FBO + texture; the copy is
    // blit_framebuffer frame -> FBO texture, the DepthCue path).
    const int i = list_index((int)jak2::BucketId::GMERC_WARP);
    if (i >= 0) {
      s_warp = std::make_unique<Warp>("warp", (int)jak2::BucketId::GMERC_WARP, s_generic2);
      s_warp->init_shaders(s_srs->shaders);
      s_warp->init_textures(*pool, GameVersion::Jak2);
      s_renderers[i] = s_warp.get();
    }
  }
  {
    // §7.0 C: GL init_bucket_renderers_jak2 ("blit", BUCKET_3). PC_PORT 0x10 copies the frame
    // to PC-BLIT (tbp 0x3300), which sky-tng draws behind the menu tint. Its copy reads last
    // frame (blit_prev). do_copy_back (0x11 / zoom blur / slow-time) is not called yet.
    const int i = list_index((int)jak2::BucketId::BUCKET_3);
    if (i >= 0) {
      s_blit = std::make_unique<BlitDisplays>("blit", (int)jak2::BucketId::BUCKET_3);
      s_blit->init_shaders(s_srs->shaders);
      s_blit->init_textures(*pool, GameVersion::Jak2);
      s_renderers[i] = s_blit.get();
    }
  }
  s_blackout = std::make_unique<FullScreenDraw>();  // static quad -> persistent storage
  switch_run_logf(
      "[dkgl] jak2 init ok: programs=%d buckets=%d (merc2 x%d generic2 x%d + sky, ocean x2,"
      " effects, screen-filter) mem=%u KB persistent used=%u B",
      loaded, s_bucket_count, mercs, generics, kMemBytes / 1024, s_persist.used);
  return true;
}

// J2 (AI-assisted, jak3 bringup): the merc2/generic2 half of init_jak3 (the
// init_jak2_foreground split, kept so each edit stays small). Mirror of
// OpenGLRenderer::init_bucket_renderers_jak3: the 16 merc/generic rows per level (the
// PRIM gmerc2 rows included), the water tfrag (jak3 merges jak2's tfrag-w bucket into
// the water list, TFRAG_Ln_WATER), the tie master + FIVE categories (jak3 gives
// NORMAL_ENVMAP its own ETIE_Ln_TFRAG bucket), the lcom rows, warp (T128), blit and
// the eye-capable tex buckets as PrisTexEyes lists (the jak2 §7.0 trade: eye DMA
// drawn, upload replay left to the native walk).
bool init_jak3_foreground(TexturePool* pool, int loaded) {
  s_generic2 = std::make_shared<Generic2>(s_srs->shaders);
  // J4 (AI-assisted): the static clut defaults of the jak3 clut-blender slots (the §7.0 F
  // pattern, jak2's T125 follow-up -- the fill_jak3_clut_slots leftover from J2/J3 folded
  // in here). Before the first animator dispatch these are what Merc2's dark-jak draws
  // sample; merge_tex_anim_slots copies the animator's outputs over them per dispatch.
  const int anim_slots = fill_jak3_clut_slots();
  switch_run_logf("[dkgl] jak3 anim slots: %d/%d static clut textures (common level %s)",
                  anim_slots, (int)jak3_animated_texture_slots().size(),
                  s_common_level ? "ok" : "MISSING");
  set_anim_slots(s_jak3_anim_slots.data(), s_jak3_anim_slots.size());
  s_merc2 = std::make_shared<Merc2>(s_srs->shaders, &s_jak3_anim_slots);
  s_eyes = std::make_unique<EyeRenderer>("eyes", 0);
  s_eyes->init_shaders(s_srs->shaders);
  s_eyes->init_textures(*pool, GameVersion::Jak3);
  s_srs->eye_renderer = s_eyes.get();
  char name[32];
  int eye_lists = 0;
  for (int i = 0; i < s_bucket_count; i++) {
    const int b = s_bucket_ids[i];
    const bool listed =
        (std::find(kJak3Buckets, kJak3Buckets + kJak3Count, b) != kJak3Buckets + kJak3Count) ||
        is_jak3_tie_bucket(b) || is_jak3_merc_bucket(b);
    if (!listed) {  // the merged-in tex buckets (init_jak3)
      snprintf(name, sizeof(name), "tex-eyes-%d", b);
      s_jak3_tex_eyes.push_back(std::make_unique<PrisTexEyes>(name, b));
      s_renderers[i] = s_jak3_tex_eyes.back().get();
      s_eye_list[i] = true;
      eye_lists++;
    }
  }
  switch_run_logf("[dkgl] jak3 eyes: %d tex-bucket eye lists", eye_lists);
  // #J12 / #19 (AI-assisted): the eye probe is not jak1-only -- jak3's eye lists are
  // spread over the tex buckets, so record_frame_fence runs the copies after the last
  // list of the frame. The map probe reads the ProgressRenderer off-screen minimap.
  s_eyeprobe_on = flag("gk_dkgl_eyeprobe.txt");
  if (s_eyeprobe_on) {
    switch_run_logf("[dkgl] eye probe on (gk_dkgl_eyeprobe.txt)");
  }
  s_mapprobe_on = flag("gk_dkgl_mapprobe.txt");
  if (s_mapprobe_on) {
    switch_run_logf("[dkgl] map probe on (gk_dkgl_mapprobe.txt)");
  }
  int mercs = 0, generics = 0;
  auto add_generic = [&](int bucket, const char* pattern, int level, Generic2::Mode mode) {
    const int i = list_index(bucket);
    if (i >= 0) {
      snprintf(name, sizeof(name), pattern, level);
      s_generic_buckets[i] =
          std::make_unique<Generic2BucketRenderer>(name, bucket, s_generic2, mode);
      s_generic_buckets[i]->init_shaders(s_srs->shaders);
      s_generic_buckets[i]->init_textures(*pool, GameVersion::Jak3);
      s_renderers[i] = s_generic_buckets[i].get();
      generics++;
    } else {
      switch_run_logf("[dkgl] jak3: bucket %d (%s) missing from kJak3Buckets", bucket, pattern);
    }
  };
  auto add_merc = [&](int bucket, const char* pattern, int level) {
    const int i = list_index(bucket);
    if (i >= 0) {
      snprintf(name, sizeof(name), pattern, level);
      s_merc_buckets[i] = std::make_unique<Merc2BucketRenderer>(name, bucket, s_merc2);
      s_renderers[i] = s_merc_buckets[i].get();
      mercs++;
    } else {
      switch_run_logf("[dkgl] jak3: bucket %d (%s) missing from kJak3Buckets", bucket, pattern);
    }
  };
  auto lvl = [](jak3::BucketId a, jak3::BucketId b, int i) {
    return (int)a + ((int)b - (int)a) * i;
  };
  for (int l = 0; l < 10; l++) {
    add_generic(lvl(jak3::BucketId::GMERC_L0_TFRAG, jak3::BucketId::GMERC_L1_TFRAG, l),
                "gmerc-l%d-tfrag", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak3::BucketId::MERC_L0_TFRAG, jak3::BucketId::MERC_L1_TFRAG, l),
             "merc-l%d-tfrag", l);
    add_generic(lvl(jak3::BucketId::GMERC_L0_SHRUB, jak3::BucketId::GMERC_L1_SHRUB, l),
                "gmerc-l%d-shrub", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak3::BucketId::MERC_L0_SHRUB, jak3::BucketId::MERC_L1_SHRUB, l),
             "merc-l%d-shrub", l);
    add_generic(lvl(jak3::BucketId::GMERC_L0_ALPHA, jak3::BucketId::GMERC_L1_ALPHA, l),
                "gmerc-l%d-alpha", l, Generic2::Mode::NORMAL);
    add_merc(lvl(jak3::BucketId::MERC_L0_ALPHA, jak3::BucketId::MERC_L1_ALPHA, l),
             "merc-l%d-alpha", l);
    add_generic(lvl(jak3::BucketId::GMERC_L0_PRIS, jak3::BucketId::GMERC_L1_PRIS, l),
                "gmerc-l%d-pris", l, Generic2::Mode::NORMAL);
    add_generic(lvl(jak3::BucketId::GMERC2_L0_PRIS, jak3::BucketId::GMERC2_L1_PRIS, l),
                "gmerc2-l%d-pris", l, Generic2::Mode::PRIM);
    add_merc(lvl(jak3::BucketId::MERC_L0_PRIS, jak3::BucketId::MERC_L1_PRIS, l),
             "merc-l%d-pris", l);
    add_generic(lvl(jak3::BucketId::GMERC_L0_PRIS2, jak3::BucketId::GMERC_L1_PRIS2, l),
                "gmerc-l%d-pris2", l, Generic2::Mode::NORMAL);
    add_generic(lvl(jak3::BucketId::GMERC2_L0_PRIS2, jak3::BucketId::GMERC2_L1_PRIS2, l),
                "gmerc2-l%d-pris2", l, Generic2::Mode::PRIM);
    add_merc(lvl(jak3::BucketId::MERC_L0_PRIS2, jak3::BucketId::MERC_L1_PRIS2, l),
             "merc-l%d-pris2", l);
    add_generic(lvl(jak3::BucketId::GMERC_L0_WATER, jak3::BucketId::GMERC_L1_WATER, l),
                "gmerc-l%d-water", l, Generic2::Mode::NORMAL);
    add_generic(lvl(jak3::BucketId::GMERC2_L0_WATER, jak3::BucketId::GMERC2_L1_WATER, l),
                "gmerc2-l%d-water", l, Generic2::Mode::PRIM);
    add_merc(lvl(jak3::BucketId::MERC_L0_WATER, jak3::BucketId::MERC_L1_WATER, l),
             "merc-l%d-water", l);
  }
  // §7.0 D pattern: the water tfrags (GL "tfrag-l%d-water", TFragmentTreeKind::WATER).
  // jak3 folds jak2's tfrag-w bucket into the water list, so the stride family is
  // TFRAG_Ln_WATER here. no_multidraw: dkgl has no EXT_indexed_multi_draw (the GL
  // TFragment would call a null pointer), same as jak2.
  s_srs->no_multidraw = true;
  int water_tfrags = 0;
  for (int l = 0; l < 10; l++) {
    const int bucket = lvl(jak3::BucketId::TFRAG_L0_WATER, jak3::BucketId::TFRAG_L1_WATER, l);
    const int i = list_index(bucket);
    if (i >= 0) {
      snprintf(name, sizeof(name), "tfrag-l%d-water", l);
      s_water_tfrags[l] = std::make_unique<TFragment>(
          name, bucket, std::vector{tfrag3::TFragmentTreeKind::WATER}, false, l,
          &s_jak3_anim_slots);
      s_water_tfrags[l]->init_shaders(s_srs->shaders);
      s_renderers[i] = s_water_tfrags[l].get();
      water_tfrags++;
    } else {
      switch_run_logf("[dkgl] jak3: bucket %d (tfrag-l%d-water) missing from kJak3Buckets",
                      bucket, l);
    }
  }
  // §7.0 E pattern: tie masters (setup only -- the native TieDk draws NORMAL there,
  // the J3 decision) + the categories through tfrag3, the same shared draw path as
  // the §7.0 D tfrag water. jak3 has FIVE categories: NORMAL_ENVMAP gets its own
  // ETIE_Ln_TFRAG bucket. A/B flag: gk_dkgl_notie.txt.
  int tie_masters = 0, tie_cats = 0;
  if (!flag("gk_dkgl_notie.txt")) {
    const struct {
      jak3::BucketId a, b;
      const char* pattern;
      tfrag3::TieCategory cat;
    } cats[] = {
        {jak3::BucketId::ETIE_L0_TFRAG, jak3::BucketId::ETIE_L1_TFRAG, "etie-l%d-tfrag",
         tfrag3::TieCategory::NORMAL_ENVMAP},
        {jak3::BucketId::TIE_L0_ALPHA, jak3::BucketId::TIE_L1_ALPHA, "tie-t-l%d-alpha",
         tfrag3::TieCategory::TRANS},
        {jak3::BucketId::ETIE_L0_ALPHA, jak3::BucketId::ETIE_L1_ALPHA, "etie-l%d-alpha",
         tfrag3::TieCategory::TRANS_ENVMAP},
        {jak3::BucketId::TIE_L0_WATER, jak3::BucketId::TIE_L1_WATER, "tie-w-l%d-water",
         tfrag3::TieCategory::WATER},
        {jak3::BucketId::ETIE_L0_WATER, jak3::BucketId::ETIE_L1_WATER, "etie-l%d-water",
         tfrag3::TieCategory::WATER_ENVMAP},
    };
    for (int l = 0; l < 10; l++) {
      const int mb = lvl(jak3::BucketId::TIE_L0_TFRAG, jak3::BucketId::TIE_L1_TFRAG, l);
      const int mi = list_index(mb);
      if (mi < 0) {
        switch_run_logf("[dkgl] jak3: bucket %d (tie-l%d-tfrag master) missing from the table",
                        mb, l);
        continue;
      }
      snprintf(name, sizeof(name), "tie-l%d-tfrag", l);
      s_tie_masters[l] = std::make_unique<Tie3SetupOnly>(name, mb, l, &s_jak3_anim_slots,
                                                         tfrag3::TieCategory::NORMAL);
      s_tie_masters[l]->init_shaders(s_srs->shaders);
      // §7.0 E HW debug: gk_dkgl_noenvmap2.txt drops only the additive envmap second
      // pass (A/B for the jak2 266-vs-265 GPU asymmetry).
      if (flag("gk_dkgl_noenvmap2.txt")) {
        s_tie_masters[l]->set_draw_envmap_second_draw(false);
      }
      s_renderers[mi] = s_tie_masters[l].get();
      if (s_tie_census_n < (int)(sizeof(s_tie_census_idx) / sizeof(s_tie_census_idx[0]))) {
        s_tie_census_idx[s_tie_census_n++] = mi;  // §7.0 E census: master first
      }
      tie_masters++;
      for (int c = 0; c < 5; c++) {
        const int bucket = lvl(cats[c].a, cats[c].b, l);
        const int i = list_index(bucket);
        if (i < 0) {
          switch_run_logf("[dkgl] jak3: bucket %d (%s) missing from the table", bucket,
                          cats[c].pattern);
          continue;
        }
        snprintf(name, sizeof(name), cats[c].pattern, l);
        s_tie_cats[c][l] =
            std::make_unique<Tie3AnotherCategory>(name, bucket, s_tie_masters[l].get(),
                                                  cats[c].cat);
        s_renderers[i] = s_tie_cats[c][l].get();
        if (s_tie_census_n < (int)(sizeof(s_tie_census_idx) / sizeof(s_tie_census_idx[0]))) {
          s_tie_census_idx[s_tie_census_n++] = i;  // §7.0 E census: categories after
        }
        tie_cats++;
      }
    }
    switch_run_logf("[dkgl] jak3 tie categories: %d masters + %d category buckets",
                    tie_masters, tie_cats);
  }
  add_merc((int)jak3::BucketId::MERC_LCOM_TFRAG, "merc-lcom-tfrag", 0);
  add_generic((int)jak3::BucketId::GMERC_LCOM_TFRAG, "gmerc-lcom-tfrag", 0,
              Generic2::Mode::NORMAL);
  add_merc((int)jak3::BucketId::MERC_LCOM_SHRUB, "merc-lcom-shrub", 0);
  add_merc((int)jak3::BucketId::MERC_LCOM_PRIS, "merc-lcom-pris", 0);
  add_generic((int)jak3::BucketId::GMERC_LCOM_PRIS, "gmerc-lcom-pris", 0,
              Generic2::Mode::NORMAL);
  add_generic((int)jak3::BucketId::GMERC2_LCOM_PRIS, "gmerc2-lcom-pris", 0,
              Generic2::Mode::PRIM);
  add_merc((int)jak3::BucketId::MERC_LCOM_WATER, "merc-lcom-water", 0);
  // GL name is "generic2-lcom-water" on GMERC2_LCOM_WATER (PRIM) -- not a typo.
  add_generic((int)jak3::BucketId::GMERC2_LCOM_WATER, "generic2-lcom-water", 0,
              Generic2::Mode::PRIM);
  // FIX 160 (AI-assisted, Arc Wielder beam): the kJak3Buckets comment above lists
  // generic-sprite-1/2 (PRIM) + generic-sprite-3 (LIGHTNING) as running, but init never
  // registered a renderer on them -- capture_until's null check silently skipped the
  // three lists, so the lightning prim strips (lightning-bolt -> bucket 569 when
  // use-sprite-bucket? is set, e.g. gun-blue-2 / the Arc Wielder) never drew. Same
  // add_generic pattern as GL init_bucket_renderers_jak3 727-736.
  add_generic((int)jak3::BucketId::GENERIC_SPRITE_1, "generic-sprite-1", 0,
              Generic2::Mode::PRIM);
  add_generic((int)jak3::BucketId::GENERIC_SPRITE_2, "generic-sprite-2", 0,
              Generic2::Mode::PRIM);
  add_generic((int)jak3::BucketId::GENERIC_SPRITE_3, "generic-sprite-3", 0,
              Generic2::Mode::LIGHTNING);
  {
    // T128 pattern: GL registers Warp on GENERIC_WARP ("generic-warp"); its
    // FramebufferCopier goes through the dkgl overrides (FBO + texture), like the
    // jak2 warp.
    const int i = list_index((int)jak3::BucketId::GENERIC_WARP);
    if (i >= 0) {
      s_warp =
          std::make_unique<Warp>("generic-warp", (int)jak3::BucketId::GENERIC_WARP, s_generic2);
      s_warp->init_shaders(s_srs->shaders);
      s_warp->init_textures(*pool, GameVersion::Jak3);
      s_renderers[i] = s_warp.get();
    }
  }
  {
    // GL "blit" on BLIT_START. The jak3 menu backdrop copy, the §7.0 C BlitDisplays
    // pattern (blit_prev: reads last frame's image).
    const int i = list_index((int)jak3::BucketId::BLIT_START);
    if (i >= 0) {
      s_blit = std::make_unique<BlitDisplays>("blit", (int)jak3::BucketId::BLIT_START);
      s_blit->init_shaders(s_srs->shaders);
      s_blit->init_textures(*pool, GameVersion::Jak3);
      s_renderers[i] = s_blit.get();
    }
  }
  s_blackout = std::make_unique<FullScreenDraw>();  // static quad -> persistent storage
  switch_run_logf(
      "[dkgl] jak3 init ok: programs=%d buckets=%d (merc2 x%d generic2 x%d + sky,"
      " progress-hack, ocean x2, warp, blit, tfrag-w x%d) mem=%u KB persistent used=%u B",
      loaded, s_bucket_count, mercs, generics, water_tfrags, kMemBytes / 1024, s_persist.used);
  return true;
}

// §7.2 phase 1 (AI-assisted, DKGL_TODO #14): jak2 renderer set, mirroring
// OpenGLRenderer::init_bucket_renderers_jak2 bucket for bucket. Everything the existing
// dkgl program table can already run: ocean 6/310, the 40 Merc2 buckets (merc2 program; the
// anim slots stay zero until the TextureAnimator phase), 38 Generic2 + effects 315
// (LIGHTNING), sky-draw 5 + screen-filter 321 (DirectRenderer, direct_basic_textured), and
// the jak2 EyeRenderer -- not bucket driven, Merc2 reaches it through
// render_state->eye_renderer exactly like GL (m_jak2_eye_renderer).
bool init_jak2(TexturePool* pool, Loader* loader, int loaded) {
  // kJak2Buckets + the eye-capable tex buckets, sorted: capture_until walks ids in order.
  {
    auto lvl = [](jak2::BucketId a, jak2::BucketId b, int i) {
      return (int)a + ((int)b - (int)a) * i;
    };
    int n = 0;
    for (int i = 0; i < kJak2Count; i++) {
      s_jak2_ids[n++] = kJak2Buckets[i];
    }
    for (int l = 0; l < 6; l++) {
      s_jak2_ids[n++] = lvl(jak2::BucketId::TEX_L0_TFRAG, jak2::BucketId::TEX_L1_TFRAG, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TEX_L0_SHRUB, jak2::BucketId::TEX_L1_SHRUB, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TEX_L0_ALPHA, jak2::BucketId::TEX_L1_ALPHA, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TEX_L0_PRIS, jak2::BucketId::TEX_L1_PRIS, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TEX_L0_PRIS2, jak2::BucketId::TEX_L1_PRIS2, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TEX_L0_WATER, jak2::BucketId::TEX_L1_WATER, l);
    }
    for (auto b : {jak2::BucketId::TEX_LCOM_TFRAG, jak2::BucketId::TEX_LCOM_SHRUB,
                   jak2::BucketId::TEX_LCOM_PRIS, jak2::BucketId::TEX_LCOM_WATER}) {
      s_jak2_ids[n++] = (int)b;
    }
    // §7.0 E: the tie master + category buckets (stride arithmetic like GL). Must match
    // is_jak2_tie_bucket / init_jak2_foreground exactly -- the sorted walk is GL order.
    for (int l = 0; l < 6; l++) {
      s_jak2_ids[n++] = lvl(jak2::BucketId::TIE_L0_TFRAG, jak2::BucketId::TIE_L1_TFRAG, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TIE_T_L0_ALPHA, jak2::BucketId::TIE_T_L1_ALPHA, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::ETIE_T_L0_ALPHA, jak2::BucketId::ETIE_T_L1_ALPHA, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::TIE_W_L0_WATER, jak2::BucketId::TIE_W_L1_WATER, l);
      s_jak2_ids[n++] = lvl(jak2::BucketId::ETIE_W_L0_WATER, jak2::BucketId::ETIE_W_L1_WATER, l);
    }
    std::sort(s_jak2_ids, s_jak2_ids + n);
    s_bucket_ids = s_jak2_ids;
    s_bucket_count = n;
  }
  std::shared_ptr<TexturePool> pool_ref(pool, [](TexturePool*) {});
  std::shared_ptr<Loader> loader_ref(loader, [](Loader*) {});
  s_srs = std::make_unique<SharedRenderState>(pool_ref, loader_ref, g_game_version);
  // T125 (AI-assisted): the UNCHANGED GL TextureAnimator (jak2: skull gems, jak blenders).
  // Init runs after dk_loader_start loaded the GAME.fr3 common level, so the fixed-array
  // anims find their textures (GL: OpenGLRenderer constructs it with the same level).
  // Its GL calls go through the dkgl overrides (install_glad ran before init_jak2).
  // A/B flag: gk_dkgl_notexanim.txt.
  if (!flag("gk_dkgl_notexanim.txt")) {
    s_tex_anim = std::make_unique<TextureAnimator>(s_srs->shaders, s_common_level,
                                                   g_game_version);
    s_tex_anim_dummy = s_tex_anim->slots()->empty() ? 0 : s_tex_anim->slots()->front();
  }
  // T126 (AI-assisted): the UNCHANGED GL GlowRenderer (its constructor's FBO/texture/
  // renderbuffer calls go through the dkgl overrides too). A/B flag: gk_dkgl_noglow.txt.
  if (!flag("gk_dkgl_noglow.txt")) {
    s_glow = std::make_unique<GlowRenderer>();
  }
  s_sky_draw =
      std::make_unique<DirectRenderer>("sky-draw", (int)jak2::BucketId::SKY_DRAW, 1024);
  s_sky_draw->init_shaders(s_srs->shaders);
  s_sky_draw->init_textures(*pool, GameVersion::Jak2);
  s_renderers[list_index((int)jak2::BucketId::SKY_DRAW)] = s_sky_draw.get();
  s_screen_filter =
      std::make_unique<DirectRenderer>("screen-filter", (int)jak2::BucketId::SCREEN_FILTER,
                                       256);
  s_screen_filter->init_shaders(s_srs->shaders);
  s_screen_filter->init_textures(*pool, GameVersion::Jak2);
  s_renderers[list_index((int)jak2::BucketId::SCREEN_FILTER)] = s_screen_filter.get();
  s_mid_far =
      std::make_unique<OceanMidAndFar>("ocean-mid-far", (int)jak2::BucketId::OCEAN_MID_FAR);
  s_near = std::make_unique<OceanNear>("ocean-near", (int)jak2::BucketId::OCEAN_NEAR);
  s_mid_far->init_shaders(s_srs->shaders);
  s_near->init_shaders(s_srs->shaders);
  s_mid_far->init_textures(*pool, GameVersion::Jak2);
  s_near->init_textures(*pool, GameVersion::Jak2);
  s_renderers[list_index((int)jak2::BucketId::OCEAN_MID_FAR)] = s_mid_far.get();
  s_renderers[list_index((int)jak2::BucketId::OCEAN_NEAR)] = s_near.get();
  // §7.2 phase 2 (AI-assisted): jak2 shadow volumes. OpenGLRenderer registers Shadow2 twice:
  // "shadow" on bucket 195 (after the tfrag/shrub mercs, before pris) and "shadow2" on 314
  // (after particles). The second instance resets the stencil buffer in between
  // (glClearStencil + glClear(STENCIL), supported since this phase). A/B flag:
  // gk_dkgl_noshadow2.txt (same pattern as jak1's gk_dkgl_noshadow.txt).
  if (!flag("gk_dkgl_noshadow2.txt")) {
    s_shadow2_a = std::make_unique<Shadow2>("shadow", (int)jak2::BucketId::SHADOW);
    s_shadow2_a->init_shaders(s_srs->shaders);
    s_renderers[list_index((int)jak2::BucketId::SHADOW)] = s_shadow2_a.get();
    s_shadow2_b = std::make_unique<Shadow2>("shadow2", (int)jak2::BucketId::SHADOW2);
    s_shadow2_b->init_shaders(s_srs->shaders);
    s_renderers[list_index((int)jak2::BucketId::SHADOW2)] = s_shadow2_b.get();
    // User request (AI-assisted): gk_dkgl_darkshadow.txt doubles the darken amount.
    g_shadow2_darken_scale = flag("gk_dkgl_darkshadow.txt") ? 2.f : 1.f;
  }
  // §7.2 phase 2 (AI-assisted): jak2 menus/HUD late buckets. GL registers ProgressRenderer on
  // PROGRESS (loading bars on screen fbp 408 + the pause-menu minimap rendered off-screen to
  // fbp 126 and re-published to VRAM 4032), then DirectRenderers on DEBUG2 (menus + HUD text,
  // jak2's equivalent of jak1 debug 67), DEBUG_NO_ZBUF2 and DEBUG3. The native DirectDk walk
  // cannot take these (jak2 chains have no CALL head), so dkgl runs the GL renderers, exactly
  // like sky-draw / screen-filter (direct_basic / direct_basic_textured / solid_color; the
  // minimap FBO rides the eyes' framebuffer support). Upload-only neighbours (debug-no-zbuf1
  // 318, tex-all-map 319, subtitle 322) stay on the native 47-bucket sprite walk.
  // A/B flag: gk_dkgl_nomenu.txt.
  if (!flag("gk_dkgl_nomenu.txt")) {
    // AI-assisted: bucket 318 draws the boot (Dolby) logo + black box on PC; dkgl only replayed its
    // uploads. Same GL handler, uploads off (the native walk does them).
    s_debug_no_zbuf1 = std::make_unique<TextureUploadHandler>(
        "debug-no-zbuf1", (int)jak2::BucketId::DEBUG_NO_ZBUF1, nullptr, true);
    s_debug_no_zbuf1->set_fake_uploads(true);
    s_renderers[list_index((int)jak2::BucketId::DEBUG_NO_ZBUF1)] = s_debug_no_zbuf1.get();
    s_progress =
        std::make_unique<ProgressRenderer>("progress", (int)jak2::BucketId::PROGRESS, 0x1000);
    s_progress->init_shaders(s_srs->shaders);
    s_progress->init_textures(*pool, GameVersion::Jak2);
    s_renderers[list_index((int)jak2::BucketId::PROGRESS)] = s_progress.get();
    s_debug2 = std::make_unique<DirectRenderer>("debug2", (int)jak2::BucketId::DEBUG2, 0x8000);
    s_debug2->init_shaders(s_srs->shaders);
    s_debug2->init_textures(*pool, GameVersion::Jak2);
    s_renderers[list_index((int)jak2::BucketId::DEBUG2)] = s_debug2.get();
    s_debug_no_zbuf2 = std::make_unique<DirectRenderer>("debug-no-zbuf2",
                                                        (int)jak2::BucketId::DEBUG_NO_ZBUF2,
                                                        0x8000);
    s_debug_no_zbuf2->init_shaders(s_srs->shaders);
    s_debug_no_zbuf2->init_textures(*pool, GameVersion::Jak2);
    s_renderers[list_index((int)jak2::BucketId::DEBUG_NO_ZBUF2)] = s_debug_no_zbuf2.get();
    s_debug3 = std::make_unique<DirectRenderer>("debug3", (int)jak2::BucketId::DEBUG3, 0x2000);
    s_debug3->init_shaders(s_srs->shaders);
    s_debug3->init_textures(*pool, GameVersion::Jak2);
    s_renderers[list_index((int)jak2::BucketId::DEBUG3)] = s_debug3.get();
  }
  return init_jak2_foreground(pool, loaded);
}

// J2 (AI-assisted, jak3 bringup): the jak3 renderer set, mirroring
// OpenGLRenderer::init_bucket_renderers_jak3 bucket for bucket
// (docs/deko3d/jak3-bucket-census.md). Structure = init_jak2: the sorted id table
// here, the renderers the dkgl program table already runs, then the foreground half.
// Not dispatched by dk_renderer until J4 adds the Jak3 arm -- until then this is
// unreachable at runtime, like every dkgl init failure path leaves active() false.
bool init_jak3(TexturePool* pool, Loader* loader, int loaded) {
  // kJak3Buckets + the eye-capable tex ids + the per-level merc/generic/tfrag-water
  // rows + the tie ids, sorted: capture_until walks ids in order. All per-level ids
  // come from the L0/L1 enum pair (GET_BUCKET_ID_FOR_LIST), so the arithmetic cannot
  // drift from init_bucket_renderers_jak3.
  {
    auto lvl = [](jak3::BucketId a, jak3::BucketId b, int i) {
      return (int)a + ((int)b - (int)a) * i;
    };
    int n = 0;
    for (int i = 0; i < kJak3Count; i++) {
      s_jak3_ids[n++] = kJak3Buckets[i];
    }
    for (int l = 0; l < 10; l++) {
      s_jak3_ids[n++] = lvl(jak3::BucketId::TEX_L0_TFRAG, jak3::BucketId::TEX_L1_TFRAG, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TEX_L0_SHRUB, jak3::BucketId::TEX_L1_SHRUB, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TEX_L0_ALPHA, jak3::BucketId::TEX_L1_ALPHA, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TEX_L0_PRIS, jak3::BucketId::TEX_L1_PRIS, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TEX_L0_PRIS2, jak3::BucketId::TEX_L1_PRIS2, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TEX_L0_WATER, jak3::BucketId::TEX_L1_WATER, l);
    }
    for (auto b : {jak3::BucketId::TEX_LCOM_TFRAG, jak3::BucketId::TEX_LCOM_SHRUB,
                   jak3::BucketId::TEX_LCOM_PRIS, jak3::BucketId::TEX_LCOM_WATER}) {
      s_jak3_ids[n++] = (int)b;
    }
    for (auto b : {jak3::BucketId::TEX_LCOM_SKY_PRE, jak3::BucketId::TEX_LCOM_SKY_POST,
                   jak3::BucketId::TEX_SPRITE, jak3::BucketId::TEX_WARP,
                   jak3::BucketId::TEX_HUD_HUD_ALPHA, jak3::BucketId::TEX_HUD_PRIS2}) {
      s_jak3_ids[n++] = (int)b;
    }
    // the 16 per-level merc/generic rows + the water tfrag (census §3)
    for (int l = 0; l < 10; l++) {
      s_jak3_ids[n++] = lvl(jak3::BucketId::MERC_L0_TFRAG, jak3::BucketId::MERC_L1_TFRAG, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC_L0_TFRAG, jak3::BucketId::GMERC_L1_TFRAG, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::MERC_L0_SHRUB, jak3::BucketId::MERC_L1_SHRUB, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC_L0_SHRUB, jak3::BucketId::GMERC_L1_SHRUB, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::MERC_L0_ALPHA, jak3::BucketId::MERC_L1_ALPHA, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC_L0_ALPHA, jak3::BucketId::GMERC_L1_ALPHA, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::MERC_L0_PRIS, jak3::BucketId::MERC_L1_PRIS, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC_L0_PRIS, jak3::BucketId::GMERC_L1_PRIS, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC2_L0_PRIS, jak3::BucketId::GMERC2_L1_PRIS, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::MERC_L0_PRIS2, jak3::BucketId::MERC_L1_PRIS2, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC_L0_PRIS2, jak3::BucketId::GMERC_L1_PRIS2, l);
      s_jak3_ids[n++] =
          lvl(jak3::BucketId::GMERC2_L0_PRIS2, jak3::BucketId::GMERC2_L1_PRIS2, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::MERC_L0_WATER, jak3::BucketId::MERC_L1_WATER, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::GMERC_L0_WATER, jak3::BucketId::GMERC_L1_WATER, l);
      s_jak3_ids[n++] =
          lvl(jak3::BucketId::GMERC2_L0_WATER, jak3::BucketId::GMERC2_L1_WATER, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TFRAG_L0_WATER, jak3::BucketId::TFRAG_L1_WATER, l);
    }
    // §7.0 E pattern: the tie master + category ids (stride arithmetic like GL). Must
    // match is_jak3_tie_bucket / init_jak3_foreground exactly -- the sorted walk is GL
    // order.
    for (int l = 0; l < 10; l++) {
      s_jak3_ids[n++] = lvl(jak3::BucketId::TIE_L0_TFRAG, jak3::BucketId::TIE_L1_TFRAG, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::ETIE_L0_TFRAG, jak3::BucketId::ETIE_L1_TFRAG, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TIE_L0_ALPHA, jak3::BucketId::TIE_L1_ALPHA, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::ETIE_L0_ALPHA, jak3::BucketId::ETIE_L1_ALPHA, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::TIE_L0_WATER, jak3::BucketId::TIE_L1_WATER, l);
      s_jak3_ids[n++] = lvl(jak3::BucketId::ETIE_L0_WATER, jak3::BucketId::ETIE_L1_WATER, l);
    }
    if (n != kJak3TableMax) {  // census §3 guard
      switch_run_logf("[dkgl] jak3 table size %d != census %d", n, kJak3TableMax);
      return false;
    }
    std::sort(s_jak3_ids, s_jak3_ids + n);
    s_bucket_ids = s_jak3_ids;
    s_bucket_count = n;
  }
  std::shared_ptr<TexturePool> pool_ref(pool, [](TexturePool*) {});
  std::shared_ptr<Loader> loader_ref(loader, [](Loader*) {});
  s_srs = std::make_unique<SharedRenderState>(pool_ref, loader_ref, g_game_version);
  // T125 pattern: the UNCHANGED GL TextureAnimator (jak3 defs: setup_texture_anims_
  // jak3). Init runs after dk_loader_start loaded the GAME.fr3 common level, so the
  // fixed-array anims find their textures. A/B flag: gk_dkgl_notexanim.txt.
  if (!flag("gk_dkgl_notexanim.txt")) {
    s_tex_anim = std::make_unique<TextureAnimator>(s_srs->shaders, s_common_level,
                                                   g_game_version);
    s_tex_anim_dummy = s_tex_anim->slots()->empty() ? 0 : s_tex_anim->slots()->front();
  }
  // T126 pattern: the UNCHANGED GL GlowRenderer. A/B flag: gk_dkgl_noglow.txt.
  if (!flag("gk_dkgl_noglow.txt")) {
    s_glow = std::make_unique<GlowRenderer>();
  }
  // GL jak3 registers DirectRenderer "sky" on bucket 5 (1024 * 8 vertices -- the jak2
  // sky-draw pattern, bigger buffer) and "progress-hack" on bucket 7 (0x8000).
  s_sky_draw = std::make_unique<DirectRenderer>("sky", (int)jak3::BucketId::SKY, 1024 * 8);
  s_sky_draw->init_shaders(s_srs->shaders);
  s_sky_draw->init_textures(*pool, GameVersion::Jak3);
  s_renderers[list_index((int)jak3::BucketId::SKY)] = s_sky_draw.get();
  s_progress_hack = std::make_unique<DirectRenderer>(
      "progress-hack", (int)jak3::BucketId::PROGRESS_HACK, 0x8000);
  s_progress_hack->init_shaders(s_srs->shaders);
  s_progress_hack->init_textures(*pool, GameVersion::Jak3);
  s_renderers[list_index((int)jak3::BucketId::PROGRESS_HACK)] = s_progress_hack.get();
  s_mid_far =
      std::make_unique<OceanMidAndFar>("ocean-mid-far", (int)jak3::BucketId::OCEAN_MID_FAR);
  s_near = std::make_unique<OceanNear>("ocean-near", (int)jak3::BucketId::OCEAN_NEAR);
  s_mid_far->init_shaders(s_srs->shaders);
  s_near->init_shaders(s_srs->shaders);
  s_mid_far->init_textures(*pool, GameVersion::Jak3);
  s_near->init_textures(*pool, GameVersion::Jak3);
  s_renderers[list_index((int)jak3::BucketId::OCEAN_MID_FAR)] = s_mid_far.get();
  s_renderers[list_index((int)jak3::BucketId::OCEAN_NEAR)] = s_near.get();
  // §7.2 phase-2 pattern: GL registers Shadow2 three times -- "shadow" on 350,
  // "shadow2" on 572, "shadow3" on 573; the stencil resets in between. A/B flag:
  // gk_dkgl_noshadow2.txt.
  if (!flag("gk_dkgl_noshadow2.txt")) {
    s_shadow2_a = std::make_unique<Shadow2>("shadow", (int)jak3::BucketId::SHADOW);
    s_shadow2_a->init_shaders(s_srs->shaders);
    s_renderers[list_index((int)jak3::BucketId::SHADOW)] = s_shadow2_a.get();
    s_shadow2_b = std::make_unique<Shadow2>("shadow2", (int)jak3::BucketId::SHADOW2);
    s_shadow2_b->init_shaders(s_srs->shaders);
    s_renderers[list_index((int)jak3::BucketId::SHADOW2)] = s_shadow2_b.get();
    s_shadow2_c = std::make_unique<Shadow2>("shadow3", (int)jak3::BucketId::SHADOW3);
    s_shadow2_c->init_shaders(s_srs->shaders);
    s_renderers[list_index((int)jak3::BucketId::SHADOW3)] = s_shadow2_c.get();
    g_shadow2_darken_scale = flag("gk_dkgl_darkshadow.txt") ? 2.f : 1.f;
  }
  // §7.2 phase-2 pattern: the jak3 menus/HUD tail. GL registers ProgressRenderer on
  // HUD_DRAW_HUD_ALPHA / HUD_DRAW_PRIS2 / BUCKET582, then DirectRenderers on DEBUG /
  // DEBUG_NO_ZBUF2 / DEBUG_MENU. The debug trio reuses the jak2 members (one game per
  // process). debug-no-zbuf1 keeps the jak2 318 pattern: uploads faked off, the native
  // walk replays them (J3/J4 wire that walk). A/B flag: gk_dkgl_nomenu.txt.
  if (!flag("gk_dkgl_nomenu.txt")) {
    s_debug_no_zbuf1 = std::make_unique<TextureUploadHandler>(
        "debug-no-zbuf1", (int)jak3::BucketId::DEBUG_NO_ZBUF1, nullptr, true);
    s_debug_no_zbuf1->set_fake_uploads(true);
    s_renderers[list_index((int)jak3::BucketId::DEBUG_NO_ZBUF1)] = s_debug_no_zbuf1.get();
    s_hud_progress_a = std::make_unique<ProgressRenderer>(
        "hud-draw-hud-alpha", (int)jak3::BucketId::HUD_DRAW_HUD_ALPHA, 0x8000);
    s_hud_progress_a->init_shaders(s_srs->shaders);
    s_hud_progress_a->init_textures(*pool, GameVersion::Jak3);
    s_renderers[list_index((int)jak3::BucketId::HUD_DRAW_HUD_ALPHA)] = s_hud_progress_a.get();
    s_hud_progress_b = std::make_unique<ProgressRenderer>(
        "hud-draw-pris2", (int)jak3::BucketId::HUD_DRAW_PRIS2, 0x8000);
    s_hud_progress_b->init_shaders(s_srs->shaders);
    s_hud_progress_b->init_textures(*pool, GameVersion::Jak3);
    s_renderers[list_index((int)jak3::BucketId::HUD_DRAW_PRIS2)] = s_hud_progress_b.get();
    s_progress =
        std::make_unique<ProgressRenderer>("progress", (int)jak3::BucketId::BUCKET582, 0x8000);
    s_progress->init_shaders(s_srs->shaders);
    s_progress->init_textures(*pool, GameVersion::Jak3);
    s_renderers[list_index((int)jak3::BucketId::BUCKET582)] = s_progress.get();
    s_debug2 = std::make_unique<DirectRenderer>("debug", (int)jak3::BucketId::DEBUG, 0x8000);
    s_debug2->init_shaders(s_srs->shaders);
    s_debug2->init_textures(*pool, GameVersion::Jak3);
    s_renderers[list_index((int)jak3::BucketId::DEBUG)] = s_debug2.get();
    s_debug_no_zbuf2 = std::make_unique<DirectRenderer>(
        "debug-no-zbuf2", (int)jak3::BucketId::DEBUG_NO_ZBUF2, 0x8000);
    s_debug_no_zbuf2->init_shaders(s_srs->shaders);
    s_debug_no_zbuf2->init_textures(*pool, GameVersion::Jak3);
    s_renderers[list_index((int)jak3::BucketId::DEBUG_NO_ZBUF2)] = s_debug_no_zbuf2.get();
    s_debug3 = std::make_unique<DirectRenderer>("debug-menu", (int)jak3::BucketId::DEBUG_MENU,
                                                0x8000);
    s_debug3->init_shaders(s_srs->shaders);
    s_debug3->init_textures(*pool, GameVersion::Jak3);
    s_renderers[list_index((int)jak3::BucketId::DEBUG_MENU)] = s_debug3.get();
  }
  return init_jak3_foreground(pool, loaded);
}

namespace {
// FIX 124 (AI-assisted): dkgl bind seam -> TexturePool draw stamp (see
// dkgl_state.h). dk_renderer owns the pool and it outlives dkgl.
TexturePool* s_stamp_pool = nullptr;
void pool_draw_stamp(u64 gpu_id) {
  s_stamp_pool->note_draw_id(gpu_id);
}
}  // namespace

// Jak X car paint: the pool textures CarTextureRenderer renders into (dkgl_texture.cpp)
bool car_tex_size(u32 id, u32* w, u32* h) {
  u32 mips = 0, fmt = 0;
  return dktexgpu::slot_of(id) != UINT32_MAX && dktexgpu::describe(id, w, h, &mips, &fmt);
}
void car_tex_release(u32 id) {
  dktexgpu::release(id);
}

// Jak X (AI-assisted): OpenGLRenderer::init_bucket_renderers_jakx, both viewports and the
// common buckets, for everything the native passes don't draw.
bool init_jakx(TexturePool* pool, Loader* loader, int loaded) {
  using dkjakx::Kind;
  {
    int n = 0;
    memset(s_jakx_view, -1, sizeof(s_jakx_view));
    for (const auto& b : dkjakx::kDkglBuckets) {
      s_jakx_ids[n++] = b.id;
      s_jakx_view[b.id] = (int8_t)b.view;
    }
    for (int id : kJakXSideLists) {
      s_jakx_ids[n++] = id;
    }
    std::sort(s_jakx_ids, s_jakx_ids + n);
    s_bucket_ids = s_jakx_ids;
    s_bucket_count = n;
  }
  std::shared_ptr<TexturePool> pool_ref(pool, [](TexturePool*) {});
  std::shared_ptr<Loader> loader_ref(loader, [](Loader*) {});
  s_srs = std::make_unique<SharedRenderState>(pool_ref, loader_ref, g_game_version);
  s_srs->no_multidraw = true;  // dkgl has no EXT_indexed_multi_draw
  s_srs->bucket_for_vis_copy = dkjakx::kVisBucket;
  s_srs->num_vis_to_copy = dkjakx::kPrisLevels;
  // movies: made here so the fullscreen quad lands in persistent storage
  s_movie = std::make_unique<MovieRenderer>();
  s_movie_captions = std::make_unique<DirectRenderer>("movie-caption", 0, 0x4000);
  s_movie_captions->init_shaders(s_srs->shaders);

  if (!flag("gk_dkgl_notexanim.txt")) {
    s_tex_anim = std::make_unique<TextureAnimator>(s_srs->shaders, s_common_level,
                                                   g_game_version);
    s_tex_anim_dummy = s_tex_anim->slots()->empty() ? 0 : s_tex_anim->slots()->front();
  }
  const std::vector<GLuint>* anim_slots =
      s_tex_anim ? s_tex_anim->slots() : &s_jakx_no_anim_slots;
  set_anim_slots(anim_slots->data(), anim_slots->size());
  if (!flag("gk_dkgl_noglow.txt")) {
    s_glow = std::make_unique<GlowRenderer>();
  }
  s_merc2 = std::make_shared<Merc2>(s_srs->shaders, anim_slots);
  s_generic2 = std::make_shared<Generic2>(s_srs->shaders);
  s_eyes = std::make_unique<EyeRenderer>("eyes", 0);
  s_eyes->init_shaders(s_srs->shaders);
  s_eyes->init_textures(*pool, GameVersion::JakX);
  s_srs->eye_renderer = s_eyes.get();

  auto add = [&](std::unique_ptr<BucketRenderer> r) -> BucketRenderer* {
    r->init_shaders(s_srs->shaders);
    r->init_textures(*pool, GameVersion::JakX);
    s_jakx_renderers.push_back(std::move(r));
    return s_jakx_renderers.back().get();
  };
  const bool no_tie = flag("gk_dkgl_notie.txt");
  const bool car_paint = !flag("gk_dkgl_nocarpaint.txt");  // A/B: loader textures unpainted
  if (car_paint) {
    static const ForeignTexHooks kCarTexHooks{car_tex_size, car_tex_release};
    set_foreign_tex_hooks(&kCarTexHooks);
  }
  // tie masters first: the categories of a level need theirs
  // per level and viewport: the second viewport's categories use its own master's culling
  auto slot_of = [](const dkjakx::DkglBucket& b) {
    return b.level + (b.view == 1 ? dkjakx::kLevels : 0);
  };
  Tie3* masters[kLevelSlots] = {};
  for (const auto& b : dkjakx::kDkglBuckets) {
    if (b.kind == Kind::TieMaster && !no_tie) {
      auto m = std::make_unique<Tie3SetupOnly>(dkjakx::kBucketNames[b.id], b.id, b.level,
                                               anim_slots);
      m->init_shaders(s_srs->shaders);
      masters[slot_of(b)] = m.get();
      s_tie_masters[slot_of(b)] = std::move(m);
      s_renderers[list_index(b.id)] = masters[slot_of(b)];
    }
  }
  // these two live in one variable each: a second bucket would free the first one's renderer
  static_assert(dkjakx::count_kind(Kind::Blit) == 1 &&
                dkjakx::count_kind(Kind::OceanMidFar) == 1);
  VisDataHandler* vis = nullptr;
  for (const auto& b : dkjakx::kDkglBuckets) {
    const char* name = dkjakx::kBucketNames[b.id];
    const int i = list_index(b.id);
    switch (b.kind) {
      case Kind::Vis: {
        auto r = std::make_unique<VisDataHandler>(name, b.id);
        vis = r.get();
        s_renderers[i] = add(std::move(r));
        break;
      }
      case Kind::Blit:
        s_blit = std::make_unique<BlitDisplays>(name, b.id);
        s_blit->init_shaders(s_srs->shaders);
        s_blit->init_textures(*pool, GameVersion::JakX);
        s_renderers[i] = s_blit.get();
        break;
      case Kind::Sky:
        s_renderers[i] = add(std::make_unique<SkyViewportRenderer>(name, b.id, 1024 * 8));
        break;
      case Kind::OceanMidFar:
        s_mid_far = std::make_unique<OceanMidAndFar>(name, b.id);
        s_mid_far->init_shaders(s_srs->shaders);
        s_mid_far->init_textures(*pool, GameVersion::JakX);
        s_renderers[i] = s_mid_far.get();
        break;
      case Kind::OceanNear:
        // one per viewport: a single s_near would free the first one while the list still uses it
        s_renderers[i] = add(std::make_unique<OceanNear>(name, b.id));
        break;
      case Kind::TieMaster:
        break;  // above
      case Kind::TieTrans:
      case Kind::TieTransEnvmap:
      case Kind::TieWater:
      case Kind::TieWaterEnvmap: {
        const int at = slot_of(b);
        if (!masters[at]) {
          break;
        }
        const int c = (int)b.kind - (int)Kind::TieTrans;
        const tfrag3::TieCategory cats[4] = {
            tfrag3::TieCategory::TRANS, tfrag3::TieCategory::TRANS_ENVMAP,
            tfrag3::TieCategory::WATER, tfrag3::TieCategory::WATER_ENVMAP};
        s_tie_cats[c][at] =
            std::make_unique<Tie3AnotherCategory>(name, b.id, masters[at], cats[c]);
        s_renderers[i] = s_tie_cats[c][at].get();
        break;
      }
      case Kind::TfragWater: {
        const int at = slot_of(b);
        s_water_tfrags[at] = std::make_unique<TFragment>(
            name, b.id, std::vector{tfrag3::TFragmentTreeKind::WATER}, false, b.level,
            anim_slots);
        s_water_tfrags[at]->init_shaders(s_srs->shaders);
        s_renderers[i] = s_water_tfrags[at].get();
        break;
      }
      case Kind::Merc:
        s_merc_buckets[i] = std::make_unique<Merc2BucketRenderer>(name, b.id, s_merc2);
        s_renderers[i] = s_merc_buckets[i].get();
        break;
      case Kind::Generic:
      case Kind::GenericPrim:
        s_generic_buckets[i] = std::make_unique<Generic2BucketRenderer>(
            name, b.id, s_generic2,
            b.kind == Kind::Generic ? Generic2::Mode::NORMAL : Generic2::Mode::PRIM);
        s_generic_buckets[i]->init_textures(*pool, GameVersion::JakX);
        s_renderers[i] = s_generic_buckets[i].get();
        break;
      case Kind::Shadow:
        s_renderers[i] = add(std::make_unique<Shadow2>(name, b.id));
        break;
      case Kind::Warp:
        s_renderers[i] = add(std::make_unique<Warp>(name, b.id, s_generic2));
        break;
      case Kind::TexEyes:
      case Kind::TexCar:
      case Kind::TexDirect: {
        // GL's TextureUploadHandler. The native walk (SpriteDk) already replayed the uploads
        // and ran the texture animator; this draws the eyes, the direct data and the car
        // paint (into dkgl shadow textures, see set_foreign_tex_hooks).
        auto r = std::make_unique<TextureUploadHandler>(
            name, b.id, nullptr, b.kind == Kind::TexDirect,
            car_paint && b.kind == Kind::TexCar);
        r->set_fake_uploads(true);
        s_renderers[i] = add(std::move(r));
        s_eye_list[i] = b.kind != Kind::TexDirect;
        break;
      }
      case Kind::MotionBlur:
        s_renderers[i] = add(std::make_unique<SkipRenderer>(name, b.id));
        break;
      case Kind::Direct:
        s_renderers[i] = add(std::make_unique<DirectRenderer>(name, b.id, 0x8000));
        break;
    }
  }
  // GL switches the camera and draw region per viewport through this; a no-op with one.
  // run_bucket calls it for the VP0/VP1 buckets, sky and far ocean call it themselves.
  s_srs->select_viewport = [vis](int viewport) { vis->select_viewport(s_srs.get(), viewport); };
  s_blackout = std::make_unique<FullScreenDraw>();
  switch_run_logf(
      "[dkgl] jakx init ok: programs=%d buckets=%d mem=%u KB persistent used=%u B; car paint %s",
      loaded, s_bucket_count, kMemBytes / 1024, s_persist.used, car_paint ? "on" : "off");
  return true;
}

// Jak X (AI-assisted): one log line per bucket that has data and is drawn by nobody (a table
// bucket left without a renderer). Buckets the GL renderer skips too are not listed
// (test/test_dk_jakx_buckets.cpp keeps that set closed).
void jakx_log_undrawn(const void* chain_data, u32 buckets_base) {
  static bool s_done[(int)jakx::BucketId::MAX_BUCKETS] = {};
  for (int id = 0; id < (int)jakx::BucketId::MAX_BUCKETS; id++) {
    if (s_done[id]) {
      continue;
    }
    const char* name = dkjakx::kBucketNames[id];
    const int i = list_index(id);
    if (i < 0 || s_renderers[i]) {
      continue;
    }
    const u32 slot = buckets_base + 16 * (u32)id;
    if (!bucket_chain_inert(chain_data, slot, slot + 16)) {
      s_done[id] = true;
      switch_run_logf("[dkgl] jakx: bucket %d %s has data and is not drawn (no renderer)", id,
                      name);
    }
  }
}

bool init(TexturePool* pool, Loader* loader) {
  if (s_active) {
    return true;
  }
  if (g_game_version != GameVersion::Jak1 && g_game_version != GameVersion::Jak2 &&
      g_game_version != GameVersion::Jak3 && g_game_version != GameVersion::JakX) {
    return false;
  }
  if (flag("gk_dkocean_native.txt")) {
    switch_run_logf("[dkgl] gk_dkocean_native.txt: native dk ocean kept");
    return false;
  }
  if (!pool || !loader || !dkdev::is_up() || !dktexgpu::active()) {
    switch_run_logf("[dkgl] init skipped: dk device/texture store/pool not up");
    return false;
  }
  // ShaderLibrary reads every GL shader file (content unused: identity = name hint, behavior
  // = the embedded dksh); without the folder on the SD it dies before that matters.
  if (!fs::exists(file_util::get_file_path({Shader::shader_folder, "ocean_common.vert"}))) {
    switch_run_logf("[dkgl] init skipped: GL shader folder missing on SD (re-run sd-sync)");
    return false;
  }

  DkDevice dev = dkdev::device_handle();
  DkMemBlockMaker mm;
  dkMemBlockMakerDefaults(&mm, dev, (kMemBytes + DK_MEMBLOCK_ALIGNMENT - 1) &
                                        ~(DK_MEMBLOCK_ALIGNMENT - 1));
  mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
  s_mem = dkMemBlockCreate(&mm);
  dkMemBlockMakerDefaults(&mm, dev, kCodeBytes);
  mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
  s_code = dkMemBlockCreate(&mm);
  if (!s_mem || !s_code) {
    switch_run_logf("[dkgl] init failed: memblocks (%u KB + %u KB)", kMemBytes / 1024,
                    kCodeBytes / 1024);
    return false;
  }
  s_cpu = (u8*)dkMemBlockGetCpuAddr(s_mem);
  s_gpu = dkMemBlockGetGpuAddr(s_mem);
  for (u32 i = 0; i < kSlots; ++i) {
    const u32 base = i * kSlotBytes;
    s_data[i] = Ring{base + kCmdBytes + kCmdSpareBytes, kDataBytes, 0, 0, 0};
    s_ubo[i] = Ring{base + kCmdBytes + kCmdSpareBytes + kDataBytes, kUboBytes, 0, 0, 0};
  }
  s_persist = Ring{kSlots * kSlotBytes, kPersistBytes, 0, 0, 0};
  DkCmdBufMaker cm;
  dkCmdBufMakerDefaults(&cm, dev);
  cm.cbAddMem = cmd_add_mem;
  s_cb = dkCmdBufCreate(&cm);

  u32 code_off = 0;
  int loaded = 0;
  if (g_game_version != GameVersion::Jak1) {
    // J2: the y-scale vert blobs are shared jak2/jak3 (only jak1 differs), so the
    // swap runs for every non-jak1 game.
    use_jak2_verts();
  }
  int wanted = 0;
  for (auto& p : s_programs) {
    if (p.jakx_only && g_game_version != GameVersion::JakX) {
      continue;
    }
    wanted++;
    p.ok = load_shader(&p.vsh, p.vert, p.vert_size, &code_off) &&
           load_shader(&p.fsh, p.frag, p.frag_size, &code_off);
    loaded += p.ok ? 1 : 0;
    if (!p.ok) {
      switch_run_logf("[dkgl] shader %s failed to load", p.name);
    }
  }
  if (loaded != wanted) {
    return false;
  }

  // GL side: the glad overrides (after the census stubs), the emitter, then the unchanged
  // GL objects. Outside a frame, glBufferData goes to persistent storage.
  install_glad();
  // #19: decide before ShaderLibrary links the programs (SharedRenderState below)
  // jak x has no native MercDk: dkgl is the only merc.
  s_merc_native = g_game_version != GameVersion::JakX &&
                  (flag("gk_dkgl_nativemerc.txt") || flag("gk_dkgl_noemerc.txt"));
  dktexgpu::set_desc_invalidate(!flag("gk_dk_nodescinval.txt"));  // FIX 159 A/B
  switch_run_logf("[dk] FIX 159 descriptor-cache invalidate %s",
                  dktexgpu::desc_invalidate_flags() ? "ON" : "OFF (gk_dk_nodescinval.txt)");
  force_program_inert(s_merc_native ? "merc2" : nullptr);
  set_emitter(&s_emitter);
  set_external_buffer_lookup(loader_buffer);
  // FIX 124 (AI-assisted): dkgl binds raw pool ids with no tbp lookup; give
  // the pool a stamp hook so recently drawn pages defer their unload
  // (black-wall / white-box-Jak guard, see the TexturePool.h FIX 124 block).
  s_stamp_pool = pool;
  set_pool_draw_stamp_hook(&pool_draw_stamp);
  frame_end();
  // dk_renderer owns the pool and loader (unique_ptr); SharedRenderState wants shared_ptr.
  if (g_game_version == GameVersion::JakX) {
    if (!init_jakx(pool, loader, loaded)) {
      return false;
    }
    s_active = true;
    return true;
  }
  if (g_game_version == GameVersion::Jak2) {
    // §7.2 phase 1 (AI-assisted): jak2 renderer set; everything above (memblocks, programs,
    // glad overrides) is game-agnostic. A failure here leaves active() false, so the caller
    // keeps running without dkgl world passes (same contract as the jak1 ocean fallback).
    if (!init_jak2(pool, loader, loaded)) {
      return false;
    }
    s_active = true;
    return true;
  }
  if (g_game_version == GameVersion::Jak3) {
    // J2 (AI-assisted, jak3 bringup): the jak3 renderer set -- same contract as the
    // jak2 arm above. dk_renderer.cpp only calls dkgl::init from its Jak1/Jak2
    // branches today, so this is unreachable until J4 adds the Jak3 dispatch +
    // record path; landing it early keeps the bucket table testable on PC builds.
    if (!init_jak3(pool, loader, loaded)) {
      return false;
    }
    s_active = true;
    return true;
  }
  std::shared_ptr<TexturePool> pool_ref(pool, [](TexturePool*) {});
  std::shared_ptr<Loader> loader_ref(loader, [](Loader*) {});
  s_srs = std::make_unique<SharedRenderState>(pool_ref, loader_ref, GameVersion::Jak1);
  // OpenGLRenderer.cpp jak1: bucket 4 "ocean-mid-far", bucket 63 "ocean-near".
  s_mid_far = std::make_unique<OceanMidAndFar>("ocean-mid-far", 4);
  s_near = std::make_unique<OceanNear>("ocean-near", 63);
  s_mid_far->init_shaders(s_srs->shaders);
  s_near->init_shaders(s_srs->shaders);
  s_mid_far->init_textures(*pool, GameVersion::Jak1);
  s_near->init_textures(*pool, GameVersion::Jak1);
  s_renderers[list_index(4)] = s_mid_far.get();
  s_renderers[list_index(63)] = s_near.get();
  // T111: one shared Generic2, ten bucket renderers (names as OpenGLRenderer registers them)
  if (!flag("gk_dkgl_nogeneric.txt")) {
    s_generic2 = std::make_shared<Generic2>(s_srs->shaders);
    const struct {
      int bucket;
      const char* name;
    } kGeneric[] = {{11, "l0-tfrag-generic"},    {18, "l1-tfrag-generic"},
                    {24, "l0-shrub-generic"},    {30, "l1-shrub-generic"},
                    {46, "common-alpha-generic"}, {50, "l0-pris-generic"},
                    {53, "l1-pris-generic"},     {56, "common-pris-generic"},
                    {59, "l0-water-generic"},    {62, "l1-water-generic"}};
    for (const auto& g : kGeneric) {
      const int i = list_index(g.bucket);
      s_generic_buckets[i] = std::make_unique<Generic2BucketRenderer>(
          g.name, g.bucket, s_generic2, Generic2::Mode::NORMAL);
      s_generic_buckets[i]->init_shaders(s_srs->shaders);
      s_generic_buckets[i]->init_textures(*pool, GameVersion::Jak1);
      s_renderers[i] = s_generic_buckets[i].get();
    }
  }
  // T113 shadow (bucket 47) + T112 depth-cue (bucket 64), OpenGLRenderer.cpp jak1 names.
  // Opt-out flags for hardware A/B: gk_dkgl_noshadow.txt / gk_dkgl_nodepthcue.txt.
  if (!flag("gk_dkgl_noshadow.txt")) {
    s_shadow = std::make_unique<ShadowRenderer>("shadow", 47);
    s_renderers[list_index(47)] = s_shadow.get();
  }
  if (!flag("gk_dkgl_nodepthcue.txt")) {
    s_depth_cue = std::make_unique<DepthCue>("depth-cue", 64);
    s_renderers[list_index(64)] = s_depth_cue.get();
  }
  // TODO #5 / #19: GL Merc2 for characters + shine. A/B flags: gk_dkgl_nativemerc.txt (native
  // characters, dkgl shine), gk_dkgl_noemerc.txt (native characters, no shine).
  if (!flag("gk_dkgl_noemerc.txt")) {
    s_merc2 = std::make_shared<Merc2>(s_srs->shaders, &s_no_anim_slots);
    if (!s_merc_native && !flag("gk_dkgl_nativeeyes.txt")) {
      // #19: eyes as in GL -- EyeRenderer renders them in bucket 54, Merc2 finds them through
      // render_state->eye_renderer (same lookup as the PC port)
      s_eyes = std::make_unique<EyeRenderer>("common-pris-eyes", 54);
      s_eyes->init_shaders(s_srs->shaders);
      s_eyes->init_textures(*pool, GameVersion::Jak1);
      s_renderers[list_index(54)] = s_eyes.get();
      s_srs->eye_renderer = s_eyes.get();
      // #19: level NPC eyes live in the pris-tex buckets (see PrisTexEyes)
      s_pris_tex_eyes[0] = std::make_unique<PrisTexEyes>("l0-pris-tex-eyes", 48);
      s_pris_tex_eyes[1] = std::make_unique<PrisTexEyes>("l1-pris-tex-eyes", 51);
      s_renderers[list_index(48)] = s_pris_tex_eyes[0].get();
      s_renderers[list_index(51)] = s_pris_tex_eyes[1].get();
      for (int b : {48, 51, 54}) {
        s_eye_list[list_index(b)] = true;
      }
      // #19 (AI-assisted): gated hardware probe, see the s_eyeprobe_* comment at the top
      s_eyeprobe_on = flag("gk_dkgl_eyeprobe.txt");
      if (s_eyeprobe_on) {
        switch_run_logf("[dkgl] eye probe on (gk_dkgl_eyeprobe.txt)");
      }
    } else {
      // the native deko3d eye pass renders them, Merc2 samples its targets
      g_merc2_eye_tex_lookup = [](u32 eye_id) -> u32 { return dkeye::eye_tex_id((u8)eye_id); };
    }
    const struct {
      int bucket;
      const char* name;
    } kMerc[] = {{10, "l0-tfrag-merc"},    {17, "l1-tfrag-merc"},    {45, "common-alpha-merc"},
                 {49, "l0-pris-merc"},     {52, "l1-pris-merc"},     {55, "common-pris-merc"},
                 {58, "l0-water-merc"},    {61, "l1-water-merc"}};
    for (const auto& m : kMerc) {
      const int i = list_index(m.bucket);
      s_merc_buckets[i] = std::make_unique<Merc2BucketRenderer>(m.name, m.bucket, s_merc2);
      s_renderers[i] = s_merc_buckets[i].get();
    }
  }
  s_blackout = std::make_unique<FullScreenDraw>();  // static quad -> persistent storage
  s_active = true;
  switch_run_logf(
      "[dkgl] init ok: programs=%d buckets=4,63%s%s%s%s%s mem=%u KB persistent used=%u B", loaded,
      s_generic2 ? " + generic x10" : "", s_shadow ? " + shadow 47" : "",
      s_depth_cue ? " + depth-cue 64" : "",
      !s_merc2 ? "" : (s_merc_native ? " + emerc x8 (native merc)" : " + merc2+emerc x8"),
      s_eyes ? " + eyes 54" : "",
      kMemBytes / 1024,
      s_persist.used);
  return true;
}

void capture_frame(const void* chain_data, u32 chain_offset) {
  if (capture_begin(chain_data, chain_offset)) {
    capture_end();
  }
}

bool capture_begin(const void* chain_data, u32 chain_offset) {
  s_cap_open = false;
  if (!s_active) {
    return false;
  }
  // FIX 138 (AI-assisted): one-time A/B flag check. gk_dkgl_copyback.txt enables the
  // BlitDisplays end-of-frame effects (do_copy_back / apply_color_filter, captured into
  // kCopyBackList / the HUD tex bucket). Absent = the pendings are never consumed, the
  // exact pre-FIX-138 behavior. The probe global also arms BlitDisplays' one-shot usage
  // logs, which work either way (bucket 3 runs through dkgl in all cases).
  static bool s_copyback_checked = false;
  if (!s_copyback_checked) {
    s_copyback_checked = true;
    // jak x: GL always applies the end-of-frame effects (color filter, copy back)
    s_copyback_on = g_game_version == GameVersion::JakX || flag("gk_dkgl_copyback.txt");
    g_dkgl_copyprobe = true;
    switch_run_logf("[dkgl] copyback %s (gk_dkgl_copyback.txt)",
                    s_copyback_on ? "ON" : "off");
    g_no_ubo_reuse = flag("gk_dkgl_nouboreuse.txt");
    switch_run_logf("[dkgl] ubo reuse %s (gk_dkgl_nouboreuse.txt)",
                    g_no_ubo_reuse ? "OFF" : "on");
  }
  // Like OpenGLRenderer's per-frame m_render_state.frame_idx++ (AI-assisted). Tie3's
  // render_from_another only draws when its master ran THIS frame; with frame_idx stuck,
  // the TRANS/WATER category buckets drew with a master's stale level pointers after the
  // level unloaded (HW crash 2026-11-15 at Kor, Tie3.cpp glBindTexture).
  if (s_srs) {
    s_srs->frame_idx++;
  }
  if (s_src_probe_frames > 0) {
    s_src_probe_frames--;  // #19: run_gpu may log source misses while this is nonzero
  }
  s_slot = (u32)(s_captures % kSlots);
  if (s_fence_armed[s_slot]) {
    // the last frame that called this slot's lists must be done before they are rewritten
    if (dkFenceWait(&s_fence[s_slot], 100'000'000) != DkResult_Success) {
      switch_run_logf("[dkgl] slot %u fence wait timed out: frame skipped", s_slot);
      for (auto& l : s_lists) {
        l.valid = false;
      }
      return false;
    }
    s_fence_armed[s_slot] = false;
  }
  s_data[s_slot].used = 0;
  s_ubo[s_slot].used = 0;
  ++s_ubo_gen;
  s_spare_used = false;
  s_cap_overflows_before = s_cmd_overflows;
  dkCmdBufClear(s_cb);
  dkCmdBufAddMemory(s_cb, s_mem, s_slot * kSlotBytes, kCmdBytes);

  // OpenGLRenderer::dispatch_buckets_jak1: CALL to the default-regs chain, then the buckets.
  // jak2 (§7.2 HW debug 2026-11-01): dispatch_buckets_jak2 reads "buckets_base =
  // dma.current_tag_offset(); // starts at 0 in jak 2" -- there is NO CALL head and no
  // default-regs chain, so the bucket table starts at the chain offset itself. The old
  // CALL-only check made every jak2 capture_begin return false: black screen, zero draws,
  // no [dkgl] census, while the engine and loader ran fine (see gk_run_log 2026-10-31).
  // J4 (jak3): dispatch_buckets_jak3 reads the SAME "starts at 0 in jak 2" line (both
  // gen-2 chains have no CALL head), so the head check is jak1-only -- `!= Jak2` would
  // have rejected every jak3 capture with the exact 2026-10-31 failure mode.
  const bool head_call = g_game_version == GameVersion::Jak1;
  DmaFollower d(chain_data, chain_offset);
  if (head_call && d.current_tag().kind != DmaTag::Kind::CALL) {
    return false;
  }
  const u32 buckets_base = d.current_tag_offset() + (head_call ? 16 : 0);
  if (head_call) {
    d.read_and_advance();
    s_srs->default_regs_buffer = d.current_tag_offset();
    if (d.current_tag().kind == DmaTag::Kind::CNT) {
      auto regs = d.read_and_advance();
      if (regs.size_bytes > 148) {
        memcpy(s_srs->fog_color.data(), regs.data + 144, 4);
      }
    }
  } else if (g_game_version == GameVersion::JakX) {
    // GL setup_frame + dispatch_buckets_jakx: VisDataHandler (bucket 2) then fills the vis,
    // fog colour and camera for this frame.
    s_srs->default_regs_buffer = 0;
    s_srs->reset();
    s_srs->current_viewport = -1;
    s_srs->num_viewports = 1;
  } else {
    s_srs->default_regs_buffer = 0;  // GL jak2 never sets one
    // FIX 156 (AI-assisted, jak3 HW 2026-11-23: distant wasteland cars/grass solid black):
    // gen-2 fog colour comes from GL VisDataHandler (bucket 2, vif0 of each vis packet, last
    // wins). That bucket is native-only (census §2), so dkgl Merc2/Generic2 kept the
    // {0,0,0,0} default and fogged far objects to black. Same walk as VisDataHandler::render.
    // A/B: sdmc:/gk_dkgl_nofog.txt restores the old black fog.
    static const bool s_fog_off = flag("gk_dkgl_nofog.txt");
    const bool is_jak2 = g_game_version == GameVersion::Jak2;
    const int vis_bucket =
        is_jak2 ? (int)jak2::BucketId::BUCKET_2 : (int)jak3::BucketId::BUCKET_2;
    const int levels = is_jak2 ? jak2::LEVEL_MAX : jak3::LEVEL_MAX;
    const u32 vis_end = buckets_base + 16 * (vis_bucket + 1);
    DmaFollower v(chain_data, buckets_base + 16 * vis_bucket);
    v.read_and_advance();  // the bucket's own start tag
    for (int i = 0; !s_fog_off && i < levels && !v.ended() && v.current_tag_offset() != vis_end;
         i++) {
      auto p = v.read_and_advance();
      const u32 vif0 = p.vif0();
      memcpy(s_srs->fog_color.data(), &vif0, 4);
      if (p.vifcode1().kind != VifCode::Kind::PC_PORT || v.ended()) {
        break;
      }
      v.read_and_advance();  // size-0 terminator after every vis packet
    }
  }
  s_srs->buckets_base = buckets_base;
  s_srs->ee_main_memory = (void*)chain_data;
  // T112: DepthCue sizes its textures and the frame blit from these. FBO 0 = the dk frame.
  s_srs->render_fb = 0;
  s_srs->stencil_dirty = false;  // §7.2 phase 2: GL resets it per frame (OpenGLRenderer.cpp)
  s_srs->draw_offset_x = 0;
  s_srs->draw_offset_y = 0;
  s_srs->draw_region_w = s_fb_w;
  s_srs->draw_region_h = s_fb_h;
  // T126: GlowRenderer sizes its probe depth texture / depth blit from these
  s_srs->render_fb_x = 0;
  s_srs->render_fb_y = 0;
  s_srs->render_fb_w = s_fb_w;
  s_srs->render_fb_h = s_fb_h;

  s_recording = true;
  s_sky_menu_entry = false;  // FIX 135: one-shot per frame (set by bucket 3, read by sky)
  frame_begin();
  s_cap_open = true;
  s_cap_chain = chain_data;
  s_cap_base = buckets_base;
  s_cap_next = 0;
  if (g_game_version == GameVersion::JakX && !s_movie_capture) {
    jakx_log_undrawn(chain_data, buckets_base);  // a movie frame has no bucket table
  }
  // T125: the tex-anim list is per capture. No dispatch this frame -> record_tex_anim()
  // must not replay the previous frame's segments (skull gems would lag one frame).
  s_tex_anim_frame = false;
  const int tex_anim_idx = list_index(kTexAnimList);
  if (tex_anim_idx >= 0) {
    s_lists[tex_anim_idx].segs.clear();
    s_lists[tex_anim_idx].valid = false;
  }
  s_glow_frame = false;  // T126: same per-capture rule for the glow list
  const int glow_idx = list_index(kGlowList);
  if (glow_idx >= 0) {
    s_lists[glow_idx].segs.clear();
    s_lists[glow_idx].valid = false;
  }
  s_distort_frame = false;  // T127: same per-capture rule for the distort list
  s_distort_armed = false;
  const int distort_idx = list_index(kDistortList);
  if (distort_idx >= 0) {
    s_lists[distort_idx].segs.clear();
    s_lists[distort_idx].valid = false;
  }
  return true;
}

void capture_until(int bucket) {
  if (!s_cap_open) {
    return;
  }
  // #16/#19 (AI-assisted): runs the dkgl buckets below `bucket`. Called from the texture
  // upload replay, so each GL renderer looks textures up in VRAM as GL would see it there.
  while (s_cap_next < s_bucket_count && s_bucket_ids[s_cap_next] < bucket) {
    const int i = s_cap_next++;
    if (s_renderers[i]) {
      const auto t0 = std::chrono::steady_clock::now();
      run_bucket(s_renderers[i], s_cap_chain, s_cap_base, s_bucket_ids[i], i);
      s_cap_cpu_ms[i] +=
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
              .count();
      if (s_eye_list[i]) {
        s_eye_draws += s_lists[i].draws;
      }
    }
  }
}

// T125 (AI-assisted): TextureAnimator dispatch. Called from the SpriteDk tex-bucket walk
// (PC_PORT imm-12), i.e. INSIDE capture_begin/capture_end while the chain is still valid --
// same contract as GL TextureUploadHandler::render handing over to the animator. Each
// dispatch opens a segment on the kTexAnimList (first one per frame resets the list), runs
// the animator's GL calls through the dkgl emitter, then closes it. record_tex_anim()
// calls the finished lists right before the native sprite bucket 313 draws, so the pool
// textures the animator published are composited before the sprites sample them.
TextureAnimator* texture_animator() {
  return s_tex_anim.get();
}
bool tex_anim_begin() {
  if (!s_active || !s_cap_open || !s_tex_anim) {
    return false;
  }
  const int idx = list_index(kTexAnimList);
  if (idx < 0) {
    return false;
  }
  if (!s_tex_anim_frame) {
    s_lists[idx].segs.clear();
    s_lists[idx].valid = false;
    s_tex_anim_frame = true;
  }
  s_cur_bucket = idx;
  begin_bucket();
  s_emitter.bucket_start();
  // same prologue as run_bucket: GL default viewport, FBO 0, clean colour mask
  viewport(0, 0, s_fb_w, s_fb_h);
  if (bound_framebuffer() != 0) {
    bind_framebuffer(0);
  }
  pending_target_consumed();
  s_color_mask = DkColorMask_RGBA;
  open_segment(true);
  if (g_game_version == GameVersion::JakX) {
    // jak x draws effects from the frame itself (GL TextureUploadHandler::render does this)
    s_tex_anim->set_render_fb(s_srs->render_fb, s_srs->render_fb_w, s_srs->render_fb_h);
  }
  return true;
}
void tex_anim_end() {
  const int idx = list_index(kTexAnimList);
  if (!s_tex_anim_frame || idx < 0 || s_cur_bucket != idx) {
    return;
  }
  restore_bucket_end_state();  // no colour-mask leaks into the native passes
  close_segment();
  s_lists[idx].valid = true;
  s_tex_anim_dispatches++;
  merge_tex_anim_slots();
  s_cur_bucket = -1;
}
bool record_side_list(int list) {
  s_side_list_call = true;
  const bool ok = record_bucket(list);
  s_side_list_call = false;
  return ok;
}
bool record_tex_anim() {
  return record_side_list(kTexAnimList);
}

// T126 (AI-assisted): GlowRenderer dispatch. Called from the SpriteDk sprite-bucket walk
// (after the HUD's nop/flushe packet) inside capture_begin/capture_end. One list per frame.
bool glow_begin() {
  if (!s_active || !s_cap_open || !s_glow || s_glow_frame) {
    return false;
  }
  const int idx = list_index(kGlowList);
  if (idx < 0) {
    return false;
  }
  // the probe samples the frame depth: alias it once (the image is made once at device init)
  if (s_frame_depth_alias == 0) {
    s_frame_depth_alias =
        dktexgpu::alias_external_image(0, dkdev::frame_depth_image(), s_fb_w, s_fb_h);
    if (s_frame_depth_alias == 0) {
      switch_run_logf("[dkgl] glow: no frame depth alias, glow disabled");
      s_glow.reset();
      return false;
    }
    set_frame_depth_tex(s_frame_depth_alias);
  }
  s_lists[idx].segs.clear();
  s_lists[idx].valid = false;
  s_glow_frame = true;
  s_cur_bucket = idx;
  begin_bucket();
  s_emitter.bucket_start();
  viewport(0, 0, s_fb_w, s_fb_h);
  if (bound_framebuffer() != 0) {
    bind_framebuffer(0);
  }
  pending_target_consumed();
  s_color_mask = DkColorMask_RGBA;
  open_segment(true);
  return true;
}

// GL Sprite3::glow_dma_and_draw, with its ASSERTs turned into soft checks (a bad shape stops
// the glow section, never the frame). Same order: GL render_jak2 sets this blend first.
void glow_dma(DmaFollower& dma) {
  if (!s_glow) {
    return;
  }
  enable(gl::BLEND);
  blend_func(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
  auto consts_xfer = dma.read_and_advance();
  if (consts_xfer.size_bytes != sizeof(SpriteGlowConsts)) {
    return;  // no glow this frame (GL returns here too)
  }
  SpriteGlowConsts consts;
  memcpy(&consts, consts_xfer.data, sizeof(SpriteGlowConsts));
  auto templ_1 = dma.read_and_advance();
  auto templ_2 = dma.read_and_advance();
  auto bo = dma.read_and_advance();
  auto flushe = dma.read_and_advance();
  const u32 templ_qwc = g_game_version == GameVersion::JakX ? 0x55 : 0x54;
  if (templ_1.size_bytes != 16 * templ_qwc || templ_2.size_bytes != 16 * templ_qwc ||
      bo.size_bytes != 0 || flushe.size_bytes != 0) {
    s_glow_bad++;
    return;
  }
  ProfilerNode node("glow");
  ScopedProfilerNode prof(&node);
  auto is_nop_pad = [](const DmaTransfer& x) {
    return x.size_bytes == 0 && x.vifcode0().kind == VifCode::Kind::NOP &&
           x.vifcode1().kind == VifCode::Kind::NOP;
  };
  auto control_xfer = dma.read_and_advance();
  for (int guard = 0; guard < 100000 && is_nop_pad(control_xfer) && !dma.ended(); guard++) {
    control_xfer = dma.read_and_advance();
  }
  for (int guard = 0; guard < 100000 && control_xfer.size_bytes == 16 && !dma.ended();
       guard++) {
    auto vecdata_xfer = dma.read_and_advance();
    auto shader_xfer = dma.read_and_advance();
    dma.read_and_advance();  // call
    u32 num_sprites;
    memcpy(&num_sprites, control_xfer.data, 4);
    if (num_sprites != 1 || vecdata_xfer.size_bytes != 4 * 16 ||
        shader_xfer.size_bytes != 5 * 16) {
      s_glow_bad++;
      break;
    }
    if (s_glow->at_max_capacity()) {
      s_glow->flush(s_srs.get(), prof);
    }
    auto* out = s_glow->alloc_sprite();
    if (!glow_math(&consts, s_glow->new_mode, vecdata_xfer.data, shader_xfer.data, out)) {
      s_glow->cancel_sprite();
    } else {
      s_glow_sprites++;
    }
    control_xfer = dma.read_and_advance();
    for (int g2 = 0; g2 < 100000 && is_nop_pad(control_xfer) && !dma.ended(); g2++) {
      control_xfer = dma.read_and_advance();
    }
  }
  s_glow->flush(s_srs.get(), prof);
}

void glow_end() {
  const int idx = list_index(kGlowList);
  if (!s_glow_frame || idx < 0 || s_cur_bucket != idx) {
    return;
  }
  restore_bucket_end_state();
  close_segment();
  s_lists[idx].valid = true;
  s_cur_bucket = -1;
}
bool record_glow() {
  return record_side_list(kGlowList);
}


// GL Sprite3::distort_setup: expands each frame-data sprite into pie-slice triangle strips
// using the sine tables. The shared center vertex is referenced by index; every sprite ends
// with a UINT32_MAX restart index. Returns false on an out-of-range shape (soft fail).
bool distort_build_vertices() {
  s_distort_verts.clear();
  s_distort_idx.clear();
  int sprite_idx = 0;
  int sprites_left = s_distort_sprites;
  while (sprites_left != 0) {
    if (sprite_idx >= (int)s_distort_frame_data.size()) {
      return false;  // more sprites than the walk buffered
    }
    const DistortFrameData& fd = s_distort_frame_data.at(sprite_idx);
    const u32 flag = fd.flag;
    if (flag < 3 || flag > 11) {
      return false;
    }
    u32 slices_left = flag;
    // ientry index is offset by 352 (the entry array start in VU memory)
    int entry_index = (int)s_distort_tables.ientry[flag - 3].x() - 352;
    if (entry_index < 0 || entry_index + 2 * (int)flag + 2 > 128) {
      return false;
    }
    sprite_idx++;
    const math::Vector2f vf03 = fd.st;
    const math::Vector3f vf14 = fd.xyz;
    const u32 center_vert_idx = s_distort_verts.size();
    s_distort_verts.push_back({vf14, vf03});
    do {
      math::Vector3f vf06 = s_distort_tables.entry[entry_index++].xyz();
      math::Vector2f vf07 = s_distort_tables.entry[entry_index++].xy();
      math::Vector3f vf08 = s_distort_tables.entry[entry_index + 0].xyz();
      math::Vector2f vf09 = s_distort_tables.entry[entry_index + 1].xy();
      slices_left--;
      math::Vector2f vf11 = (vf07 * fd.rgba.z()) + fd.st;
      math::Vector2f vf13 = (vf09 * fd.rgba.z()) + fd.st;
      math::Vector3f vf06_2 = (vf06 * fd.rgba.x()) + fd.xyz;
      math::Vector2f vf07_2 = (vf07 * fd.rgba.x()) + fd.st;
      math::Vector3f vf08_2 = (vf08 * fd.rgba.x()) + fd.xyz;
      math::Vector2f vf09_2 = (vf09 * fd.rgba.x()) + fd.st;
      math::Vector3f vf10 = (vf06 * fd.rgba.y()) + fd.xyz;
      math::Vector3f vf12 = (vf08 * fd.rgba.y()) + fd.xyz;
      s_distort_idx.push_back(s_distort_verts.size());
      s_distort_verts.push_back({vf06_2, vf07_2});
      s_distort_idx.push_back(s_distort_verts.size());
      s_distort_verts.push_back({vf08_2, vf09_2});
      s_distort_idx.push_back(s_distort_verts.size());
      s_distort_verts.push_back({vf10, vf11});
      s_distort_idx.push_back(s_distort_verts.size());
      s_distort_verts.push_back({vf12, vf13});
      s_distort_idx.push_back(center_vert_idx);
    } while (slices_left != 0);
    s_distort_idx.push_back(UINT32_MAX);
    sprites_left--;
  }
  return true;
}

bool distort_begin() {
  static bool s_flag_checked = false;  // A/B flag gk_dkgl_nodistort.txt (one-time)
  if (!s_flag_checked) {
    s_flag_checked = true;
    s_distort_on = !flag("gk_dkgl_nodistort.txt");
  }
  if (!s_active || !s_cap_open || !s_distort_on || s_distort_frame) {
    return false;
  }
  const int idx = list_index(kDistortList);
  if (idx < 0) {
    return false;
  }
  if (s_distort_frame_data.empty()) {
    // GL sprite_max_distort_sprites: jak x has 384 blocks of 12
    s_distort_frame_data.resize(g_game_version == GameVersion::JakX ? 384 * 12
                                                                    : kMaxDistortSprites);
  }
  if (s_distort_vao == 0) {
    distort_make_objects();
  }
  s_lists[idx].segs.clear();
  s_lists[idx].valid = false;
  s_distort_frame = true;
  s_distort_armed = true;
  s_cur_bucket = idx;
  begin_bucket();
  s_emitter.bucket_start();
  viewport(0, 0, s_fb_w, s_fb_h);
  if (bound_framebuffer() != 0) {
    bind_framebuffer(0);
  }
  pending_target_consumed();
  s_color_mask = DkColorMask_RGBA;
  open_segment(true);
  return true;
}

// GL Sprite3::distort_dma + distort_setup + distort_draw, soft checks. Always consumes the
// whole section, so the SpriteDk walk continues cleanly even when there is no capture (then
// s_distort_armed is false and this only skips through the DMA).
void distort_dma(DmaFollower& dma) {
  // GS setup: NOP + DIRECT(7) -> zbuf/tex0/tex1/miptbp/clamp/alpha
  auto setup = dma.read_and_advance();
  if (setup.vifcode0().kind != VifCode::Kind::NOP ||
      setup.vifcode1().kind != VifCode::Kind::DIRECT || setup.vifcode1().immediate != 7 ||
      setup.size_bytes < 7 * 16) {
    s_distort_bad++;
    return;
  }
  memcpy(&s_distort_setup, setup.data, 7 * 16);
  // GL asserts a/c == SOURCE and b/d == DEST (standard alpha blend); soft here
  const bool blend_ok = s_distort_setup.alpha.a_mode() == GsAlpha::BlendMode::SOURCE &&
                        s_distort_setup.alpha.b_mode() == GsAlpha::BlendMode::DEST &&
                        s_distort_setup.alpha.c_mode() == GsAlpha::BlendMode::SOURCE &&
                        s_distort_setup.alpha.d_mode() == GsAlpha::BlendMode::DEST;
  if (!blend_ok) {
    s_distort_bad++;
  }
  // aspect notification (PC only; GL uses it just for the instanced path)
  auto aspect = dma.read_and_advance();
  if (aspect.size_bytes != 16 || aspect.vifcode1().kind != VifCode::Kind::PC_PORT) {
    s_distort_bad++;
    return;
  }
  // sine tables
  auto tables = dma.read_and_advance();
  unpack_to_stcycl(&s_distort_tables, tables, VifCode::Kind::UNPACK_V4_32, 4, 4, 0x8b * 16,
                   0x160, false, false);
  // frame-data blocks: VU 511 = sprite count, >= 512 = vertex data; MSCALF + FLUSH ends one
  int sprite_idx = 0;
  u32 total_sprites = 0;
  while (looks_like_distort_frame_data(dma)) {
    math::Vector<u32, 4> num_sprites_vec = {0, 0, 0, 0};
    do {
      const int qwc = dma.current_tag().qwc;
      const int dest = dma.current_tag_vifcode1().immediate;
      auto t = dma.read_and_advance();
      if (dest == 511) {
        unpack_to_no_stcycl(&num_sprites_vec, t, VifCode::Kind::UNPACK_V4_32, 16, dest, false,
                            false);
      } else if (dest >= 512 && sprite_idx + (qwc / 3) <= (int)s_distort_frame_data.size()) {
        unpack_to_no_stcycl(&s_distort_frame_data.at(sprite_idx), t,
                            VifCode::Kind::UNPACK_V4_32, qwc * 16, dest, false, false);
        sprite_idx += qwc / 3;
      } else {
        s_distort_bad++;
      }
    } while (looks_like_distort_frame_data(dma));
    if (dma.current_tag().kind == DmaTag::Kind::CNT &&
        dma.current_tag_vifcode0().kind == VifCode::Kind::MSCALF &&
        dma.current_tag_vifcode1().kind == VifCode::Kind::FLUSH) {
      dma.read_and_advance();
    } else {
      s_distort_bad++;
      return;
    }
    total_sprites += num_sprites_vec.x();
  }
  s_distort_sprites = (int)total_sprites;
  if (!s_distort_armed || s_distort_sprites == 0 || !distort_build_vertices()) {
    return;
  }

  // ---- draw (GL distort_draw_common + distort_draw) ----
  // size the snapshot texture to the frame (GL distort_setup_framebuffer_dims)
  if (s_distort_fbo_w != s_srs->render_fb_w || s_distort_fbo_h != s_srs->render_fb_h) {
    s_distort_fbo_w = s_srs->render_fb_w;
    s_distort_fbo_h = s_srs->render_fb_h;
    bind_texture(s_distort_tex);
    if (!tex_image_2d(0, gl::RGB, s_distort_fbo_w, s_distort_fbo_h, gl::RGB, gl::UNSIGNED_BYTE,
                      nullptr)) {
      s_distort_bad++;
      return;
    }
  }
  // snapshot the frame so the strips can refract what is behind them (DepthCue T112 path)
  bind_framebuffer_target(gl::READ_FRAMEBUFFER, 0);
  bind_framebuffer(s_distort_fbo);
  blit_framebuffer(0, 0, s_srs->render_fb_w, s_srs->render_fb_h, 0, 0, s_distort_fbo_w,
                   s_distort_fbo_h, gl::COLOR_BUFFER_BIT, gl::NEAREST);
  bind_framebuffer(0);
  // state from the GS setup: zbuf zmsk (depth write), tex1 mmag (filter), alpha (blend).
  // Depth stays a TEST (GEQUAL, the GS convention every GL sprite draw uses -- the shader
  // maps the GS z straight into clip space, so the comparison direction must match).
  enable(gl::BLEND);
  blend_func(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
  enable(gl::DEPTH_TEST);
  depth_func(gl::GEQUAL);
  depth_mask(!s_distort_setup.zbuf.zmsk());
  active_texture(gl::TEXTURE0);
  bind_texture(s_distort_tex);
  const u32 filt = s_distort_setup.tex1.mmag() ? gl::LINEAR : gl::NEAREST;
  tex_parameteri(gl::TEXTURE_MIN_FILTER, filt);
  tex_parameteri(gl::TEXTURE_MAG_FILTER, filt);
  tex_parameteri(gl::TEXTURE_WRAP_S, gl::CLAMP_TO_EDGE);
  tex_parameteri(gl::TEXTURE_WRAP_T, gl::CLAMP_TO_EDGE);
  // shader + u_color (the sine tables' color / 255, GL distort_draw)
  const Shader& shader = s_srs->shaders[ShaderId::SPRITE_DISTORT];
  shader.activate();
  const auto& c = s_distort_tables.color;
  const float colorf[4] = {c.x() / 255.0f, c.y() / 255.0f, c.z() / 255.0f, c.w() / 255.0f};
  uniform4fv(get_uniform_location((u32)shader.id(), "u_color"), 1, colorf);
  if (g_game_version == GameVersion::JakX) {
    // GL distort_set_tex_uniforms with one viewport: identity
    const float tex_y[2] = {1.f, 0.f};
    const float tex_scale[2] = {1.f, 1.f};
    uniform2fv(get_uniform_location((u32)shader.id(), "u_tex_y"), 1, tex_y);
    uniform2fv(get_uniform_location((u32)shader.id(), "u_tex_scale"), 1, tex_scale);
  }
  // vertex + index data, then the strips (split by the restart index, ocean/shadow2 path)
  // FIX 142 (AI-assisted): DYNAMIC_DRAW, not STATIC_DRAW. buffer_data() pins every
  // STATIC_DRAW+data spec into the 2 MB persistent ring; the distort verts/indices are
  // REBUILT EVERY FRAME (distort_build_vertices clears both), so a few distort frames
  // exhausted kPersistBytes and from then on the ring_alloc failed -> BufferObj stayed
  // dead/empty -> the draw was skipped every active frame with exactly
  //   "draw skipped: attrib 0 buffer ... dead/empty (program sprite_distort, ...)"
  // (2026-11-20 HW run: skip attrib 567, no distort pass ever visible -- the PeaceMaker/Vulcan
  // L2 electric ray is a distortion-family effect and never shimmered). DYNAMIC_DRAW takes
  // the per-frame data ring instead (8 MB, ~<100 KB of distort data per frame), which is
  // rewritten every capture anyway.
  bind_vertex_array(s_distort_vao);
  bind_buffer(gl::ARRAY_BUFFER, s_distort_vbo);
  buffer_data(gl::ARRAY_BUFFER, s_distort_verts.size() * sizeof(DistortVertex),
              s_distort_verts.data(), gl::DYNAMIC_DRAW);
  bind_buffer(gl::ELEMENT_ARRAY_BUFFER, s_distort_ibo);
  buffer_data(gl::ELEMENT_ARRAY_BUFFER, s_distort_idx.size() * sizeof(u32),
              s_distort_idx.data(), gl::DYNAMIC_DRAW);
  enable(gl::PRIMITIVE_RESTART);
  primitive_restart_index(UINT32_MAX);
  draw_elements(gl::TRIANGLE_STRIP, (int)s_distort_idx.size(), gl::UNSIGNED_INT, nullptr);
  s_distort_draws++;
}

void distort_end() {
  const int idx = list_index(kDistortList);
  if (!s_distort_frame || idx < 0 || s_cur_bucket != idx) {
    return;
  }
  restore_bucket_end_state();
  close_segment();
  s_lists[idx].valid = true;
  s_distort_armed = false;
  s_cur_bucket = -1;
}
bool record_distort() {
  return record_side_list(kDistortList);
}

int capture_cpu_top(int* bucket, double* ms, int max) {
  int order[kMaxBuckets];
  for (int i = 0; i < s_bucket_count; i++) {
    order[i] = i;
  }
  const int top = std::min(max, s_bucket_count);
  std::partial_sort(order, order + top, order + s_bucket_count,
                    [](int x, int y) { return s_cap_cpu_ms[x] > s_cap_cpu_ms[y]; });
  int n = 0;
  for (int k = 0; k < top && s_cap_cpu_ms[order[k]] > 0; k++, n++) {
    bucket[n] = s_bucket_ids[order[k]];
    ms[n] = s_cap_cpu_ms[order[k]];
  }
  for (double& m : s_cap_cpu_ms) {
    m = 0;
  }
  return n;
}

// FIX 138 (AI-assisted): BlitDisplays::do_copy_back at its GL position. GL runs it from
// OpenGLRenderer::render (blit_display, line ~1466) after EVERY bucket and before
// do_pcrtc_effects; dkgl captures it here, at capture_end (all buckets walked), into the
// kCopyBackList. It consumes the 0x11 copy-back / 0x13 zoom-blur / 0x15 slow-time pendings
// BlitDisplays::render armed at bucket 3; with none armed the list stays empty (no segment,
// zero cost). The blits replay through the existing emitters: blur_old/blur_new captures
// are frame -> FBO (blit_frame_to_tex, HW-proven by the menu backdrop), the 0x11 restore is
// FBO -> frame (FIX 136's blit_tex_to_frame, same emitter as the half-res sky composite),
// and the compositing draws are plain DrawCmds (simple_texture / slow_time, FIX 138 table).
// GL_INT index attribs: allow-listed around the call like the TextureAnimator composite.
// The clear inside do_zoom_blur/do_slow_time goes through the normal dkgl clear path.
void run_copy_back() {
  if (!s_copyback_on || !s_blit) {
    return;
  }
  const int idx = list_index(kCopyBackList);
  if (idx < 0) {
    return;
  }
  const BlitPendingInfo pi = s_blit->pending_effects();
  if (!pi.copy_back && !pi.zoom_blur && !pi.slow_time) {
    // nothing armed: GL's do_copy_back no-ops the same way. Drop any stale segment so
    // record_copy_back cannot replay last frame's effects again.
    s_lists[idx].segs.clear();
    s_lists[idx].valid = false;
    return;
  }
  static bool s_logged_cb = false, s_logged_zb = false, s_logged_st = false;
  if (pi.copy_back && !s_logged_cb) {
    s_logged_cb = true;
    switch_run_logf("[dkgl] copyprobe: copy_back (PC-BLIT restore over the frame)");
  }
  if (pi.zoom_blur && !s_logged_zb) {
    s_logged_zb = true;
    switch_run_logf(
        "[dkgl] copyprobe: zoom_blur texels %d pos %.1f,%.1f alpha %.3f is2d %u "
        "color %d,%d,%d,%d",
        (int)pi.zoom_blur_params.texels, pi.zoom_blur_params.pos.x(),
        pi.zoom_blur_params.pos.y(), pi.zoom_blur_params.alpha_current,
        pi.zoom_blur_params.is_2d, (int)pi.zoom_blur_params.color.x(),
        (int)pi.zoom_blur_params.color.y(), (int)pi.zoom_blur_params.color.z(),
        (int)pi.zoom_blur_params.color.w());
  }
  if (pi.slow_time && !s_logged_st) {
    s_logged_st = true;
    switch_run_logf("[dkgl] copyprobe: slow_time amount %.3f", pi.slow_time_amount);
  }
  if (pi.copy_back) {
    s_copyback_frames++;
  }
  if (pi.zoom_blur) {
    s_zoomblur_frames++;
  }
  if (pi.slow_time) {
    s_slowtime_frames++;
  }
  s_lists[idx].segs.clear();
  s_lists[idx].valid = false;
  s_cur_bucket = idx;
  begin_bucket();
  s_emitter.bucket_start();
  // same prologue as run_bucket / tex_anim_begin: GL default viewport + the frame target
  // (do_copy_back's state inheritance is then exactly GL's end-of-buckets shadow state).
  viewport(0, 0, s_fb_w, s_fb_h);
  if (bound_framebuffer() != 0) {
    bind_framebuffer(0);
  }
  pending_target_consumed();
  s_color_mask = DkColorMask_RGBA;
  open_segment(true);
  {
    ProfilerNode node("copyback");
    ScopedProfilerNode prof(&node);
    set_int_attrib_draws(true);  // FullScreenTexDraw / SlowTimeEffect GL_INT index attribs
    s_blit->do_copy_back(s_srs.get(), prof);
    set_int_attrib_draws(false);
  }
  restore_bucket_end_state();
  close_segment();
  s_lists[idx].valid = true;
  s_cur_bucket = -1;
}

void capture_end() {
  if (!s_cap_open) {
    return;
  }
  capture_until(kBlackoutList);  // whatever the replay did not reach
  s_cap_open = false;
  run_copy_back();  // FIX 138: GL blit_display/do_copy_back order -- before the fade
  run_blackout(s_pmode_alp.load(std::memory_order_relaxed));
  frame_end();
  s_recording = false;
  if (s_cmd_overflows != s_cap_overflows_before) {
    for (auto& l : s_lists) {
      l.valid = false;  // a list may be truncated: drop the frame
    }
  }
  s_captures++;

  if (s_captures == 60 || s_captures - s_last_log_capture >= 600) {  // 1 s, then every ~10 s
    s_last_log_capture = s_captures;
    switch_run_logf(
        "[dkgl] ocean %llu frames | segs %u+%u | data %u/%u KB ubo %u/%u KB high | fails "
        "data %u ubo %u | draws %llu skipped %llu inert %llu notex %llu | skip attrib %llu idx %llu ubo %llu int %llu | dma mismatch %llu bad %llu | cmd overflow "
        "%llu | blit bad %llu | eye draws %llu | interleaved %llu | texanim %llu | glow %llu "
        "bad %llu | distort %llu bad %llu | sky halfres %llu fail %llu nodraw %llu menu %llu"
        " late %llu skydraw %llu fold %llu | revblit %llu | copyback %llu zoomblur %llu slowtime %llu colorfilt %llu | blackout %llu alp %.2f | empty skip %llu",
        (unsigned long long)s_captures, (unsigned)s_lists[0].segs.size(),
        (unsigned)s_lists[std::max(
             0,
             list_index(g_game_version == GameVersion::Jak1
                            ? 63
                            : g_game_version == GameVersion::Jak2
                                  ? (int)jak2::BucketId::OCEAN_NEAR
                                  : g_game_version == GameVersion::JakX
                                        ? (int)jakx::BucketId::OCEAN_NEAR_VP0
                                        : (int)jak3::BucketId::OCEAN_NEAR))]
            .segs.size(), s_data[s_slot].high / 1024, kDataBytes / 1024,
        s_ubo[s_slot].high / 1024, kUboBytes / 1024, s_data[s_slot].fails, s_ubo[s_slot].fails,
        (unsigned long long)draw_count(), (unsigned long long)skipped_draw_count(),
        (unsigned long long)inert_draw_count(), (unsigned long long)no_texture_draw_count(),
        (unsigned long long)bad_attrib_draw_count(),
        (unsigned long long)missing_element_draw_count(), (unsigned long long)bad_ubo_draw_count(),
        (unsigned long long)int_attrib_skip_count(),
        (unsigned long long)s_dma_mismatch, (unsigned long long)s_dma_bad,
        (unsigned long long)s_cmd_overflows, (unsigned long long)unsupported_blit_count(),
        (unsigned long long)s_eye_draws, (unsigned long long)s_interleaved_frames,
        (unsigned long long)s_tex_anim_dispatches, (unsigned long long)s_glow_sprites,
        (unsigned long long)s_glow_bad, (unsigned long long)s_distort_draws,
        (unsigned long long)s_distort_bad, (unsigned long long)s_sky_halfres_frames,
        (unsigned long long)s_sky_halfres_fail, (unsigned long long)s_sky_halfres_nodraw,
        (unsigned long long)s_sky_menu_frames, (unsigned long long)s_sky_menu_late,
        (unsigned long long)s_sky_draws,  // FIX 143: jak3 sky bucket engagement
        (unsigned long long)s_sky_fold_draws,  // FIX 149: sky double-draw fold engagement
        (unsigned long long)rev_blit_count(),  // FIX 136: A/B engagement readout
        (unsigned long long)s_copyback_frames, (unsigned long long)s_zoomblur_frames,
        (unsigned long long)s_slowtime_frames, (unsigned long long)s_colorfilt_frames,
        (unsigned long long)s_blackout_frames, (double)s_pmode_alp.load(std::memory_order_relaxed),
        (unsigned long long)s_empty_skips);  // FIX 165: empty-bucket skip engagement
    // Row I (AI-assisted): Merc2 per-draw profile (2026-11-16 NEXT), deltas since the
    // previous [dkgl] line: glUniform* calls (brackets = writes that changed shadow
    // bytes; the rest were memcmp'd away for free), GL_UNIFORM_BUFFER glBufferSubData
    // bytes (bone uploads), GL_INT attrib policy skips, and the glDraw* attempts of
    // the two PRIS merc buckets that topped the CPU list (b201 / b205, jak2 names).
    {
      static u64 s_prev_writes = 0, s_prev_updates = 0, s_prev_ubo = 0, s_prev_int = 0;
      static u64 s_prev_vao = 0, s_prev_texskip = 0;  // Row I pass 2
      const u64 writes = uniform_write_count(), updates = uniform_update_count();
      const u64 ubo_b = ubo_upload_bytes(), ints = int_attrib_skip_count();
      const u64 vao_fast = vao_fast_hit_count(), texskip = tex_bind_skip_count();
      const int i201 = list_index((int)jak2::BucketId::MERC_L1_PRIS);
      const int i205 = list_index((int)jak2::BucketId::MERC_L2_PRIS);
      const u64 d201 = i201 >= 0 ? s_win_draws[i201] : 0;
      const u64 d205 = i205 >= 0 ? s_win_draws[i205] : 0;
      for (int i = 0; i < s_bucket_count; i++) {
        s_win_draws[i] = 0;
      }
      switch_run_logf(
          "[dkgl] perf | glUniform +%llu (changed %llu) | bone UBO +%llu KB | int skip "
          "+%llu | merc draws b201 %llu b205 %llu | vao fast +%llu | tex keep +%llu",
          (unsigned long long)(writes - s_prev_writes),
          (unsigned long long)(updates - s_prev_updates),
          (unsigned long long)((ubo_b - s_prev_ubo) / 1024),
          (unsigned long long)(ints - s_prev_int), (unsigned long long)d201,
          (unsigned long long)d205, (unsigned long long)(vao_fast - s_prev_vao),
          (unsigned long long)(texskip - s_prev_texskip));
      s_prev_writes = writes;
      s_prev_updates = updates;
      s_prev_ubo = ubo_b;
      s_prev_int = ints;
      s_prev_vao = vao_fast;
      s_prev_texskip = texskip;
    }
    // §7.0 E census (AI-assisted): one line per tie level, master + the 4 category buckets.
    // d = draws, i = indices (k/M suffix), x = largest single draw, all totals since the
    // previous census line. ETIE_W_* drawing far more draws/indices than its TIE_W_* twin
    // with the same visibility = the 98878af1 city bug; the split tells us which half.
    if (s_tie_census_n > 0) {
      static u64 s_tie_census_frames = 0;  // s_captures at the previous tie census line
      const u64 tie_delta = s_captures - s_tie_census_frames;
      s_tie_census_frames = s_captures;
      static const char* kCatTag[5] = {"m", "t", "et", "w", "ew"};
      for (int l = 0; l * 5 < s_tie_census_n; l++) {
        char line[512];
        int off = snprintf(line, sizeof(line), "[dkgl] tie census L%d (+%llu frames):", l,
                           (unsigned long long)tie_delta);
        for (int c = 0; c < 5 && l * 5 + c < s_tie_census_n; c++) {
          const int idx = s_tie_census_idx[l * 5 + c];
          const u64 d = s_census_draws[idx], i = s_census_idx[idx];
          const u32 x = s_census_idx_max[idx];
          if (off > 0 && (size_t)off < sizeof(line)) {
            off += snprintf(line + off, sizeof(line) - off, " %s%d d=%llu i=%llu.%02lu%c x=%lu",
                            kCatTag[c], s_bucket_ids[idx], (unsigned long long)d,
                            (unsigned long long)(i / 1000),
                            (unsigned long)((i % 1000) / 10), i >= 1000 ? 'k' : ' ',
                            (unsigned long)x);
          }
          s_census_draws[idx] = 0;
          s_census_idx[idx] = 0;
          s_census_idx_max[idx] = 0;
        }
        switch_run_logf("%s", line);
      }
    }
  }
}

// #19: see the s_eyeprobe_* comment at the top. Runs on the world-recorder command
// stream, right where bucket 54's lists were called, so the copy reads the final eye
// content of THIS frame (the barrier above already ordered it).
void eye_probe(DkCmdBuf cb) {
  constexpr int kSlots = 40;          // NUM_EYE_PAIRS * 2
  constexpr u32 kSlotPx = 128 * 128;  // one eye render target
  if (!s_eyeprobe_on || !s_eyes || s_eyeprobe_rounds >= 5) {
    return;
  }
  if (s_eyeprobe_armed) {
    if (s_captures <= s_eyeprobe_at + 1) {
      return;  // two presents have not passed: the copy may still be in flight (P2)
    }
    s_eyeprobe_armed = false;
    if (dkFenceWait(&s_eyeprobe_fence, 100'000'000) != DkResult_Success) {
      switch_run_logf("[dkgl] eye probe #%u: fence wait failed", (unsigned)s_eyeprobe_rounds + 1);
      return;
    }
    char status[kSlots + 1];
    u32 content = 0, partial = 0, black = 0, missing = 0;
    u64 ar = 0, ag = 0, ab = 0, aa = 0;
    const u8* base = s_eyeprobe_buf.cpu;
    for (int i = 0; i < kSlots; i++) {
      if (!s_eyeprobe_have[i]) {
        status[i] = 'x';
        missing++;
        continue;
      }
      const u8* px = base + (u32)i * kSlotPx * 4;
      u32 dark = 0;
      for (u32 p = 0; p < kSlotPx; p++) {
        if (px[p * 4] + px[p * 4 + 1] + px[p * 4 + 2] < 12) {
          dark++;
        }
        if (i == 0) {
          ar += px[p * 4];
          ag += px[p * 4 + 1];
          ab += px[p * 4 + 2];
          aa += px[p * 4 + 3];
        }
      }
      if (dark == kSlotPx) {
        status[i] = '.';
        black++;
      } else if (dark > kSlotPx - kSlotPx / 8) {
        status[i] = '+';
        partial++;
      } else {
        status[i] = '#';
        content++;
      }
    }
    status[kSlots] = 0;
    switch_run_logf(
        "[dkgl] eye probe #%u: %s | # %u + %u . %u x %u | slot0 avg rgba %u,%u,%u,%u",
        (unsigned)s_eyeprobe_rounds + 1, status, content, partial, black, missing,
        (unsigned)(ar / kSlotPx), (unsigned)(ag / kSlotPx), (unsigned)(ab / kSlotPx),
        (unsigned)(aa / kSlotPx));
    s_eyeprobe_rounds++;
    return;
  }
  if (s_captures < 300 || s_captures < s_eyeprobe_last + 300) {
    return;  // first probe ~5 s in, then every ~5 s, five rounds
  }
  if (!s_eyeprobe_buf.ok()) {
    s_eyeprobe_buf = dkdev::buffer_pool()->acquire(kSlots * kSlotPx * 4);
    if (!s_eyeprobe_buf.ok()) {
      switch_run_logf("[dkgl] eye probe: buffer acquire failed -- disabling");
      s_eyeprobe_on = false;
      return;
    }
  }
  const DkImageRect rc{0, 0, 0, 128, 128, 1};
  u32 have = 0;
  for (int i = 0; i < kSlots; i++) {
    s_eyeprobe_have[i] = false;
    const u64 id = s_eyes->debug_eye_gl_tex(i);
    const DkImage* img = id ? (const DkImage*)dktexgpu::image_of((u32)id) : nullptr;
    if (!img) {
      continue;
    }
    DkImageView view;
    dkImageViewDefaults(&view, img);
    const DkCopyBuf cbuf{s_eyeprobe_buf.gpu + (u64)i * kSlotPx * 4, 0, 0};
    dkCmdBufCopyImageToBuffer(cb, &view, &rc, &cbuf, 0);
    s_eyeprobe_have[i] = true;
    have++;
  }
  if (!have) {
    switch_run_logf("[dkgl] eye probe: no image for any slot -- disabling");
    s_eyeprobe_on = false;
    return;
  }
  dkCmdBufSignalFence(cb, &s_eyeprobe_fence, false);
  s_eyeprobe_armed = true;
  s_eyeprobe_at = s_captures;
  s_eyeprobe_last = s_captures;
  s_src_probe_frames = 2;  // EyeRenderer logs the next captures' source misses
  s_src_probe_budget = 12;
  switch_run_logf("[dkgl] eye probe #%u armed: %u/40 images", (unsigned)s_eyeprobe_rounds + 1,
                  have);
}

// #19 probe v2: consumed by EyeRenderer::run_gpu (render thread, during capture).
int eye_src_probe_active() {
  return s_src_probe_frames > 0;
}

int eye_src_probe_take() {
  return s_src_probe_budget-- > 0;
}

// #J12 (AI-assisted): budgeted one-shot logs for the counters jak3 moved off zero.
// The flags are read lazily on first use (render-thread one-time access()).
int notex_probe_take() {
  static int s_budget = -1;  // -1 = unchecked, 0 = exhausted/off
  if (s_budget < 0) {
    s_budget = flag("gk_dkgl_notexprobe.txt") ? 24 : 0;
  }
  return s_budget > 0 ? (s_budget--, 1) : 0;
}

int blit_probe_take() {
  static int s_budget = -1;
  if (s_budget < 0) {
    s_budget = flag("gk_dkgl_blitprobe.txt") ? 24 : 0;
  }
  return s_budget > 0 ? (s_budget--, 1) : 0;
}

int cur_bucket_id() {
  return (s_cur_bucket >= 0 && s_cur_bucket < s_bucket_count) ? s_bucket_ids[s_cur_bucket] : -1;
}

bool record_bucket(int bucket) {
  if (!s_active) {
    return false;
  }
  // T126: the tex-anim / glow / distort side lists are in the table (list_index) but only
  // play at their own slot (record_tex_anim / record_glow / record_distort); the world loop's
  // call must skip them, or the additive glow would draw twice.
  // FIX 138 (AI-assisted): same rule for kCopyBackList (record_copy_back replays it) and
  // kBlackoutList -- the gen2 world loop walks the whole table, so without this guard a
  // fading frame replayed the fade quad TWICE (loop position + record_blackout at the
  // end; the second pass made mid-fades darker than GL ever drew them).
  if ((bucket == kTexAnimList || bucket == kGlowList || bucket == kDistortList ||
       bucket == kCopyBackList || bucket == kBlackoutList || bucket == kMovieList) &&
      !s_side_list_call) {
    return false;
  }
  const int idx = list_index(bucket);
  if (idx < 0 || !s_lists[idx].valid) {
    return false;
  }
  DkCmdBuf cb = dkdev::cmd_handle();
  for (const Segment& seg : s_lists[idx].segs) {
    if (seg.blit) {
      const DkImage* img = (const DkImage*)dktexgpu::image_of(seg.blit_dst_tex);
      if (img) {
        if (seg.blit_mips > 1) {
          // T129a (AI-assisted): glGenerateMipmap -- linear-filtered level L-1 -> L blits
          // inside the same image. Full barrier up front (the FBO composite pass wrote
          // level 0 with the 3D engine), then after every level, so the next blit and the
          // later sprite draws sample fresh texels (pitfall P3).
          dkCmdBufBarrier(cb, DkBarrier_Full, 0);
          u32 w = seg.blit_src.width, h = seg.blit_src.height;
          for (u32 lvl = 1; lvl < seg.blit_mips && (w > 1 || h > 1); ++lvl) {
            const u32 nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
            DkImageView src, dst;
            dkImageViewDefaults(&src, img);
            src.mipLevelOffset = (uint8_t)(lvl - 1);
            src.mipLevelCount = 1;
            dkImageViewDefaults(&dst, img);
            dst.mipLevelOffset = (uint8_t)lvl;
            dst.mipLevelCount = 1;
            const DkImageRect srect{0, 0, 0, w, h, 1};
            const DkImageRect drect{0, 0, 0, nw, nh, 1};
            dkCmdBufBlitImage(cb, &src, &srect, &dst, &drect, DkBlitFlag_FilterLinear, 0);
            dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
            w = nw;
            h = nh;
          }
        } else {
          const u32 flags = seg.blit_linear ? DkBlitFlag_FilterLinear : DkBlitFlag_FilterNearest;
          if (seg.blit_to_frame) {
            // §7.2 half-res sky (AI-assisted): image -> frame colour target (the composite)
            DkImageView src;
            dkImageViewDefaults(&src, img);
            dkdev::blit_to_frame(&src, &seg.blit_src, &seg.blit_dst, flags);
          } else if (seg.blit_src_tex != 0) {
            // FIX 136 (AI-assisted, J13): image -> image (glBlitFramebuffer with BOTH
            // fbos nonzero, e.g. the jak3 minimap re-publish). Full barrier before (the
            // source was written by 3D draws) and image-invalidate after, so the first
            // draw sampling the destination gets fresh texels (pitfall P3).
            const DkImage* simg = (const DkImage*)dktexgpu::image_of(seg.blit_src_tex);
            if (simg) {
              DkImageView src, dst;
              dkImageViewDefaults(&src, simg);
              dkImageViewDefaults(&dst, img);
              dkCmdBufBarrier(cb, DkBarrier_Full, 0);
              dkCmdBufBlitImage(cb, &src, &seg.blit_src, &dst, &seg.blit_dst, flags, 0);
              dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
            }
          } else {
            DkImageView dst;
            dkImageViewDefaults(&dst, img);
            if (seg.blit_prev) {
              dkdev::blit_prev_frame_to(&dst, &seg.blit_src, &seg.blit_dst, flags);
            } else {
              dkdev::blit_frame_to(&dst, &seg.blit_src, &seg.blit_dst, flags);
            }
          }
        }
      }
      continue;
    }
    if (seg.frame_target) {
      dkdev::rebind_frame_target();
    }
    dkCmdBufCallList(cb, seg.list);
  }
  // back to the frame target + full scissor for the native passes that follow
  dkdev::rebind_frame_target();
  const bool jak1 = g_game_version == GameVersion::Jak1;
  if (s_eye_list[idx] && (jak1 || s_lists[idx].draws > 0)) {
    // #19 (AI-assisted): Merc2 samples the eye textures through resolved dktexgpu ids, which
    // texture_needs_barrier does not track: finish the eye fragments before merc reads them.
    // jak2 has 40 eye lists, so it only pays the barrier when one drew this frame.
    dkCmdBufBarrier(cb, DkBarrier_Fragments,
                    DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    if (jak1 && bucket == 54) {
      eye_probe(cb);
    }
  }
  // J7 (AI-assisted): do NOT signal the slot fence here, once per bucket. Every
  // signalFence ctrl command splits the frame's GPU stream into its own host-gpfifo
  // entry AND makes the queue emit a syncpt/semaphore command burst (dk_queue.cpp
  // Queue::signalFence) -- at ~587 buckets on a heavy jak3 frame that alone was a
  // large fraction of the 0x800-entry kernel gpfifo ring, and the direct trigger of
  // the 0xd5c (nv InsufficientMemory) kickoff spam + hitching. The fence is only ever
  // waited on at capture_begin, 3 captures later, for its FINAL value: one signal
  // after the last bucket of the frame (record_frame_fence) is semantically
  // identical -- it completes only when the whole frame's lists are done.
  s_frame_lists_called = true;
  return true;
}

// #J12: see the s_mapprobe_* comment at the top. Runs from record_frame_fence, after
// the frame's dkgl lists were called, so the copy reads the final minimap content.
void map_probe(DkCmdBuf cb) {
  constexpr u32 kPx = 128 * 128;  // one ProgressRenderer off-screen map target
  // FIX 143 (AI-assisted): was 5 rounds x ~5 s, all spent on the title screen -- the
  // 2026-11-20 run's probes went EMPTY 24-34 s while the minimap only renders in
  // gameplay. 12 rounds x ~30 s covers the first ~6 minutes, including the pause-menu
  // map page moment. The arm line also prints what the pool currently holds in VRAM
  // slot 4032 (GOAL also loads sprite textures there, e.g. lasersmoke-31 displaced
  // the map mid-run) so content-vs-slot can be correlated per round.
  if (!s_mapprobe_on || s_mapprobe_rounds >= 12) {
    return;
  }
  if (s_mapprobe_armed) {
    if (s_captures <= s_mapprobe_at + 1) {
      return;  // two presents have not passed: the copy may still be in flight (P2)
    }
    s_mapprobe_armed = false;
    if (dkFenceWait(&s_mapprobe_fence, 100'000'000) != DkResult_Success) {
      switch_run_logf("[dkgl] map probe #%u: fence wait failed", (unsigned)s_mapprobe_rounds + 1);
      return;
    }
    const u8* px = s_mapprobe_buf.cpu;
    u32 dark = 0;
    u64 ar = 0, ag = 0, ab = 0, aa = 0;
    for (u32 p = 0; p < kPx; p++) {
      if (px[p * 4] + px[p * 4 + 1] + px[p * 4 + 2] < 12) {
        dark++;
      }
      ar += px[p * 4];
      ag += px[p * 4 + 1];
      ab += px[p * 4 + 2];
      aa += px[p * 4 + 3];
    }
    switch_run_logf("[dkgl] map probe #%u: %s | dark %u/%u | avg rgba %u,%u,%u,%u",
                    (unsigned)s_mapprobe_rounds + 1,
                    dark == kPx       ? "EMPTY"
                    : dark > kPx - kPx / 8 ? "partial"
                                         : "content",
                    dark, kPx, (unsigned)(ar / kPx), (unsigned)(ag / kPx), (unsigned)(ab / kPx),
                    (unsigned)(aa / kPx));
    s_mapprobe_rounds++;
    return;
  }
  if (s_captures < 300 || s_captures < s_mapprobe_last + 1800) {
    return;  // first probe ~5 s in, then every ~30 s, twelve rounds (FIX 143)
  }
  if (!s_hud_progress_a) {
    switch_run_logf("[dkgl] map probe: no hud renderer -- disabling");
    s_mapprobe_on = false;
    return;
  }
  if (!s_mapprobe_buf.ok()) {
    s_mapprobe_buf = dkdev::buffer_pool()->acquire(kPx * 4);
    if (!s_mapprobe_buf.ok()) {
      switch_run_logf("[dkgl] map probe: buffer acquire failed -- disabling");
      s_mapprobe_on = false;
      return;
    }
  }
  // "no dk image" is itself the diagnostic: the off-screen FBO never materialized a
  // dk texture, so the captured off-screen draws have nowhere to land.
  const u64 gl_tex = s_hud_progress_a->minimap_fb_gl_tex();
  const u64 id = resolve_texture_id(gl_tex);
  const DkImage* img = id ? (const DkImage*)dktexgpu::image_of((u32)id) : nullptr;
  if (!img) {
    switch_run_logf(
        "[dkgl] map probe: no dk image for the minimap FBO (gl %u, dk %llu) -- disabling",
        (unsigned)gl_tex, (unsigned long long)id);
    s_mapprobe_on = false;
    return;
  }
  DkImageView view;
  dkImageViewDefaults(&view, img);
  const DkImageRect rc{0, 0, 0, 128, 128, 1};
  const DkCopyBuf cbuf{s_mapprobe_buf.gpu, 0, 0};
  dkCmdBufCopyImageToBuffer(cb, &view, &rc, &cbuf, 0);
  dkCmdBufSignalFence(cb, &s_mapprobe_fence, false);
  s_mapprobe_armed = true;
  s_mapprobe_at = s_captures;
  s_mapprobe_last = s_captures;
  {
    // FIX 143 (AI-assisted): what the pool resolves for the map page's sample tbp right
    // now. Id 0/placeholder or a sprite name means the menu page would draw the wrong
    // thing even though the off-screen capture itself has content.
    const auto slot4032 = s_srs->texture_pool->lookup(4032);
    switch_run_logf("[dkgl] map probe #%u armed (pool 4032 -> gl %llu, %s)",
                    (unsigned)s_mapprobe_rounds + 1,
                    slot4032 ? (unsigned long long)*slot4032 : 0ull,
                    s_srs->texture_pool->get_debug_texture_name_from_tbp(4032).c_str());
  }
}

bool record_blackout() {
  // FIX 138: side-list call (was a bare record_bucket) -- the record_bucket guard skips
  // kBlackoutList from the world loop's table walk, so this is the ONLY replay site.
  return record_side_list(kBlackoutList);
}

// FIX 138 (AI-assisted): replay the captured BlitDisplays end-of-frame effects. The world
// recorder calls this after its LAST bucket and before record_blackout -- GL order
// (OpenGLRenderer::render: blit_display/do_copy_back, then do_pcrtc_effects).
bool record_copy_back() {
  return record_side_list(kCopyBackList);
}

bool record_movie() {
  return record_side_list(kMovieList);
}

// J7 (AI-assisted): the frame's single slot-fence signal, replacing the per-bucket one
// (see record_bucket). The world recorders call this after their LAST dkgl record call
// (dk_renderer.cpp record_tfrag_and_shrub / record_gen2_dkgl); every record_bucket call
// site lives inside one of those two functions. Skips frames where no list was called:
// nothing of this slot is in flight, and arming the fence without a signal would make
// capture_begin wait for a stale value three frames later.
void record_frame_fence() {
  if (!s_active || !s_frame_lists_called) {
    return;
  }
  s_frame_lists_called = false;
  // #J12 (AI-assisted): end-of-frame probes. The jak3 eye lists are spread over the
  // tex buckets (and the minimap FBO is written mid-frame), so copy them here, after
  // the last list of the frame ran. Both functions no-op unless their flag is set.
  if (g_game_version == GameVersion::Jak3) {
    eye_probe(dkdev::cmd_handle());
    map_probe(dkdev::cmd_handle());
  }
  dkCmdBufSignalFence(dkdev::cmd_handle(), &s_fence[s_slot], false);
  s_fence_armed[s_slot] = true;
}

}  // namespace dkgl

#else  // host build: the frame hook is Switch-only

namespace dkgl {
bool init(TexturePool*, Loader*) {
  return false;
}
bool active() {
  return false;
}
bool merc_active() {
  return false;
}
bool eyes_active() {
  return false;
}
void note_interleaved_frame() {}
void capture_frame(const void*, u32) {}
bool capture_begin(const void*, u32) {
  return false;
}
void capture_until(int) {}
int capture_cpu_top(int*, double*, int) {
  return 0;
}
void capture_end() {}
bool record_bucket(int) {
  return false;
}
TextureAnimator* texture_animator() {
  return nullptr;
}
bool tex_anim_begin() {
  return false;
}
void tex_anim_end() {}
bool record_tex_anim() {
  return false;
}
bool glow_begin() {
  return false;
}
void glow_dma(DmaFollower&) {}
void glow_end() {}
bool record_glow() {
  return false;
}
bool distort_begin() {
  return false;
}
void distort_dma(DmaFollower&) {}
void distort_end() {}
bool record_distort() {
  return false;
}
bool record_blackout() {
  return false;
}
bool record_copy_back() {
  return false;
}
bool capture_movie(const std::shared_ptr<const VideoFrame>&, const void*, u32) {
  return false;
}
bool record_movie() {
  return false;
}
void record_frame_fence() {}
void set_pmode_alp(float) {}
void set_frame_size(int, int) {}
}  // namespace dkgl

#endif
