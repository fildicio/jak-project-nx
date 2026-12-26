#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/dk_jakx_split.h"  // Jak X split screen
#include "game/graphics/deko3d_renderer/dk_jakx_buckets.h"

// DK_HOST_REPLAY (R1, AI-assisted): test/test_dk_tfrag_replay.cpp compiles this file on the
// Mac. The CPU half runs for real; the test defines the GPU helpers and the level lookup.
#if defined(__SWITCH__) || defined(DK_HOST_REPLAY)
#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#if defined(__SWITCH__)
#include <unistd.h>
#endif
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "common/dma/dma_chain_read.h"
#include "common/dma/gs.h"
#include "common/versions/versions.h"                // §7.2 phase 1: set_game pick

#include "game/graphics/deko3d_renderer/dk_buffer_pool.h"
#include "game/graphics/deko3d_renderer/dk_index_ring.h"
#include "game/graphics/deko3d_renderer/dk_texture_gpu.h"
#include "game/graphics/deko3d_renderer/dkgl/dkgl_frame.h"
#include "game/graphics/gfx.h"  // Step 6: g_global_settings.lod_tfrag
#include "game/graphics/opengl_renderer/background/background_common.h"  // T60: CPU helpers
#include "game/graphics/opengl_renderer/buckets.h"  // §7.2 phase 1: jak2 pass table
#include "game/graphics/opengl_renderer/loader/Loader.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/switch/run_log.h"

#if defined(DK_HOST_REPLAY)
const dkpool::PoolBuffer* dk_loader_buffer_find(GLuint id);  // test-defined
const LevelData* dktf_host_level(const char* name);          // test-defined
#define DKTF_LEVEL(loader, name) dktf_host_level(name)
#define DKTF_NEED_LOADER 0
#else
#include "common/dma/dma_copy.h"
#include "common/goal_constants.h"
#include "common/util/Serializer.h"
#define DKTF_LEVEL(loader, name) (loader)->get_tfrag3_level(name)
#define DKTF_NEED_LOADER 1
#endif

// T60: defined in background_common.cpp (external linkage) but not declared in its header.
std::array<math::Vector4f, 4> make_new_cam_mat(const math::Vector4f cam_T_w[4],
                                               const math::Vector4f persp[4],
                                               float fog_constant,
                                               float hvdf_z);

namespace {

// Per-geom tree caches, same shape as the GL renderer's m_cached_trees.
std::vector<dktf::TreeCacheDk> s_trees[tfrag3::TFRAG_GEOS];

}  // namespace

namespace dktf {

void discard_tree_cache() {
  // FIX 33: BufferPool chunks are pooled, not freed — dropping the cache IS
  // the discard (GL parity: TFragment::discard_tree_cache).
  for (auto& geom : s_trees) {
    geom.clear();
  }
  // T36b note: the time-of-day texture ids die with the cache (dktexgpu slots
  // are monotonic; T38 owns per-frame invalidation, not this function).
}

bool setup_for_level(const tfrag3::Level* lev_data, const char* level_name) {
  discard_tree_cache();
  const char* name = level_name ? level_name : "?";
  if (lev_data == nullptr) {
    switch_run_logf("[dk] tfrag setup: null level (%s)", name);
    return false;
  }
  dkpool::BufferPool* pool = dkdev::buffer_pool();
  if (pool == nullptr) {
    switch_run_logf("[dk] tfrag setup: no buffer pool (%s)", name);
    return false;
  }

  int trees = 0;
  for (int geom = 0; geom < tfrag3::TFRAG_GEOS; ++geom) {
    for (size_t tree_idx = 0; tree_idx < lev_data->tfrag_trees[geom].size(); ++tree_idx) {
      const auto& tree = lev_data->tfrag_trees[geom][tree_idx];
      TreeCacheDk cache;

      // vertices: PreloadedVertex array, 32 bytes each.
      const auto& verts = tree.packed_vertices.vertices;
      if (!verts.empty()) {
        const uint32_t bytes = uint32_t(verts.size() * sizeof(tfrag3::PreloadedVertex));
        dkpool::PoolBuffer pb = pool->acquire(bytes);
        if (!pb.ok()) {
          switch_run_logf("[dk] tfrag setup: verts acquire failed (tree %zu, geom %d)", tree_idx, geom);
          continue;  // skip THIS tree, keep the rest
        }
        // T81: pool is CpuUncached; direct write instead of a fenced GPU copy.
        memcpy(pb.cpu, verts.data(), bytes);
        cache.vert_gpu = pb.gpu;
        cache.vert_count = uint32_t(verts.size());
      }

      // indices: u32 each.
      const auto& inds = tree.unpacked.indices;
      if (!inds.empty()) {
        const uint32_t bytes = uint32_t(inds.size() * sizeof(uint32_t));
        dkpool::PoolBuffer pb = pool->acquire(bytes);
        if (!pb.ok()) {
          switch_run_logf("[dk] tfrag setup: indices acquire failed (tree %zu, geom %d)", tree_idx, geom);
          continue;
        }
        memcpy(pb.cpu, inds.data(), bytes);
        cache.idx_gpu = pb.gpu;
        cache.idx_count = uint32_t(inds.size());
      }

      // time-of-day palette (T36b): one zeroed 8192x1 RGBA8 upload so frame 1
      // has a valid texture; T38 uploads the real interpolated palette later.
      {
        static uint8_t s_tod_zeros[8192 * 4] = {};  // TIME_OF_DAY_COLOR_COUNT x RGBA8
        const uint32_t tod_id = dktexgpu::upload_rgba8(8192, 1, s_tod_zeros);
        if (tod_id != 0) {
          cache.tod_tex_id = int(tod_id);
        }
        // tod_id == 0: failure already logged at the source — leave -1, keep going.
      }
      cache.draws = &tree.draws;
      cache.vis = &tree.bvh;
      cache.use_strips = tree.use_strips;
      s_trees[geom].push_back(cache);
      ++trees;
    }
  }
  switch_run_logf("[dk] tfrag setup: level %s, trees=%d", name, trees);
  return true;
}

}  // namespace dktf

