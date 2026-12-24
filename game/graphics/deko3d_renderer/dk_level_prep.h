#pragma once
// FIX 193 (AI-assisted): per-level data the deko3d renderers need, made ONCE by the loader thread
// (core 3 on the Switch) right after the level is unpacked. Pure logic, host tested.
//
// Shrub chunks used to be built on the render thread, a few draws per frame (FIX 164), so the plants
// of a new level stayed invisible for its first ~15 frames.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "common/custom_data/Tfrag3Data.h"

namespace dkprep {

constexpr uint32_t kChunkIdx = 600;
constexpr u32 kRestart = 0xFFFFFFFFu;

// Shrubs have no visibility structure in the fr3, so each draw's strips are sorted spatially (Morton
// order of the strip centres) and grouped into chunks of ~kChunkIdx indices with a bounding sphere;
// per frame only the chunks inside the view are drawn.
struct ShrubChunk {
  uint32_t begin = 0;  // into ShrubTreeChunks::sorted
  uint32_t count = 0;
  uint32_t tris = 0;  // FIX 191: real triangles, for the log
  math::Vector4f sphere;
};
struct ShrubTreeChunks {
  std::vector<u32> sorted;  // strips regrouped by chunk, each strip ends with a restart index
  std::vector<std::vector<ShrubChunk>> chunks;  // per draw
};

inline uint32_t morton3(uint32_t x, uint32_t y, uint32_t z) {
  auto spread = [](uint32_t v) {
    v &= 0x3ff;
    v = (v | (v << 16)) & 0x030000ff;
    v = (v | (v << 8)) & 0x0300f00f;
    v = (v | (v << 4)) & 0x030c30c3;
    v = (v | (v << 2)) & 0x09249249;
    return v;
  };
  return spread(x) | (spread(y) << 1) | (spread(z) << 2);
}

inline void build_shrub_chunks(const tfrag3::ShrubTree& tree, ShrubTreeChunks& out) {
  out.sorted.clear();
  out.sorted.reserve(tree.indices.size() + tree.indices.size() / 8);
  out.chunks.assign(tree.static_draws.size(), {});
  struct Strip {
    uint32_t start, len;
    float mn[3], mx[3];
    uint32_t key;
  };
  const auto& verts = tree.unpacked.vertices;
  std::vector<Strip> strips;
  for (size_t di = 0; di < tree.static_draws.size(); di++) {
    const auto& d = tree.static_draws[di];
    const u32* in = tree.indices.data() + d.first_index_index;
    const uint32_t n = d.num_indices;
    strips.clear();
    bool bad = false;
    float gmn[3] = {1e30f, 1e30f, 1e30f}, gmx[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t i = 0; i < n && !bad;) {
      if (in[i] == kRestart) {
        i++;
        continue;
      }
      Strip st{i, 0, {1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}, 0};
      while (i < n && in[i] != kRestart) {
        if (in[i] >= verts.size()) {
          bad = true;
          break;
        }
        const auto& v = verts[in[i]];
        const float p[3] = {v.x, v.y, v.z};
        for (int c = 0; c < 3; c++) {
          st.mn[c] = std::min(st.mn[c], p[c]);
          st.mx[c] = std::max(st.mx[c], p[c]);
        }
        i++;
      }
      st.len = i - st.start;
      for (int c = 0; c < 3; c++) {
        gmn[c] = std::min(gmn[c], 0.5f * (st.mn[c] + st.mx[c]));
        gmx[c] = std::max(gmx[c], 0.5f * (st.mn[c] + st.mx[c]));
      }
      strips.push_back(st);
    }
    auto& dc = out.chunks[di];
    if (bad || strips.empty()) {
      // unknown geometry: copy the draw as it is, one chunk that is always visible
      ShrubChunk c;
      c.begin = (uint32_t)out.sorted.size();
      out.sorted.insert(out.sorted.end(), in, in + n);
      c.count = n;
      c.tris = d.num_triangles;
      c.sphere = math::Vector4f(0.f, 0.f, 0.f, 1e30f);
      dc.push_back(c);
      continue;
    }
    for (auto& st : strips) {
      uint32_t q[3];
      for (int c = 0; c < 3; c++) {
        const float span = std::max(gmx[c] - gmn[c], 1.f);
        const float t = (0.5f * (st.mn[c] + st.mx[c]) - gmn[c]) / span;
        q[c] = (uint32_t)std::min(1023.f, std::max(0.f, t * 1023.f));
      }
      st.key = morton3(q[0], q[1], q[2]);
    }
    std::sort(strips.begin(), strips.end(),
              [](const Strip& a, const Strip& b) { return a.key < b.key; });
    size_t k = 0;
    while (k < strips.size()) {
      ShrubChunk c;
      c.begin = (uint32_t)out.sorted.size();
      float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
      while (k < strips.size() && (c.count == 0 || c.count < kChunkIdx)) {
        const Strip& st = strips[k++];
        out.sorted.insert(out.sorted.end(), in + st.start, in + st.start + st.len);
        out.sorted.push_back(kRestart);
        c.count += st.len + 1;
        c.tris += st.len > 2 ? st.len - 2 : 0;
        for (int a = 0; a < 3; a++) {
          mn[a] = std::min(mn[a], st.mn[a]);
          mx[a] = std::max(mx[a], st.mx[a]);
        }
      }
      const float cx = 0.5f * (mn[0] + mx[0]), cy = 0.5f * (mn[1] + mx[1]),
                  cz = 0.5f * (mn[2] + mx[2]);
      const float dx = mx[0] - mn[0], dy = mx[1] - mn[1], dz = mx[2] - mn[2];
      // small padding: the vertex shader may displace nothing, but be safe against rounding
      c.sphere = math::Vector4f(cx, cy, cz, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz) * 1.02f + 16.f);
      dc.push_back(c);
    }
  }
}

