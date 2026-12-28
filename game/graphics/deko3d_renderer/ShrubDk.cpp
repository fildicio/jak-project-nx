#include "game/graphics/deko3d_renderer/ShrubDk.h"

// T70/T71 (AI-assisted): deko3d shrub CPU half, cloned from TFragmentDk.cpp. Port of GL
// Shrub::render + render_tree (no culling, strips only; jak2 proto-vis mask like GL).
// DK_HOST_REPLAY: test/test_dk_shrub_replay.cpp compiles this file on the Mac.
#if defined(__SWITCH__) || defined(DK_HOST_REPLAY)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#if defined(__SWITCH__)
#include <unistd.h>
#endif
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common/dma/dma_chain_read.h"
#include "common/versions/versions.h"  // §7.2 phase 1: set_game pick

#include "game/graphics/deko3d_renderer/dk_buffer_pool.h"
#include "game/graphics/deko3d_renderer/dk_index_ring.h"
#include "game/graphics/deko3d_renderer/dk_proto_vis.h"
#include "game/graphics/deko3d_renderer/dk_shrub_dist.h"
#include "game/graphics/deko3d_renderer/dk_texture_gpu.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/loader/Loader.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/switch/run_log.h"

#if defined(DK_HOST_REPLAY)
const dkpool::PoolBuffer* dk_loader_buffer_find(GLuint id);  // test-defined
const LevelData* dktf_host_level(const char* name);          // test-defined
#define DKSH_LEVEL(loader, name) dktf_host_level(name)
#define DKSH_NEED_LOADER 0
#else
#define DKSH_LEVEL(loader, name) (loader)->get_tfrag3_level(name)
#define DKSH_NEED_LOADER 1
#endif

// Defined in background_common.cpp, not declared in its header (same as TFragmentDk.cpp).
std::array<math::Vector4f, 4> make_new_cam_mat(const math::Vector4f cam_T_w[4],
                                               const math::Vector4f persp[4],
                                               float fog_constant,
                                               float hvdf_z);