// ============================================================================================
// T60 (AI-assisted): P3 first visible tfrag draw — CPU half. Ports TFragment::render /
// handle_initialization / render_tree (opengl_renderer/background/TFragment.cpp) without GL.
// ============================================================================================
namespace {

using dktf::DrawCmd;

// T62: one entry per jak1 tfrag bucket, in bucket (= GL draw) order so the alpha passes are
// recorded after the opaque ones. sky = SkyBlendHandler bucket (sky packets before the tfrag).
// §7.2 phase 1: vis_copy = the bucket opens with the occlusion strings (only jak1
// TFRAG_LEVEL0); alpha = the pass's draws count into FrameDraws::alpha_draws.
using TK = tfrag3::TFragmentTreeKind;
struct BucketPass {
  int bucket;
  bool sky;
  bool vis_copy;
  bool alpha;
  TK k0, k1;
};
constexpr BucketPass kJak1Passes[] = {
    {6, false, true, false, TK::NORMAL, TK::LOWRES},       // TFRAG_LEVEL0
    {13, false, false, false, TK::NORMAL, TK::LOWRES},     // TFRAG_LEVEL1
    {32, true, false, true, TK::TRANS, TK::LOWRES_TRANS},  // TFRAG_TRANS0_AND_SKY_BLEND_LEVEL0
    {34, false, false, true, TK::DIRT, TK::DIRT},          // TFRAG_DIRT_LEVEL0
    {36, false, false, true, TK::ICE, TK::ICE},            // TFRAG_ICE_LEVEL0
    {39, true, false, true, TK::TRANS, TK::LOWRES_TRANS},  // TFRAG_TRANS1_AND_SKY_BLEND_LEVEL1
    {41, false, false, true, TK::DIRT, TK::DIRT},          // TFRAG_DIRT_LEVEL1
    {43, false, false, true, TK::ICE, TK::ICE},            // TFRAG_ICE_LEVEL1
};
// §7.2 phase 1 (AI-assisted): jak2 -- per level 0..5 one tfrag-l{n}-tfrag bucket (GL
// registers the NORMAL kind only, no LOWRES trees) and, in the later alpha group, one
// tfrag-t-l{n}-alpha bucket (TRANS). No dirt/ice/sky-blend passes and no occlusion
// strings in the buckets: jak2's vis data lives in the vis bucket (see capture_fog_jak2),
// exactly the buckets GL's GET_BUCKET_ID_FOR_LIST loops register. WATER (tfrag-w) is
// phase 2 (DKGL_TODO #4).
constexpr int kJak2Lvl(jak2::BucketId a, jak2::BucketId b, int i) {
  return (int)a + ((int)b - (int)a) * i;
}
constexpr BucketPass kJak2Passes[12] = {
    {kJak2Lvl(jak2::BucketId::TFRAG_L0_TFRAG, jak2::BucketId::TFRAG_L1_TFRAG, 0),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak2Lvl(jak2::BucketId::TFRAG_L0_TFRAG, jak2::BucketId::TFRAG_L1_TFRAG, 1),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak2Lvl(jak2::BucketId::TFRAG_L0_TFRAG, jak2::BucketId::TFRAG_L1_TFRAG, 2),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak2Lvl(jak2::BucketId::TFRAG_L0_TFRAG, jak2::BucketId::TFRAG_L1_TFRAG, 3),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak2Lvl(jak2::BucketId::TFRAG_L0_TFRAG, jak2::BucketId::TFRAG_L1_TFRAG, 4),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak2Lvl(jak2::BucketId::TFRAG_L0_TFRAG, jak2::BucketId::TFRAG_L1_TFRAG, 5),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak2Lvl(jak2::BucketId::TFRAG_T_L0_ALPHA, jak2::BucketId::TFRAG_T_L1_ALPHA, 0),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak2Lvl(jak2::BucketId::TFRAG_T_L0_ALPHA, jak2::BucketId::TFRAG_T_L1_ALPHA, 1),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak2Lvl(jak2::BucketId::TFRAG_T_L0_ALPHA, jak2::BucketId::TFRAG_T_L1_ALPHA, 2),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak2Lvl(jak2::BucketId::TFRAG_T_L0_ALPHA, jak2::BucketId::TFRAG_T_L1_ALPHA, 3),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak2Lvl(jak2::BucketId::TFRAG_T_L0_ALPHA, jak2::BucketId::TFRAG_T_L1_ALPHA, 4),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak2Lvl(jak2::BucketId::TFRAG_T_L0_ALPHA, jak2::BucketId::TFRAG_T_L1_ALPHA, 5),
     false, false, true, TK::TRANS, TK::TRANS},
};
// J3 (AI-assisted, jak3 bringup -- docs/deko3d/jak3-bucket-census.md §2): jak3 -- same
// shape as jak2 but jak3::LEVEL_MAX = 10 levels, so 10 TFRAG_L{n}_TFRAG (NORMAL) passes
// then 10 TFRAG_L{n}_ALPHA (TRANS) passes. GL registers the NORMAL tree kind only
// (init_bucket_renderers_jak3), exactly like jak2; note the enum name is TFRAG_L{n}_ALPHA
// (jak2 calls it TFRAG_T_L{n}_ALPHA). The fog/occlusion walk also takes 10 levels
// (dispatch_buckets_jak3 num_vis_to_copy = LEVEL_MAX), see capture_fog_gen2 below.
constexpr int kJak3Lvl(jak3::BucketId a, jak3::BucketId b, int i) {
  return (int)a + ((int)b - (int)a) * i;
}
constexpr BucketPass kJak3Passes[20] = {
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 0),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 1),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 2),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 3),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 4),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 5),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 6),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 7),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 8),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_TFRAG, jak3::BucketId::TFRAG_L1_TFRAG, 9),
     false, false, false, TK::NORMAL, TK::NORMAL},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 0),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 1),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 2),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 3),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 4),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 5),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 6),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 7),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 8),
     false, false, true, TK::TRANS, TK::TRANS},
    {kJak3Lvl(jak3::BucketId::TFRAG_L0_ALPHA, jak3::BucketId::TFRAG_L1_ALPHA, 9),
     false, false, true, TK::TRANS, TK::TRANS},
};
// Jak X (AI-assisted): same shape as jak2 -- 6 NORMAL then 6 TRANS passes per viewport, table in
// dk_jakx_buckets.h (viewport 1 only has data in split screen).
constexpr std::array<BucketPass, dkjakx::kTfragPasses.size()> build_jakx_passes() {
  std::array<BucketPass, dkjakx::kTfragPasses.size()> t{};
  for (int i = 0; i < (int)t.size(); i++) {
    const auto& p = dkjakx::kTfragPasses[i];
    const TK kind = p.alpha ? TK::TRANS : TK::NORMAL;
    t[i] = {p.bucket, false, false, p.alpha, kind, kind};
  }
  return t;
}
constexpr auto kJakXPasses = build_jakx_passes();
static_assert(kJakXPasses.size() == dkjakx::kTfragPasses.size());
constexpr int kNumPasses = sizeof(kJak1Passes) / sizeof(kJak1Passes[0]);
constexpr int kJak2NumPassesT = sizeof(kJak2Passes) / sizeof(kJak2Passes[0]);
constexpr int kJak3NumPassesT = sizeof(kJak3Passes) / sizeof(kJak3Passes[0]);
constexpr int kMaxOf3(int a, int b, int c) {
  return a > b ? (a > c ? a : c) : (b > c ? b : c);
}
constexpr int kJakXNumPassesT = (int)dkjakx::kTfragPasses.size();
constexpr int kMaxPasses =  // 24 (jak x)
    kMaxOf3(kJakXNumPassesT, kJak2NumPassesT, kMaxOf3(kNumPasses, kJak3NumPassesT, kNumPasses));