// Jak 1 scenery (tie) far detail. The PS2 drew far instances with a simpler model (geom 3, about a
// quarter of the triangles); the PC renderer always draws geom 0. For each vis node: the distance (in
// game units) from which the simple model may be used, so that its outline moves by only a few pixels.
// Empty = this tree must always use geom 0.
constexpr float kFarMinDist = 200.f * 4096.f;  // never closer than 200 m
constexpr float kFarPerError = 200.f;          // 1 m of difference -> not before 200 m

struct TieFar {
  std::vector<float> dist;           // per vis node
  mutable std::vector<u8> is_far;    // render thread only: last frame's choice (hysteresis)
};

inline void build_tie_far(const tfrag3::TieTree& near, const tfrag3::TieTree& far, TieFar& out) {
  out.dist.clear();
  out.is_far.clear();
  const size_t nodes = near.bvh.vis_nodes.size();
  if (nodes == 0 || far.bvh.vis_nodes.size() != nodes || far.static_draws.empty() ||
      near.use_strips != far.use_strips || near.colors.color_count != far.colors.color_count ||
      near.colors.data != far.colors.data) {
    return;  // the two versions share one palette and one visibility list, or there is no far version
  }
  for (size_t i = 0; i < nodes; i++) {
    for (int c = 0; c < 4; c++) {
      if (near.bvh.vis_nodes[i].bsphere[c] != far.bvh.vis_nodes[i].bsphere[c]) {
        return;
      }
    }
  }
  struct Box {
    float mn[3] = {1e30f, 1e30f, 1e30f};
    float mx[3] = {-1e30f, -1e30f, -1e30f};
    bool any = false;
  };
  size_t protos = 1;
  for (const auto* t : {&near, &far}) {
    for (const auto& d : t->static_draws) {
      for (const auto& g : d.vis_groups) {
        protos = std::max(protos, (size_t)g.tie_proto_idx + 1);
      }
    }
  }
  if (protos * nodes > (1u << 18)) {
    return;
  }
  std::vector<Box> box[2];
  for (int s = 0; s < 2; s++) {
    const auto& t = s == 0 ? near : far;
    box[s].resize(protos * nodes);
    for (const auto& d : t.static_draws) {
      size_t at = d.unpacked.idx_of_first_idx_in_full_buffer;
      for (const auto& g : d.vis_groups) {
        if (g.vis_idx_in_pc_bvh >= nodes || at + g.num_inds > t.unpacked.indices.size()) {
          return;  // a part without a node is always drawn: it would be drawn twice
        }
        Box& b = box[s][(size_t)g.tie_proto_idx * nodes + g.vis_idx_in_pc_bvh];
        for (u32 i = 0; i < g.num_inds; i++) {
          const u32 ix = t.unpacked.indices[at + i];
          if (ix >= t.unpacked.vertices.size()) {
            continue;  // strip restart
          }
          const auto& v = t.unpacked.vertices[ix];
          const float p[3] = {v.x, v.y, v.z};
          for (int c = 0; c < 3; c++) {
            b.mn[c] = std::min(b.mn[c], p[c]);
            b.mx[c] = std::max(b.mx[c], p[c]);
          }
          b.any = true;
        }
        at += g.num_inds;
      }
    }
  }
  out.dist.assign(nodes, kFarMinDist);
  out.is_far.assign(nodes, 0);
  for (size_t i = 0; i < box[0].size(); i++) {
    const Box &a = box[0][i], &b = box[1][i];
    float& dist = out.dist[i % nodes];
    if (a.any != b.any) {
      dist = 1e30f;  // this object is missing in one version: never switch
    } else if (a.any) {
      for (int c = 0; c < 3; c++) {
        const float err = std::max(std::fabs(a.mn[c] - b.mn[c]), std::fabs(a.mx[c] - b.mx[c]));
        dist = std::max(dist, err * kFarPerError);
      }
    }
  }
}

struct LevelPrep {
  std::vector<ShrubTreeChunks> shrub;  // per shrub tree
  std::vector<TieFar> tie_far;         // per tie tree, jak1 only
};

inline void build(const tfrag3::Level& lev, bool jak1, LevelPrep& out) {
  out.shrub.resize(lev.shrub_trees.size());
  for (size_t i = 0; i < lev.shrub_trees.size(); i++) {
    build_shrub_chunks(lev.shrub_trees[i], out.shrub[i]);
  }
  if (jak1) {
    const auto& near = lev.tie_trees[0];
    const auto& far = lev.tie_trees[tfrag3::TIE_GEOS - 1];
    out.tie_far.resize(near.size());
    for (size_t i = 0; i < near.size() && i < far.size(); i++) {
      build_tie_far(near[i], far[i], out.tie_far[i]);
    }
  }
}

}  // namespace dkprep