namespace {

constexpr uint32_t kMaxDraws = 500;  // village1 = 47; small: shares the frame cmd slice with tfrag
constexpr int kTodColors = 8192;      // Shrub TIME_OF_DAY_COLOR_COUNT (same as tfrag)

struct Captured {
  TfragPcPortData pc;
  std::vector<u8> proto_mask;  // jak2: hidden proto names (dk_proto_vis.h)
  bool valid = false;
};
// §7.2 phase 1 (jak2) / J3 (jak3): per-game bucket pick (defaults to jak1, like
// dkgl_frame.cpp). s_jak2_style = the gen-2 DMA shape (jak2 AND jak3): proto-vis packet
// after the pc data, no CALL head.
const int* s_buckets = dkshrub::kJak1Buckets;
int s_pass_count = dkshrub::kNumPasses;
bool s_jak2_style = false;
bool s_viewport_offset = false;  // Jak X: GL shifts pc_camera by the viewport offset
std::unordered_map<const tfrag3::ShrubTree*, dkprotovis::Cache> s_pv;
// FIX 219: the original draw distances, per proto of the tree
struct DistCache {
  uint64_t load_id = UINT64_MAX;
  uint32_t seen = 0;
  std::vector<dkshrubdist::Range> ranges;
};
std::unordered_map<const tfrag3::ShrubTree*, DistCache> s_dist;
Captured s_cap[dkshrub::kMaxPasses];
dktf::FrameDraws s_frame;

// Same reads as GL Shrub::render for jak1. true = the bucket had shrub data.
bool walk_bucket(const void* data, uint32_t slot, uint32_t next, Captured* out) {
  DmaFollower d(data, slot);
  d.read_and_advance();  // the bucket's own NEXT (size 0)
  if (d.current_tag().kind == DmaTag::Kind::CALL) {
    return false;  // renderer didn't run this frame
  }
  if (d.current_tag_offset() == next) {
    return false;
  }
  auto pc = d.read_and_advance();
  if (pc.size_bytes != sizeof(TfragPcPortData)) {
    return false;
  }
  memcpy(&out->pc, pc.data, sizeof(TfragPcPortData));
  out->pc.level_name[11] = '\0';
  out->proto_mask.clear();
  if (s_jak2_style && d.current_tag_offset() != next) {
    // GL Shrub::render: the gen-2 games (jak2, jak3) send the proto-vis mask right after
    // the pc-port data.
    auto mask = d.read_and_advance();
    dkprotovis::copy_mask(mask.data, mask.size_bytes, &out->proto_mask);
  }
  return true;
}

dkidx::IndexRing s_ring(1u << 20);  // FIX 193
uint32_t s_build = 0;

bool shrub_cull_enabled() {
#if defined(__SWITCH__)
  static const bool s_on = access("sdmc:/gk_noshrubcull.txt", F_OK) != 0;
  return s_on;
#else
  return true;
#endif
}

// #b (AI-assisted, Switch perf): distance/fog cull on top of the frustum cull.
// sdmc:/gk_noshrubdistcull.txt draws every frustum-visible chunk (A/B on HW).
bool shrub_dist_cull_enabled() {
#if defined(__SWITCH__)
  static const bool s_on = access("sdmc:/gk_noshrubdistcull.txt", F_OK) != 0;
  return s_on;
#else
  return true;
#endif
}

// ---- time-of-day palettes (copy of TFragmentDk.cpp's, keyed by ShrubTree) ----
struct TodEntry {
  uint32_t id = 0;
  uint64_t load_id = 0;
  math::Vector<s32, 4> itimes[4];
  bool valid = false;
  uint32_t last_build = 0;
};
std::unordered_map<const tfrag3::ShrubTree*, TodEntry> s_tod;
std::vector<uint32_t> s_tod_free;
std::vector<math::Vector<u8, 4>> s_tod_colors;

uint32_t tod_for(const LevelData* ld,
                 const tfrag3::ShrubTree& tree,
                 const math::Vector<s32, 4>* it) {
  const auto& colors = tree.time_of_day_colors;
  if (colors.color_count == 0 || colors.color_count > (u32)kTodColors) {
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
    e.valid = false;
  }
  if (!e.valid || tod_itimes_changed(e.itimes, it)) {
    s_tod_colors.resize(colors.color_count);
    interp_time_of_day(it, colors, s_tod_colors.data());
    if (dktexgpu::update_rgba8_deferred(e.id, colors.color_count, 1, s_tod_colors.data())) {
      tod_itimes_store(e.itimes, it);
      e.valid = true;
    }
  }
  return e.id;
}

// This frame's colors are on the GPU, with full vertex alpha.
bool tod_full(const tfrag3::ShrubTree& tree, const math::Vector<s32, 4>* it) {
  const auto e = s_tod.find(&tree);
  return e != s_tod.end() && e->second.valid && !tod_itimes_changed(e->second.itimes, it) &&
         dkprep::full_vertex_alpha(it);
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

}  // namespace

namespace dkshrub {

void capture_chain(const void* data, uint32_t start_offset) {
  for (auto& c : s_cap) {
    c.valid = false;
  }
  if (data == nullptr) {
    return;
  }
  DmaFollower d(data, start_offset);
  uint32_t buckets_base;
  if (s_jak2_style) {
    // §7.2 phase 1 (jak2) / J3 (jak3): gen-2 chains have no CALL head -- the bucket table
    // starts at the offset itself (GL dispatch_buckets_jak2 / dispatch_buckets_jak3).
    buckets_base = d.current_tag_offset();
  } else {
    if (d.current_tag().kind != DmaTag::Kind::CALL) {
      return;  // not a game frame chain
    }
    buckets_base = d.current_tag_offset() + 16;
  }
  for (int i = 0; i < s_pass_count; i++) {
    const uint32_t slot = buckets_base + 16 * s_buckets[i];
    s_cap[i].valid = walk_bucket(data, slot, slot + 16, &s_cap[i]);
  }
}

const TfragPcPortData* captured_pc(int pass) {
  if (pass < 0 || pass >= s_pass_count || !s_cap[pass].valid) {
    return nullptr;
  }
  return &s_cap[pass].pc;
}

const dktf::FrameDraws& frame_draws() {
  return s_frame;
}

// FIX 158: a shrub tree whose GPU vertex buffer never uploaded (loader pool acquire
// failed at stage time; id 0 is never retried) is skipped silently forever. Log each
// missing tree ONCE per session, like the tie/tfrag paths.
static void log_missing_vb(const char* level, size_t t) {
  static std::unordered_set<std::string> s_logged;
  char key[96];
  snprintf(key, sizeof(key), "shrub:%s:%zu", level, t);
  if (s_logged.insert(key).second) {
    switch_run_logf("[dk] shrub tree MISSING GPU vertex buffer: level '%s' tree %zu"
                    " -- never uploaded (pool full at load, FIX 158 log)",
                    level, (unsigned)t);
  }
}

void build_frame(Loader* loader) {
  // same as TieDk: record_list fogs with f.fog_rgba, taken from tfrag (built first) (AI-assisted)
  memcpy(s_frame.fog_rgba, dktf::frame_draws().fog_rgba, 4);
  s_frame.cams.clear();
  s_frame.draws.clear();
  s_frame.tris = 0;
  s_frame.dropped = 0;
  s_frame.alpha_draws = 0;
  bool any = false;
  for (const auto& c : s_cap) {
    any = any || c.valid;
  }
  if ((DKSH_NEED_LOADER && loader == nullptr) || !any) {
    return;
  }
  s_build++;
  dkpool::BufferPool* pool = dkdev::buffer_pool();
  s_ring.begin(pool);
  static std::vector<std::pair<int, int>> groups;
  static std::vector<u32> idx;

  for (int b = 0; b < s_pass_count; b++) {
    if (!s_cap[b].valid) {
      continue;
    }
    const auto& cam = s_cap[b].pc.camera;
    const LevelData* ld = DKSH_LEVEL(loader, s_cap[b].pc.level_name);
    if (ld == nullptr || !ld->level) {
      continue;
    }
    const uint8_t cam_idx = (uint8_t)s_frame.cams.size();
    dktf::CamParams cp;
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

    // #b (AI-assisted, Switch perf): distance/fog cull inputs, same math as
    // shrub.vert. A vertex's fogginess saturates (max fog) exactly when
    // f = W + hvdf_off.w <= fog_min, with W = pc_camera w-row applied to
    // (position - cam_trans) -- f is affine, so the NEAREST vertex of a chunk
    // decides and the bounding sphere bounds it precisely. A fully-fogged chunk
    // can only paint solid fog_color, like the fully-fogged tfrag/tie that still
    // draw, so skipping it is invisible unless the level's fog never saturates:
    // the fog_min <= 8 guard (>= 97% mix) keeps no-fog levels drawing everything.
    const float fw0 = cp.pc_camera[0].w();
    const float fw1 = cp.pc_camera[1].w();
    const float fw2 = cp.pc_camera[2].w();
    const float fw3 = cp.pc_camera[3].w();
    const float grad_w = std::sqrt(fw0 * fw0 + fw1 * fw1 + fw2 * fw2);
    const float fog_min = cp.fog.y();
    const float hvdf_w = cp.hvdf_off.w();
    const bool fog_cull = s_jak2_style && shrub_cull_enabled() && shrub_dist_cull_enabled() &&
                          fog_min <= 8.f && grad_w > 1e-6f;
    static float s_logged_fog = -1e30f;
    if (fog_cull && fog_min != s_logged_fog) {
      switch_run_logf("[dk] shrub fog cull ON (fog_min %.0f, fog_off %.0f, grad %.3f)",
                      fog_min, hvdf_w, grad_w);
      s_logged_fog = fog_min;
    }

    const auto& trees = ld->level->shrub_trees;
    for (size_t t = 0; t < trees.size() && t < ld->shrub_vertex_data.size(); t++) {
      const auto& tree = trees[t];
      const dkpool::PoolBuffer* vb = dk_loader_buffer_find(ld->shrub_vertex_data[t]);
      if (vb == nullptr || tree.indices.empty()) {
        if (vb == nullptr && !tree.indices.empty()) {
          log_missing_vb(s_cap[b].pc.level_name, t);
        }
        continue;
      }
      const uint32_t tod = tod_for(ld, tree, cam.itimes);
      if (tod == 0) {
        continue;
      }
      // FIX 193: made by the loader thread, so the plants are there on the level's first frame.
      if (t >= ld->dk_prep.shrub.size() ||
          ld->dk_prep.shrub[t].chunks.size() != tree.static_draws.size()) {
        s_frame.dropped += (uint32_t)tree.static_draws.size();
        continue;
      }
      const u8* marks =  // s_viewport_offset = Jak X
          s_viewport_offset
              ? dkprep::usable_marks(ld->dk_prep.shrub_marks, t, tree.static_draws.size(),
                                     tod_full(tree, cam.itimes))
              : nullptr;
      const dkprep::ShrubTreeChunks& ic = ld->dk_prep.shrub[t];
      // FIX 191 (AI-assisted, Switch perf): jak1 too. Its shrub packet carries the same camera
      // planes as tie (add-pc-tfrag3-data), which already culls with them. Before, jak1 drew every
      // plant of both levels each frame (village2 + rolling: 5 ms GPU, 2.7 ms CPU).
      const bool cull = shrub_cull_enabled();
      const std::vector<dkshrubdist::Range>* ranges = nullptr;
      if (s_viewport_offset && cull && shrub_dist_cull_enabled()) {  // FIX 219, Jak X
        DistCache& dc = s_dist[&tree];
        if (dc.load_id != ld->load_id) {
          dc.load_id = ld->load_id;
          dc.seen = 0;
        }
        const uint32_t before = dc.seen;
        dkshrubdist::table().lookup(tree.proto_names, &dc.seen, &dc.ranges);
        if (before != dc.seen) {
          const auto known = std::count_if(dc.ranges.begin(), dc.ranges.end(),
                                           [](const auto& r) { return r.far_dist < 1e29f; });
          switch_run_logf("[dk] shrub distances: %s, %d of %d plant types known",
                          s_cap[b].pc.level_name, (int)known, (int)dc.ranges.size());
        }
        ranges = &dc.ranges;
      }
      groups.resize(tree.static_draws.size());
      if (idx.size() < ic.sorted.size()) {
        idx.resize(ic.sorted.size());
      }
      u32 n = 0;
      for (size_t di = 0; di < tree.static_draws.size(); di++) {
        const uint32_t first = n;
        const u16 proto = tree.static_draws[di].proto_idx;
        const dkshrubdist::Range* range =
            ranges != nullptr && proto < ranges->size() ? &(*ranges)[proto] : nullptr;
        for (const dkprep::ShrubChunk& c : ic.chunks[di]) {
          bool keep = !cull || sphere_in_view_ref(c.sphere, cam.planes);
          if (keep && fog_cull) {
            // max f over the chunk = f(center) + r * |grad f|: past fog saturation,
            // every vertex is max-fogged, so the chunk cannot be seen. Cull it.
            const float dx = c.sphere.x() - cp.trans.x();
            const float dy = c.sphere.y() - cp.trans.y();
            const float dz = c.sphere.z() - cp.trans.z();
            const float f = hvdf_w + fw3 + fw0 * dx + fw1 * dy + fw2 * dz +
                            c.sphere.w() * grad_w;
            keep = f > fog_min;
          }
          u32 count = c.count;
          if (keep && range != nullptr) {
            const float dx = c.sphere.x() - cp.trans.x();
            const float dy = c.sphere.y() - cp.trans.y();
            const float dz = c.sphere.z() - cp.trans.z();
            const int q = dkshrubdist::quarters(
                std::sqrt(dx * dx + dy * dy + dz * dz) - c.sphere.w(), *range);
            keep = q > 0;
            count = q > 0 ? c.quarter[q - 1] : 0;
          }
          if (keep) {
            memcpy(&idx[n], &ic.sorted[c.begin], count * sizeof(u32));
            n += count;
            s_frame.tris += (uint32_t)((uint64_t)c.tris * count / std::max(c.count, 1u));
          }
        }
        groups[di] = {(int)first, (int)(n - first)};
      }
      const auto& gr = groups;
      const uint32_t bytes = n * 4;
      if (n == 0) {
        continue;
      }
      uint64_t idx_gpu = 0;
      uint8_t* idx_cpu = s_ring.reserve(pool, bytes, &idx_gpu);
      if (idx_cpu == nullptr) {
        s_frame.dropped += (uint32_t)tree.static_draws.size();
        continue;  // GPU memory pool full
      }
      memcpy(idx_cpu, idx.data(), bytes);
      const std::vector<u8>* pv = nullptr;
      if (s_jak2_style) {
        pv = &dkprotovis::update(&s_pv[&tree], ld->load_id, tree.proto_names,
                                 s_cap[b].proto_mask);
      }

      for (size_t i = 0; i < tree.static_draws.size(); i++) {
        if (gr[i].second == 0) {
          continue;
        }
        const u16 proto = tree.static_draws[i].proto_idx;
        if (pv && proto < pv->size() && !(*pv)[proto]) {
          continue;  // GL Shrub: proto hidden by the game this frame
        }
        if (s_frame.draws.size() >= kMaxDraws) {
          s_frame.dropped++;
          continue;
        }
        const auto& draw = tree.static_draws[i];
        dktf::DrawCmd c;
        c.vert_gpu = vb->gpu;
        c.vert_bytes = vb->capacity;
        c.idx_gpu = idx_gpu + (uint64_t)gr[i].first * 4;
        c.idx_count = (uint32_t)gr[i].second;
        if (draw.tree_tex_id < ld->textures.size()) {
          c.tex_id = ld->textures[draw.tree_tex_id];
        }
        c.tod_id = tod;
        c.strips = true;  // GL Shrub always draws GL_TRIANGLE_STRIP
        c.cam = cam_idx;
        c.range = (uint8_t)b;  // §7.2 phase 1: record split tag
        dktf::fill_draw_state(draw.mode, &c);
        if (marks != nullptr) {
          dktf::apply_marks(&c, marks[i]);
        }
        s_frame.draws.push_back(c);
      }
    }
  }
  tod_evict_unused();
}

// ---- §7.2 phase 1 (jak2) / J3 (jak3): per-game bucket tables ----

void set_game(GameVersion v) {
  // J3: jak3 shares jak2's shrub DMA shape (proto-vis packet, no CALL head), so the
  // gen-2 flag covers both.
  s_jak2_style = v == GameVersion::Jak2 || v == GameVersion::Jak3 || v == GameVersion::JakX;
  s_viewport_offset = v == GameVersion::JakX;
  if (v == GameVersion::JakX) {
    s_buckets = kJakXBuckets.data();
    s_pass_count = kJakXNumPasses;
  } else if (v == GameVersion::Jak3) {
    s_buckets = kJak3Buckets;
    s_pass_count = kJak3NumPasses;
  } else if (v == GameVersion::Jak2) {
    s_buckets = kJak2Buckets;
    s_pass_count = kJak2NumPasses;
  } else {
    s_buckets = kJak1Buckets;
    s_pass_count = kNumPasses;
  }
}

int pass_count() {
  return s_pass_count;
}

int pass_bucket(int pass) {
  return pass >= 0 && pass < s_pass_count ? s_buckets[pass] : -1;
}

}  // namespace dkshrub
#endif  // __SWITCH__ || DK_HOST_REPLAY