// The active table (defaults to jak1 so the file is safe before set_game, same pattern
// as dkgl_frame.cpp's s_bucket_ids).
const BucketPass* s_passes = kJak1Passes;
int s_pass_count = kNumPasses;
int s_init_gs_qwc = 2;  // size of the DIRECT that opens a tfrag init (GL init_gs_set_qwc)
bool s_viewport_offset = false;  // Jak X: GL shifts pc_camera by the viewport offset
constexpr int kJak1LevelMax = 2;                // jak1 LEVEL_MAX (num_vis_to_copy)
constexpr uint32_t kMaxDraws = 2500;            // keeps the frame cmd slice from overflowing
constexpr int kTodColors = 8192;                // TFragment::TIME_OF_DAY_COLOR_COUNT

struct Captured {
  bool valid = false;
  TfragPcPortData pc;
};
Captured s_cap[kMaxPasses];
uint8_t s_fog[4] = {0, 0, 0, 0};
dktf::FrameDraws s_frame;

// ---- R1 replay golden: a text list of what build_frame built, GPU addresses left out so the
// Switch and the host replay print the same bytes. Off (null) except for the dump frame/test.
std::string* s_golden = nullptr;

void gold(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void gold(const char* fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  s_golden->append(buf);
  s_golden->push_back('\n');
}

void gold_vec(const char* tag, const math::Vector4f* v, int n) {
  std::string line = tag;
  char buf[24];
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < 4; j++) {
      snprintf(buf, sizeof(buf), " %.9g", v[i][j]);
      line += buf;
    }
  }
  gold("%s", line.c_str());
}

uint32_t fnv1a(const void* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ ((const uint8_t*)p)[i]) * 16777619u;
  }
  return h;
}

#if !defined(DK_HOST_REPLAY)
int s_dump_wait = -1;  // frames with tfrag data still to skip before the dump; -1 = off
char s_dump_dir[96] = {};
bool s_dump_golden = false;  // the dump frame's build_frame writes the golden file

bool write_file(const char* path, const void* data, size_t n) {
  FILE* f = fopen(path, "wb");
  if (!f) {
    return false;
  }
  const bool ok = fwrite(data, 1, n, f) == n;
  return fclose(f) == 0 && ok;
}
#endif

bool looks_like_tfrag_init(const DmaFollower& d) {
  return d.current_tag_vifcode0().kind == VifCode::Kind::NOP &&
         d.current_tag_vifcode1().kind == VifCode::Kind::DIRECT &&
         d.current_tag_vifcode1().immediate == s_init_gs_qwc;
}

// The game's visibility strings of this frame, one per level (see capture_fog_gen2; jak1: walk_bucket).
uint8_t s_occ[10][128 * 16];
bool s_occ_valid[10] = {};
uint8_t s_occ_vp1[dkjakx::kLevels][dkjakx::kVisBytes];  // Jak X split screen, viewport 1
bool s_occ_vp1_valid[dkjakx::kLevels] = {};

