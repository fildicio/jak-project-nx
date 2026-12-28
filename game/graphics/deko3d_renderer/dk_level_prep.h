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
  uint32_t quarter[4] = {};  // FIX 219: indices in the first 1/4, 2/4, 3/4 and all of the strips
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

// mix = the strips of a chunk in a mixed order, so that its first quarter is spread over the chunk
// (FIX 219, Jak X only: the other games keep their order).
inline void build_shrub_chunks(const tfrag3::ShrubTree& tree,
                               ShrubTreeChunks& out,
                               bool mix = false) {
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
      std::fill(std::begin(c.quarter), std::end(c.quarter), n);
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
      size_t end = k;
      for (uint32_t idx = 0; end < strips.size() && (idx == 0 || idx < kChunkIdx); end++) {
        idx += strips[end].len + 1;
      }
      if (mix) {
        std::sort(strips.begin() + k, strips.begin() + end, [](const Strip& a, const Strip& b) {
          const uint32_t ha = a.start * 2654435761u, hb = b.start * 2654435761u;
          return ha != hb ? ha < hb : a.start < b.start;
        });
      }
      const size_t first = k, strip_count = end - k;
      while (k < end) {
        const Strip& st = strips[k++];
        out.sorted.insert(out.sorted.end(), in + st.start, in + st.start + st.len);
        out.sorted.push_back(kRestart);
        c.count += st.len + 1;
        c.tris += st.len > 2 ? st.len - 2 : 0;
        for (size_t q = 0; q < 4; q++) {
          if (k - first <= (strip_count * (q + 1) + 3) / 4) {
            c.quarter[q] = c.count;
          }
        }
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

// FIX 203: lowest alpha (0-255) anywhere in a texture, mips included. Never higher than the real one.
inline int min_texture_alpha(const tfrag3::Texture& tex) {
  int lowest = 255;
  if (tex.format == tfrag3::TEXTURE_FMT_RGBA) {
    for (u32 px : tex.data) {
      lowest = std::min(lowest, int(px >> 24));
    }
    return tex.data.empty() ? 0 : lowest;
  }
  if (tex.format != tfrag3::TEXTURE_FMT_BC3 || tex.bcn_data.size() < 16) {
    return 0;  // BC1 or unknown: not worth proving
  }
  for (size_t at = 0; at + 16 <= tex.bcn_data.size(); at += 16) {
    const u8* b = tex.bcn_data.data() + at;
    lowest = std::min(lowest, (int)std::min(b[0], b[1]));
    if (b[0] <= b[1]) {  // 6-value mode: index 6 means alpha 0
      u64 bits = 0;
      for (int i = 0; i < 6; i++) {
        bits |= u64(b[2 + i]) << (8 * i);
      }
      for (int i = 0; i < 16; i++) {
        if (((bits >> (3 * i)) & 7) == 6) {
          return 0;
        }
      }
    }
  }
  return lowest;
}

// FIX 203: colors whose vertex alpha is full in all 8 palettes.
inline std::vector<u8> full_alpha_colors(const tfrag3::PackedTimeOfDay& colors) {
  // the interpolation works on whole groups of 4 colors
  std::vector<u8> full(colors.color_count / 4 * 4, 1);
  for (u32 c = 0; c < full.size(); c++) {
    for (u32 palette = 0; palette < 8; palette++) {
      const size_t at = (size_t)(c / 4) * 128 + palette * 16 + (c % 4) * 4 + 3;
      full[c] = full[c] && at < colors.data.size() && colors.data[at] >= 128;
    }
  }
  return full;
}

// What is known about every pixel of a draw, whatever the time of day.
constexpr u8 kNeverFails = 1;  // no pixel fails the alpha test
constexpr u8 kSolid = 2;       // alpha is always full: normal blending changes nothing

// All colors used by a draw have full vertex alpha. `idx[begin, end)` are its indices.
template <typename Vertex>
inline bool full_vertex_colors(const std::vector<Vertex>& verts,
                               const std::vector<u32>& idx,
                               size_t begin,
                               size_t end,
                               const std::vector<u8>& full) {
  bool ok = begin < end && end <= idx.size();
  for (size_t k = begin; ok && k < end; k++) {
    if (idx[k] != kRestart) {
      ok = idx[k] < verts.size() && verts[idx[k]].color_index < full.size() &&
           full[verts[idx[k]].color_index];
    }
  }
  return ok;
}

// FIX 203: kNeverFails = no pixel of this draw can fail the alpha test, as long as the time of day keeps full
// vertex alpha (full_vertex_alpha below). `idx[begin, end)` are the draw's indices.
template <typename Vertex>
inline u8 mark_draw(const tfrag3::Level& lev,
                           const DrawMode& mode,
                           s64 tex_id,
                           const std::vector<Vertex>& verts,
                           const std::vector<u32>& idx,
                           size_t begin,
                           size_t end,
                           const std::vector<u8>& full,
                           std::vector<int>& tex_alpha) {
  if (tex_id < 0 || (size_t)tex_id >= lev.textures.size()) {
    return 0;  // animated textures can change
  }
  int& ta = tex_alpha[tex_id];
  if (ta < 0) {
    ta = min_texture_alpha(lev.textures[tex_id]);
  }
  // tfrag3 and shrub shaders: alpha = 4 * vertex alpha (128) * texture alpha. The margin covers
  // rounding.
  u8 out = 0;
  if (mode.get_at_enable() && mode.get_alpha_test() == DrawMode::AlphaTest::GEQUAL &&
      4.f * (128.f / 255.f) * (ta / 255.f) >= mode.get_aref() / 127.f + 0.05f) {
    out |= kNeverFails;
  }
  if (ta >= 128) {  // 4 * 128/255 * 128/255 = 1.008, and still 1.0 if the palette rounds to 127
    out |= kSolid;
  }
  return out && full_vertex_colors(verts, idx, begin, end, full) ? out : 0;
}

// Every draw of a ground tree (95% is opaque) or of the objects of a tie tree.
template <typename Tree>
inline std::vector<u8> find_opaque_draws(const tfrag3::Level& lev,
                                         const Tree& tree,
                                         const std::vector<tfrag3::StripDraw>& draws,
                                         std::vector<int>& tex_alpha) {
  std::vector<u8> out(draws.size(), 0);
  const std::vector<u8> full = full_alpha_colors(tree.colors);
  const auto& idx = tree.unpacked.indices;
  for (size_t i = 0; i < draws.size(); i++) {
    const size_t end = i + 1 < draws.size()
                           ? (size_t)draws[i + 1].unpacked.idx_of_first_idx_in_full_buffer
                           : idx.size();
    out[i] = mark_draw(lev, draws[i].mode, draws[i].tree_tex_id, tree.unpacked.vertices, idx,
                            draws[i].unpacked.idx_of_first_idx_in_full_buffer, end, full, tex_alpha);
  }
  return out;
}

inline std::vector<u8> find_opaque_draws(const tfrag3::Level& lev,
                                         const tfrag3::TfragTree& tree,
                                         std::vector<int>& tex_alpha) {
  return find_opaque_draws(lev, tree, tree.draws, tex_alpha);
}

inline std::vector<u8> find_opaque_draws(const tfrag3::Level& lev,
                                         const tfrag3::TieTree& tree,
                                         std::vector<int>& tex_alpha) {
  return find_opaque_draws(lev, tree, tree.static_draws, tex_alpha);
}

inline std::vector<u8> find_opaque_draws(const tfrag3::Level& lev,
                                         const tfrag3::ShrubTree& tree,
                                         std::vector<int>& tex_alpha) {
  std::vector<u8> out(tree.static_draws.size(), 0);
  const std::vector<u8> full = full_alpha_colors(tree.time_of_day_colors);
  for (size_t i = 0; i < out.size(); i++) {
    const auto& d = tree.static_draws[i];
    out[i] = mark_draw(lev, d.mode, d.tree_tex_id, tree.unpacked.vertices, tree.indices,
                            d.first_index_index, (size_t)d.first_index_index + d.num_indices, full,
                            tex_alpha);
  }
  return out;
}

// The marks of one tree if they can be used this frame: made for this tree, and the palette on the
// GPU is a good one with full strength.
inline const u8* usable_marks(const std::vector<std::vector<u8>>& trees,
                              size_t tree,
                              size_t draws,
                              bool palette_ok) {
  return palette_ok && tree < trees.size() && trees[tree].size() == draws && draws
             ? trees[tree].data()
             : nullptr;
}

// The 8 palette weights for alpha (see interp_time_of_day) add up to 64 = full strength.
inline bool full_vertex_alpha(const math::Vector<s32, 4> itimes[4]) {
  u32 sum = 0;
  for (int q = 0; q < 4; q++) {
    sum += (((u32)itimes[q][1]) >> 16) & 0xff;
    sum += (((u32)itimes[q][3]) >> 16) & 0xff;
  }
  return sum >= 64;
}

struct LevelPrep {
  std::vector<ShrubTreeChunks> shrub;  // per shrub tree
  std::vector<TieFar> tie_far;         // per tie tree, jak1 only
  std::vector<std::vector<u8>> tfrag_opaque[tfrag3::TFRAG_GEOS];  // per ground tree, per draw
  std::vector<std::vector<u8>> tie_marks[tfrag3::TIE_GEOS];  // same for objects, Jak X only
  std::vector<std::vector<u8>> shrub_marks;                  // same for plants, Jak X only
};

inline void build(const tfrag3::Level& lev, bool jak1, LevelPrep& out, bool jakx = false) {
  out.shrub.resize(lev.shrub_trees.size());
  for (size_t i = 0; i < lev.shrub_trees.size(); i++) {
    build_shrub_chunks(lev.shrub_trees[i], out.shrub[i], jakx);
  }
  std::vector<int> tex_alpha(lev.textures.size(), -1);
  for (int g = 0; g < tfrag3::TFRAG_GEOS; g++) {
    out.tfrag_opaque[g].clear();
    for (const auto& tree : lev.tfrag_trees[g]) {
      out.tfrag_opaque[g].push_back(find_opaque_draws(lev, tree, tex_alpha));
    }
  }
  if (jakx) {
    for (int g = 0; g < tfrag3::TIE_GEOS; g++) {
      out.tie_marks[g].clear();
      for (const auto& tree : lev.tie_trees[g]) {
        out.tie_marks[g].push_back(find_opaque_draws(lev, tree, tex_alpha));
      }
    }
    out.shrub_marks.clear();
    for (const auto& tree : lev.shrub_trees) {
      out.shrub_marks.push_back(find_opaque_draws(lev, tree, tex_alpha));
    }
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