// One bucket, same reads as TFragment::render (non-child mode). Returns true with
// out->pc filled when the bucket carried tfrag data.
bool walk_bucket(const void* data,
                 uint32_t slot,
                 uint32_t next,
                 bool vis_copy,
                 bool sky,
                 Captured* out) {
  DmaFollower d(data, slot);
  d.read_and_advance();  // the bucket's own NEXT (size 0)
  int guard = 0;
  auto at_end = [&] { return d.current_tag_offset() == next || ++guard > 20000; };
  if (d.current_tag().kind == DmaTag::Kind::CALL) {
    return false;  // renderer didn't run this frame
  }
  // T62: same skips as SkyBlendHandler::render (SkyRenderer.cpp) before its tfrag child.
  if (sky && d.current_tag().qwc == 8) {
    d.read_and_advance();  // set-display-gs-state
    while (!at_end() && d.current_tag().qwc == 6) {
      d.read_and_advance();  // sky blend setup
      d.read_and_advance();  // sky blend draw
    }
    for (int i = 0; i < 3 && !at_end(); i++) {
      d.read_and_advance();  // reset_alpha, reset_gs, empty
    }
  }
  if (vis_copy && d.current_tag_vifcode1().kind == VifCode::Kind::PC_PORT) {
    for (int i = 0; i < kJak1LevelMax && !at_end(); i++) {
      // FIX 202: the level's visibility string (GL TFragment.cpp bucket_for_vis_copy). A level that
      // is not active sends 16 bytes instead.
      const auto p = d.read_and_advance();
      if (p.size_bytes == 128 * 16) {
        memcpy(s_occ[i], p.data, 128 * 16);
        s_occ_valid[i] = true;
      }
      d.read_and_advance();
    }
  }
  if (d.current_tag().kind == DmaTag::Kind::CALL) {
    return false;
  }
  bool got = false;
  while (!at_end() && looks_like_tfrag_init(d)) {
    for (int i = 0; i < 5; i++) {  // setup_test, mat0, mat1, data, mscal
      d.read_and_advance();
    }
    auto pc = d.read_and_advance();
    if (pc.size_bytes == sizeof(TfragPcPortData)) {
      memcpy(&out->pc, pc.data, sizeof(TfragPcPortData));
      out->pc.level_name[11] = '\0';
      got = true;
    }
    d.read_and_advance();  // double-buffer setup
    while (!at_end() && d.current_tag_vifcode0().kind == VifCode::Kind::STCYCL) {
      d.read_and_advance();
    }
  }
  return got;
}

dkidx::IndexRing s_ring(4u << 20);  // FIX 193
uint32_t s_build = 0;

// ---- time-of-day palettes: one 8192x1 RGBA8 texture per tree, recycled -----------------
struct TodEntry {
  uint32_t id = 0;
  uint64_t load_id = 0;
  math::Vector<s32, 4> itimes[4];
  bool valid = false;
  uint32_t last_build = 0;
};
std::unordered_map<const tfrag3::TfragTree*, TodEntry> s_tod;
std::vector<uint32_t> s_tod_free;  // ids we own; never released (release leaks image memory)
std::vector<math::Vector<u8, 4>> s_tod_colors;

uint32_t tod_for(const LevelData* ld, const tfrag3::TfragTree& tree, const math::Vector<s32, 4>* it) {
  if (tree.colors.color_count == 0 || tree.colors.color_count > (u32)kTodColors) {
    return 0;
  }
  TodEntry& e = s_tod[&tree];
  e.last_build = s_build;
  if (e.id == 0) {
    if (!s_tod_free.empty()) {
      e.id = s_tod_free.back();
      s_tod_free.pop_back();
    } else {
      static uint8_t s_zeros[kTodColors * 4] = {};
      e.id = dktexgpu::upload_rgba8(kTodColors, 1, s_zeros);
      if (e.id == 0) {
        s_tod.erase(&tree);
        return 0;
      }
    }
    e.valid = false;
  }
  if (e.load_id != ld->load_id) {
    e.load_id = ld->load_id;
    e.valid = false;  // same address, different level load
  }
  if (!e.valid || tod_itimes_changed(e.itimes, it)) {
    s_tod_colors.resize(tree.colors.color_count);
    interp_time_of_day(it, tree.colors, s_tod_colors.data());
    if (dktexgpu::update_rgba8_deferred(e.id, tree.colors.color_count, 1, s_tod_colors.data())) {
      tod_itimes_store(e.itimes, it);
      e.valid = true;
    }
  }
  return e.id;
}

// The tree's palette on the GPU holds this frame's colors (false: upload failed, old or empty colors).
bool tod_ready(const tfrag3::TfragTree& tree, const math::Vector<s32, 4>* itimes) {
  const auto it = s_tod.find(&tree);
  return it != s_tod.end() && it->second.valid && !tod_itimes_changed(it->second.itimes, itimes);
}

void tod_evict_unused() {
  for (auto it = s_tod.begin(); it != s_tod.end();) {
    if (s_build - it->second.last_build > 300) {
      s_tod_free.push_back(it->second.id);
      it = s_tod.erase(it);
    } else {
      ++it;
    }
  }
}

// Pure port of setup_opengl_from_draw_mode + setup_tfrag_shader (background_common.cpp).
void fill_state(DrawMode m, DrawCmd* c) {
  c->clamp_s = m.get_clamp_s_enable();
  c->clamp_t = m.get_clamp_t_enable();
  c->filt = m.get_filt_enable();
  c->decal = m.get_decal();
  c->depth_test = m.get_zt_enable();
  c->depth_op = 0;
  if (c->depth_test) {
    switch (m.get_depth_test()) {
      case GsTest::ZTest::NEVER: c->depth_op = 3; break;
      case GsTest::ZTest::GEQUAL: c->depth_op = 1; break;
      case GsTest::ZTest::GREATER: c->depth_op = 2; break;
      default: c->depth_op = 0; break;  // ALWAYS
    }
  }
  c->blend = 0;
  if (m.get_ab_enable()) {
    switch (m.get_alpha_blend()) {
      case DrawMode::AlphaBlend::SRC_DST_SRC_DST: c->blend = 1; break;
      case DrawMode::AlphaBlend::SRC_0_SRC_DST: c->blend = 2; break;
      case DrawMode::AlphaBlend::SRC_0_FIX_DST: c->blend = 3; break;
      case DrawMode::AlphaBlend::SRC_DST_FIX_DST: c->blend = 4; break;
      case DrawMode::AlphaBlend::ZERO_SRC_SRC_DST: c->blend = 5; break;
      case DrawMode::AlphaBlend::SRC_0_DST_DST: c->blend = 6; break;
      default: c->blend = 0; break;  // DISABLED, SRC_SRC_SRC_SRC
    }
  }
  bool no_z_write = false;
  c->alpha_min = 0.f;
  c->afail_second = false;
  if (m.get_at_enable()) {
    if (m.get_alpha_test() == DrawMode::AlphaTest::GEQUAL) {
      c->alpha_min = m.get_aref() / 127.f;
      if (m.get_alpha_fail() == GsTest::AlphaFail::FB_ONLY) {
        if (m.get_depth_write_enable()) {
          c->afail_second = true;
          c->aref_second = c->alpha_min;
        } else {
          c->alpha_min = 0.f;
        }
      }
    } else if (m.get_alpha_test() == DrawMode::AlphaTest::NEVER &&
               m.get_alpha_fail() == GsTest::AlphaFail::FB_ONLY) {
      no_z_write = true;
    }
  }
  c->depth_write = m.get_depth_write_enable() && !no_z_write;
  c->no_discard = c->alpha_min <= 0.f;  // FIX 203: alpha is 0-4, the other limit is 10
}

}  // namespace

namespace dktf {

const FrameDraws& frame_draws() {
  return s_frame;
}

// ---- §7.2 phase 1 (AI-assisted): per-game pass tables ----

// J3 (AI-assisted, jak3 bringup): gen-2 vis/fog sizing. jak2 walks 6 levels of its
// BUCKET_2 (jak2::LEVEL_MAX), jak3 walks 10 (jak3::LEVEL_MAX, dispatch_buckets_jak3
// num_vis_to_copy). jak1 reads its fog from the default-regs chain instead (capture_chain
// below), so s_vis_bucket < 0 = the jak1 path.
static int s_occ_levels = 0;
static int s_vis_bucket = -1;
static int s_fog_levels = 0;  // vis packets in that bucket (jak x: more than the tfrag levels)

void set_game(GameVersion v) {
  s_init_gs_qwc = v == GameVersion::JakX ? 5 : 2;
  s_viewport_offset = v == GameVersion::JakX;
  if (v == GameVersion::JakX) {
    s_passes = kJakXPasses.data();
    s_pass_count = (int)kJakXPasses.size();
    s_occ_levels = dkjakx::kLevels;
    s_vis_bucket = dkjakx::kVisBucket;
  } else if (v == GameVersion::Jak2) {
    s_passes = kJak2Passes;
    s_pass_count = kJak2NumPassesT;
    s_occ_levels = 6;                              // jak2::LEVEL_MAX
    s_vis_bucket = (int)jak2::BucketId::BUCKET_2;
  } else if (v == GameVersion::Jak3) {
    s_passes = kJak3Passes;
    s_pass_count = kJak3NumPassesT;
    s_occ_levels = 10;                             // jak3::LEVEL_MAX
    s_vis_bucket = (int)jak3::BucketId::BUCKET_2;
  } else {
    s_passes = kJak1Passes;
    s_pass_count = kNumPasses;
    s_occ_levels = 0;
    s_vis_bucket = -1;
  }
  s_fog_levels = v == GameVersion::JakX ? dkjakx::kPrisLevels : s_occ_levels;
}

int pass_count() {
  return s_pass_count;
}

int pass_bucket(int pass) {
  return pass >= 0 && pass < s_pass_count ? s_passes[pass].bucket : -1;
}

void fill_draw_state(DrawMode m, DrawCmd* c) {
  fill_state(m, c);
}

// §7.2 phase 1 (jak2) / J3 (jak3): gen-2 fog source. GL's VisDataHandler (bucket
// BUCKET_2) takes the fog colour from the vif0 of each level's vis packet, overwriting per
// level (last wins); jak1 reads it from the default-regs chain behind the CALL head instead
// (below). AI-assisted: the same packets also carry each level's 128*16 byte occlusion
// string (GL VisDataHandler copies them into render_state->occlusion_vis[level]);
// tfrag/tie feed them to cull_check_all_slow. Cleared every frame like GL's reset. Flag
// sdmc:/gk_noocc.txt turns it off. J3: sized for jak3's 10 levels (jak2 uses 6; the count
// and the vis bucket id are picked by set_game).
#if defined(DK_HOST_REPLAY)
static bool s_host_occ = true;
void set_occlusion(bool on) {
  s_host_occ = on;
}
#endif
static bool occlusion_enabled() {
#if defined(__SWITCH__)
  static const bool s_on = access("sdmc:/gk_noocc.txt", F_OK) != 0;
  return s_on;
#elif defined(DK_HOST_REPLAY)
  return s_host_occ;
#else
  return true;
#endif
}

static void capture_fog_gen2(const void* data, uint32_t buckets_base) {
  for (int i = 0; i < s_occ_levels; i++) {
    s_occ_valid[i] = false;
  }
  for (bool& v : s_occ_vp1_valid) {
    v = false;
  }
  if (s_viewport_offset) {  // Jak X: one block of strings per viewport
    const auto views = dkjakx::parse_vis_bucket(data, buckets_base);
    memcpy(s_fog, &views.fog, 4);
    for (int i = 0; i < dkjakx::kLevels; i++) {
      if (views.occ[0][i]) {
        memcpy(s_occ[i], views.occ[0][i], dkjakx::kVisBytes);
        s_occ_valid[i] = true;
      }
      if (views.occ[1][i]) {
        memcpy(s_occ_vp1[i], views.occ[1][i], dkjakx::kVisBytes);
        s_occ_vp1_valid[i] = true;
      }
    }
    return;
  }
  DmaFollower d(data, buckets_base + 16 * s_vis_bucket);
  d.read_and_advance();  // the bucket's own NEXT (size 0)
  for (int i = 0; i < s_fog_levels && !d.ended(); i++) {
    auto p = d.read_and_advance();
    if (p.vifcode1().kind != VifCode::Kind::PC_PORT) {
      break;  // same stop as VisDataHandler::render
    }
    const u32 vif0 = p.vif0();
    memcpy(s_fog, &vif0, 4);
    if (i < s_occ_levels && p.size_bytes == 128 * 16) {
      memcpy(s_occ[i], p.data, 128 * 16);
      s_occ_valid[i] = true;
    }
    if (d.ended()) {
      break;
    }
    d.read_and_advance();  // size-0 terminator after every vis packet (GL asserts size 0)
  }
}

// Jak 1 is off unless sdmc:/gk_occ1.txt exists: its strings also hide far trees that are in plain
// view (seen in the emulator, same spot in every check), for only a few % less scenery.
static bool jak1_occlusion_wanted() {
#if defined(__SWITCH__)
  static const bool s_on = access("sdmc:/gk_occ1.txt", F_OK) == 0;
  return s_on;
#else
  return true;  // host test
#endif
}

const uint8_t* occlusion_string_level(int level, int view) {
  if (s_occ_levels == 0 && !jak1_occlusion_wanted()) {
    return nullptr;
  }
  if (level < 0 || level >= 10 || !occlusion_enabled()) {
    return nullptr;
  }
  if (view == 1) {
    return level < dkjakx::kLevels && s_occ_vp1_valid[level] ? s_occ_vp1[level] : nullptr;
  }
  return s_occ_valid[level] ? s_occ[level] : nullptr;
}

// The occlusion string of the level this tfrag pass draws, or nullptr when the game sent none / the
// flag is off. gen-2 (jak2/jak3): every group of passes runs over the levels in order. FIX 202: jak1
// has 2 levels and 8 passes, level 0 = passes 0 and 2-4, level 1 = passes 1 and 5-7 (kJak1Passes).
const uint8_t* occlusion_string(int pass) {
  if (s_occ_levels == 0) {
    return occlusion_string_level(pass == 1 || pass >= 5 ? 1 : 0);
  }
  if (s_viewport_offset) {  // Jak X: 12 passes per viewport
    return occlusion_string_level(pass % s_occ_levels,
                                  pass / (2 * dkjakx::kLevels));
  }
  return occlusion_string_level(pass % s_occ_levels);
}

void capture_chain(const void* data, uint32_t start_offset) {
  for (auto& c : s_cap) {
    c.valid = false;
  }
  for (bool& v : s_occ_valid) {  // FIX 202: like GL's reset, a string is only good for its own frame
    v = false;
  }
  if (data == nullptr) {
    return;
  }
  DmaFollower d(data, start_offset);
  uint32_t buckets_base;
  if (s_vis_bucket >= 0) {
    // §7.2 phase 1 (jak2) / J3 (jak3): gen-2 chains have no CALL head -- the bucket table
    // starts at the offset itself (GL dispatch_buckets_jak2 / dispatch_buckets_jak3
    // "buckets_base = current_tag_offset()").
    buckets_base = d.current_tag_offset();
    capture_fog_gen2(data, buckets_base);
  } else {
    if (d.current_tag().kind != DmaTag::Kind::CALL) {
      return;  // not a game frame chain
    }
    buckets_base = d.current_tag_offset() + 16;
    d.read_and_advance();  // CALL to the default-regs chain
    if (d.current_tag().kind != DmaTag::Kind::CNT) {
      return;
    }
    auto regs = d.read_and_advance();
    if (regs.size_bytes > 148) {
      memcpy(s_fog, regs.data + 144, 4);  // same bytes as SharedRenderState::fog_color
    }
  }
  for (int i = 0; i < s_pass_count; i++) {
    const uint32_t slot = buckets_base + 16 * s_passes[i].bucket;
    s_cap[i].valid = walk_bucket(data, slot, slot + 16, s_passes[i].vis_copy,
                                 s_passes[i].sky, &s_cap[i]);
  }
#if !defined(DK_HOST_REPLAY)
  // R1: save this frame's whole DMA chain (relocated copy, same format as the GL debug dump).
  if (s_dump_wait >= 0 && s_cap[0].valid && s_dump_wait-- == 0) {
    FixedChunkDmaCopier copier(EE_MAIN_MEM_SIZE);
    copier.run(data, start_offset);
    Serializer ser;
    copier.serialize_last_result(ser);
    const auto out = ser.get_save_result();
    char path[128];
    snprintf(path, sizeof(path), "%s/dk_replay.dma", s_dump_dir);
    const bool ok = write_file(path, out.first, out.second);
    switch_run_logf("[dk] replay dump: %s %zu bytes %s", path, out.second, ok ? "ok" : "FAILED");
    s_dump_golden = ok;
  }
#endif
}

void set_golden(std::string* out) {
  s_golden = out;
}

#if !defined(DK_HOST_REPLAY)
void arm_replay_dump(const char* dir, int frames) {
  snprintf(s_dump_dir, sizeof(s_dump_dir), "%s", dir);
  s_dump_wait = frames;
  switch_run_logf("[dk] replay dump armed: %s after %d tfrag frames", dir, frames);
}
#endif

// FIX 158: a tfrag tree whose GPU vertex buffer never uploaded (the loader's pool acquire
// failed when the level staged; LoaderStages stores id 0 and never retries) is skipped
// silently forever -- like the tie path's Catacombs "tunnel disappears" hole. Log each
// missing tree ONCE per session so gk_run_log.txt names the exact hole.
static void log_missing_vb(const char* what, const char* level, int geom, size_t t) {
  static std::unordered_set<std::string> s_logged;
  char key[96];
  snprintf(key, sizeof(key), "%s:%s:%d:%zu", what, level, geom, t);
  if (s_logged.insert(key).second) {
    switch_run_logf("[dk] %s tree MISSING GPU vertex buffer: level '%s' geo %d tree %zu"
                    " -- never uploaded (pool full at load, FIX 158 log)",
                    what, level, geom, (unsigned)t);
  }
}

void build_frame(Loader* loader) {
  s_frame.cams.clear();
  s_frame.draws.clear();
  s_frame.tris = 0;
  s_frame.dropped = 0;
  s_frame.alpha_draws = 0;
  memcpy(s_frame.fog_rgba, s_fog, 4);
  bool any = false;
  for (const auto& c : s_cap) {
    any = any || c.valid;
  }
  if ((DKTF_NEED_LOADER && loader == nullptr) || !any) {
    return;
  }
#if !defined(DK_HOST_REPLAY)
  std::string golden;
  if (s_dump_golden) {
    s_golden = &golden;
  }
#endif
  if (s_golden) {
    gold("dktf-golden v1");
    gold("fog %u %u %u %u", s_fog[0], s_fog[1], s_fog[2], s_fog[3]);
  }
  s_build++;
  dkpool::BufferPool* pool = dkdev::buffer_pool();
  s_ring.begin(pool);
  uint32_t ring_used = 0;
  static std::vector<u8> vis;
  static std::vector<std::pair<int, int>> groups;
  static std::vector<u32> idx;

  for (int b = 0; b < s_pass_count; b++) {
    if (!s_cap[b].valid) {
      continue;
    }
    const auto& cam = s_cap[b].pc.camera;
    const LevelData* ld = DKTF_LEVEL(loader, s_cap[b].pc.level_name);
    if (ld == nullptr || !ld->level) {
      if (s_golden) {
        gold("pass %d level %s missing", b, s_cap[b].pc.level_name);
      }
      continue;
    }
    const uint8_t cam_idx = (uint8_t)s_frame.cams.size();
    CamParams cp;
    memcpy(cp.camera, cam.camera, sizeof(cp.camera));
    const auto pcm = make_new_cam_mat(cam.rot, cam.perspective, cam.fog.x(), cam.hvdf_off.z());
    memcpy(cp.pc_camera, pcm.data(), sizeof(cp.pc_camera));
    if (s_viewport_offset) {
      dkjakx::apply_viewport_offset(cp.pc_camera, cam.hvdf_off.x(), cam.hvdf_off.y());
    }
    cp.hvdf_off = cam.hvdf_off;
    cp.trans = cam.trans;
    cp.fog = cam.fog;
    s_frame.cams.push_back(cp);
    if (s_golden) {
      gold("pass %d bucket %d level %s cam %u", b, s_passes[b].bucket, s_cap[b].pc.level_name,
           cam_idx);
      gold_vec("camera", cp.camera, 4);
      gold_vec("pc_camera", cp.pc_camera, 4);
      gold_vec("hvdf_trans_fog", &cp.hvdf_off, 3);
    }

    // Step 6 (AI-assisted): honour (lod-force-tfrag) from pc-settings (pc-renderer-tree-set-lod).
    // 0 = highest detail; the debug menu "Worst quality" preset uses 2. Clamped to what
    // the fr3 provides so a bad setting can never index past tfrag_vertex_data.
    const int geom = std::clamp(Gfx::g_global_settings.lod_tfrag, 0, tfrag3::TFRAG_GEOS - 1);
    static int s_geom_logged = -1;
    if (s_geom_logged != geom) {
      s_geom_logged = geom;
      switch_run_logf("[dk] tfrag geom tier %d (lod-force-tfrag %d)", geom,
                      Gfx::g_global_settings.lod_tfrag);
    }
    const auto& trees = ld->level->tfrag_trees[geom];
    for (size_t t = 0; t < trees.size(); t++) {
      const auto& tree = trees[t];
      if (tree.kind != s_passes[b].k0 && tree.kind != s_passes[b].k1) {
        continue;
      }
      if (t >= ld->tfrag_vertex_data[geom].size()) {
        continue;
      }
      const dkpool::PoolBuffer* vb = dk_loader_buffer_find(ld->tfrag_vertex_data[geom][t]);
      if (vb == nullptr || tree.unpacked.indices.empty()) {
        if (vb == nullptr && !tree.unpacked.indices.empty()) {
          log_missing_vb("tfrag", s_cap[b].pc.level_name, geom, t);
        }
        if (s_golden) {
          gold("skip pass %d tree %zu %s", b, t, vb ? "no-indices" : "no-vertex-buffer");
        }
        continue;
      }
      const uint32_t tod = tod_for(ld, tree, cam.itimes);
      if (tod == 0) {
        if (s_golden) {
          gold("skip pass %d tree %zu no-tod", b, t);
        }
        continue;
      }
      if (vis.size() < tree.bvh.vis_nodes.size()) {
        vis.resize(tree.bvh.vis_nodes.size());
      }
      cull_check_all_slow(cam.planes, tree.bvh.vis_nodes, dktf::occlusion_string(b), vis.data());
      // FIX 203: draws whose alpha test can never fail, if the palette on the GPU is a good one.
      const u8* opaque = nullptr;
      const auto& opaque_trees = ld->dk_prep.tfrag_opaque[geom];
      if (t < opaque_trees.size() && opaque_trees[t].size() == tree.draws.size() &&
          tod_ready(tree, cam.itimes) && dkprep::full_vertex_alpha(cam.itimes)) {
        opaque = opaque_trees[t].data();
      }
      groups.resize(tree.draws.size());
      if (idx.size() < tree.unpacked.indices.size()) {  // T86: grow only; shrinking then
        idx.resize(tree.unpacked.indices.size());     // regrowing zero-filled MBs per tree
      }
      u32 tris = 0;
      const u32 n = make_index_list_from_vis_string(groups.data(), idx.data(), tree.draws, vis,
                                                    tree.unpacked.indices.data(), &tris);
      const uint32_t bytes = n * 4;
      if (s_golden) {
        gold("tree pass %d t %zu kind %d idx %u tris %u hash %08x", b, t, (int)tree.kind, n, tris,
             fnv1a(idx.data(), bytes));
      }
      uint64_t idx_gpu = 0;
      uint8_t* idx_cpu = s_ring.reserve(pool, bytes, &idx_gpu);
      if (idx_cpu == nullptr) {
        s_frame.dropped += (uint32_t)tree.draws.size();
        if (s_golden) {
          gold("drop pass %d tree %zu ring-full", b, t);
        }
        continue;  // GPU memory pool full
      }
      const uint32_t base = ring_used;  // only for the golden text
      ring_used += (bytes + 255) & ~255u;
      memcpy(idx_cpu, idx.data(), bytes);
      s_frame.tris += tris;

      for (size_t i = 0; i < tree.draws.size(); i++) {
        if (groups[i].second == 0) {
          continue;
        }
        if (s_frame.draws.size() >= kMaxDraws) {
          s_frame.dropped++;
          continue;
        }
        const auto& draw = tree.draws[i];
        DrawCmd c;
        c.vert_gpu = vb->gpu;
        c.vert_bytes = vb->capacity;
        c.idx_gpu = idx_gpu + (uint64_t)groups[i].first * 4;
        c.idx_count = (uint32_t)groups[i].second;
        if (draw.tree_tex_id >= 0 && (size_t)draw.tree_tex_id < ld->textures.size()) {
          c.tex_id = ld->textures[draw.tree_tex_id];
        } else if (draw.tree_tex_id < 0) {  // §7.0 F: animated texture slot
          c.tex_id = dkgl::anim_slot_dk_tex(-(draw.tree_tex_id + 1));
        }
        c.tod_id = tod;
        c.strips = tree.use_strips;
        c.cam = cam_idx;
        c.range = (uint8_t)b;  // §7.2 phase 1: record split tag
        fill_state(draw.mode, &c);
        if (opaque != nullptr) {  // s_viewport_offset = Jak X; the others only skip the alpha test
          apply_marks(&c, s_viewport_offset ? opaque[i] : (opaque[i] & dkprep::kNeverFails));
        }
        s_frame.draws.push_back(c);
        if (s_golden) {
          gold("draw pass %d t %zu i %zu tex %d ofs %u n %u strips %d st %d%d%d%d z %d/%u/%d "
               "blend %u amin %.6g afail %d %.6g",
               b, t, i, draw.tree_tex_id, base + groups[i].first * 4, c.idx_count, c.strips,
               c.clamp_s, c.clamp_t, c.filt, c.decal, c.depth_test, c.depth_op, c.depth_write,
               c.blend, c.alpha_min, c.afail_second, c.aref_second);
        }
        if (s_passes[b].alpha) {
          s_frame.alpha_draws++;
        }
      }
    }
  }
  tod_evict_unused();
  if (s_golden) {
    gold("sum draws %zu tris %u dropped %u alpha %u", s_frame.draws.size(), s_frame.tris,
         s_frame.dropped, s_frame.alpha_draws);
  }
#if !defined(DK_HOST_REPLAY)
  if (s_dump_golden) {
    s_dump_golden = false;
    s_golden = nullptr;
    char path[128];
    snprintf(path, sizeof(path), "%s/dk_replay.golden.txt", s_dump_dir);
    const bool ok = write_file(path, golden.data(), golden.size());
    switch_run_logf("[dk] replay golden: %s %zu bytes, %zu draws %s", path, golden.size(),
                    s_frame.draws.size(), ok ? "ok" : "FAILED");
  }
#endif
}

}  // namespace dktf
#endif  // __SWITCH__ || DK_HOST_REPLAY
