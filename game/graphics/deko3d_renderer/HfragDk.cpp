#include "game/graphics/deko3d_renderer/dk_limits.h"
#include "game/graphics/deko3d_renderer/HfragDk.h"

// T113 (AI-assisted): deko3d Hfrag port -- the distant mountain terrain (jak1
// bucket 8). Port of GL background/Hfrag.cpp: capture reads the bucket's
// TfragPcPortData packets, build_frame resolves levels + culls corners +
// updates the tod palette, record_world renders the 17 montage textures (wang
// tree -> 128x128 RTs) and then the visible corner strips. The level's
// vertex/index buffers are already uploaded by the shared HfragLoaderStage.
// Occlusion culling is skipped (frustum only), same as the dk tfrag port.
//
// FIX 117 (AI-assisted): also compiled on the host with DK_HOST_REPLAY for
// test/test_dk_hfrag_replay.cpp. The first hardware runs loaded no level at all
// (no "[dk] hfrag level" line in gk_run_log.txt), so the CPU half now counts
// every early-out (diag(), "[dk] hfrag cap" line) and the once-silent
// get_tfrag3_level miss is counted and named.
//
// FIX 145 (AI-assisted): the walk had ONE extra positional read vs GL's
// Hfrag::render (it ate the CNT/25 PC_PORT packet), so no hardware run ever
// captured a packet -- and its blind reads ASSERT-exited the game
// ('tag.addr == 0', dma_chain_read.h:68) on the first death-in-water chain
// rebuild (2026-11-20 run, 66.5 s). The walk now matches GL's read order
// exactly, and every read peeks the tag first (tag_reads_safely, bad_tag diag)
// so a mid-frame chain rebuild can never kill the game.
#if defined(__SWITCH__) || defined(DK_HOST_REPLAY)
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "common/dma/dma_chain_read.h"
#include "common/custom_data/Tfrag3Data.h"
#include "common/versions/versions.h"  // J3 (jak3 bringup): set_game chain-shape pick

#include "game/graphics/opengl_renderer/buckets.h"  // J3: jak3::BucketId::HFRAG check

#if defined(DK_HOST_REPLAY)
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/dk_buffer_pool.h"
#include "game/graphics/deko3d_renderer/dk_texture_gpu.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/loader/Loader.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/switch/run_log.h"  // no-ops switch_run_logf on the host
const dkpool::PoolBuffer* dk_loader_buffer_find(GLuint id);  // test-defined
const LevelData* dktf_host_level(const char* name);          // test-defined
#define DKHF_LEVEL(loader, name) dktf_host_level(name.c_str())
#define DKHF_NEED_LOADER 0
#else
#include <deko3d.h>

#include "game/graphics/deko3d_renderer/PipelineTable.h"
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/dk_buffer_pool.h"
#include "game/graphics/deko3d_renderer/dk_ring.h"
#include "game/graphics/deko3d_renderer/dk_state.h"
#include "game/graphics/deko3d_renderer/dk_tfrag_ubo.h"
#include "game/graphics/deko3d_renderer/dk_texture_gpu.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/loader/Loader.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/graphics/pipelines/dk_device_internal.h"
// switch_run_logf lives in run_log.h, which cannot be included next to <deko3d.h>.
void switch_run_logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#define DKHF_LEVEL(loader, name) (loader)->get_tfrag3_level(name)
#define DKHF_NEED_LOADER 1
#endif

// Declared/defined in the dk buffer-pool seam (same as TFragmentDk.cpp /
// TieDk.cpp): loader GLuint handles -> pooled GPU buffers.
const dkpool::PoolBuffer* dk_loader_buffer_find(GLuint id);

// Defined in background_common.cpp, not declared in its header (same as TieDk).
std::array<math::Vector4f, 4> make_new_cam_mat(const math::Vector4f cam_T_w[4],
                                               const math::Vector4f persp[4],
                                               float fog_constant,
                                               float hvdf_z);

namespace {

// GL Hfrag.h constants.
constexpr int kNumBuckets = 17;      // GL kNumBuckets
constexpr int kNumCorners = 1024;    // GL kNumCorners
constexpr int kNumTiles = 16;        // GL kNumMontageTiles
constexpr int kIndsPerTile = 5;      // GL kIndsPerTile (4 + restart)
constexpr uint32_t kMontSize = 128;  // MontageTexture fb size
constexpr uint32_t kTodColors = 8192;
constexpr int kMaxLevels = 2;  // GL kMaxLevels
constexpr int kHfragBucketJak1 = 8;  // buckets.h HFRAG
// J3 (jak3 bringup): jak3::BucketId::HFRAG is also 8 (buckets.h) -- same bucket, only the
// chain head differs (no CALL to the default-regs chain on the gen-2 games).
static_assert((int)jak3::BucketId::HFRAG == kHfragBucketJak1);
// J3: jak3 chains start at the bucket table itself (GL dispatch_buckets_jak3), like
// jak2's. Defaults to false = the jak1 CALL head, safe before set_game.
bool s_jak3_chain = false;
constexpr uint32_t kUboSize = 0x100;
constexpr uint32_t kTexImages = dklimits::kTexSlots;  // FIX 119: matches dkdev kMaxTexImages (store slots, dktexgpu descriptor slots)
constexpr uint32_t kIndsPerBucket = kIndsPerTile * kNumTiles;

// ---- capture: the bucket's TfragPcPortData packets ---------------------------
// Same reads as GL Hfrag::render, in the same order (FIX 145): bucket head (GL
// nop1) + empty check, FLUSHA+DIRECT setup, one nop (a NEXT hop on gen-2), then
// the packet loop -- on the real jak3 chains the PC_PORT packet is loop read #1.
struct CapLev {
  bool valid = false;
  int level = -1;  // FIX 202: draw-level index, for the visibility string
  TfragPcPortData pc;
};
CapLev s_cap[kMaxLevels];
uint32_t s_ncap = 0;

// FIX 117: capture/build diagnostics (dkhfrag::diag()) + the first few level
// names that failed the loader lookup, so one run log names the culprit.
dkhfrag::Diag s_diag;
char s_no_level_name[4][16] = {};
int s_no_level_names = 0;

bool is_dma_nop(const DmaTransfer& xfer) {
  return xfer.size_bytes == 0 && xfer.vifcode0().kind == VifCode::Kind::NOP &&
         xfer.vifcode1().kind == VifCode::Kind::NOP;
}

// GL Hfrag.cpp is_dma_init_nop: same, but vifcode0 may also be a MARK.
bool is_dma_init_nop(const DmaTransfer& xfer) {
  return xfer.size_bytes == 0 &&
         (xfer.vifcode0().kind == VifCode::Kind::NOP ||
          xfer.vifcode0().kind == VifCode::Kind::MARK) &&
         xfer.vifcode1().kind == VifCode::Kind::NOP;
}

// FIX 145 (AI-assisted): the 2026-11-20 hardware run (jak3, FIX 144 probes) ended
// with "[ASSERT] 'tag.addr == 0' at dma_chain_read.h:68" + _exit(1) the moment the
// player died in the water -- a death/warp rebuilds the bucket chain while this
// positional walk is reading it, and DmaFollower::read_and_advance() ASSERTs on
// CNT tags with a nonzero addr (and on spr) when a read lands on non-tag data.
// Real GOAL chains can contain those; PC never notices because its walk is aligned
// (see capture_chain). Every hfrag read now peeks the tag first and bails out
// counted (s_diag.bad_tag) instead of killing the game.
bool tag_reads_safely(const DmaFollower& b) {
  if (b.ended()) {
    return false;
  }
  const DmaTag tag = b.current_tag();
  if (tag.spr) {
    return false;
  }
  return !(tag.kind == DmaTag::Kind::CNT && tag.addr != 0);
}

// FIX 144 (AI-assisted): raw dump of the bucket-8 slot, printed whenever its SHAPE
// CHANGES (first chains of a boot dump the menu-time shape -- usually the empty
// trampoline -- then the desert's real shape prints when it appears). Every hardware
// run so far captured ZERO hfrag packets and the FIX-117 diag line only printed after
// a successful capture, so which early-out fired (head CALL / empty / walk-break) was
// invisible. Reading:
//   - head NEXT then CALL   = empty-bucket trampoline -- GOAL sent no hfrag data
//     (pc-draw-hfrags / pc-should-draw-hfrag side; the renderer port is not the culprit);
//   - CNT/25 + vif1 PC_PORT = the packets ARE there and the walk should have worked --
//     the walk's own assumptions are wrong, and these lines name the exact shape;
//   - anything else          = a bucket shape the port never accounted for.
// Reads are bounded (8 tags) and land inside bucket 9's chain at worst, never off-buffer.
bool s_first_pkt_logged = false;
void dump_slot_on_change(const void* data, uint32_t slot, bool jak3_chain) {
  DmaFollower d(data, slot);
  // signature of the first 4 tags: kind (8 bit) + qwc (24 bit) each
  uint64_t sig = 0;
  {
    DmaFollower s(data, slot);
    for (int i = 0; i < 4; i++) {
      if (!tag_reads_safely(s)) {  // FIX 145: never ASSERT-exit on a rebuilt chain
        break;
      }
      const DmaTag tag = s.current_tag();
      sig = sig * 1000003u + ((uint64_t)(int)tag.kind * 16777216u + tag.qwc);
      s.read_and_advance();
    }
  }
  static uint64_t s_last_sig = ~0ull;
  static int s_prints = 0;
  if (sig == s_last_sig || s_prints >= 12) {
    return;
  }
  s_last_sig = sig;
  s_prints++;
  switch_run_logf("[dk] hfrag b8 raw dump #%d (jak3-chain=%d):", s_prints, jak3_chain ? 1 : 0);
  for (int i = 0; i < 8; i++) {
    if (!tag_reads_safely(d)) {  // FIX 145: printing is safe, advancing is not
      switch_run_logf("[dk] hfrag b8 tag%d: off=%u -- unsafe tag (spr/CNT-addr), dump stops",
                      i, d.current_tag_offset());
      break;
    }
    const DmaTag tag = d.current_tag();
    const VifCode v0 = d.current_tag_vifcode0();
    const VifCode v1 = d.current_tag_vifcode1();
    switch_run_logf("[dk] hfrag b8 tag%d: off=%u kind=%d qwc=%u vif0=%d imm=%u vif1=%d imm=%u",
                    i, d.current_tag_offset(), (int)tag.kind, tag.qwc, (int)v0.kind, v0.immediate,
                    (int)v1.kind, v1.immediate);
    d.read_and_advance();
  }
}

}  // namespace

namespace dkhfrag {

void set_game(GameVersion v) {
  s_jak3_chain = v == GameVersion::Jak3;
}

void capture_chain(const void* data, uint32_t start_offset) {
  s_ncap = 0;
  for (auto& c : s_cap) {
    c.valid = false;
  }
  if (data == nullptr) {
    return;
  }
  s_diag.calls++;
  DmaFollower d(data, start_offset);
  uint32_t buckets_base;
  if (s_jak3_chain) {
    // J3 (jak3): gen-2 chains have no CALL head (GL dispatch_buckets_jak3
    // "buckets_base = dma.current_tag_offset(); // starts at 0 in jak 2") -- the bucket
    // table starts at the offset itself.
    buckets_base = d.current_tag_offset();
  } else {
    if (d.current_tag().kind != DmaTag::Kind::CALL) {
      return;  // not a game frame chain
    }
    buckets_base = d.current_tag_offset() + 16;
  }
  const uint32_t slot = buckets_base + 16 * kHfragBucketJak1;
  const uint32_t next = slot + 16;
  dump_slot_on_change(data, slot, s_jak3_chain);  // FIX 144: dump on shape change, max 12
  DmaFollower b(data, slot);
  // FIX 145 (AI-assisted): read order now matches GL Hfrag::render EXACTLY -- the
  // 2026-11-20 hardware run proved the real jak3 bucket-8 shape is
  //   [slot head NEXT] -> CNT/10 FLUSHA+DIRECT -> NEXT hop (reads as a nop) ->
  //   CNT/25 vif1=PC_PORT packet -> NEXT hop -> CNT/10 ending init -> NEXT hop ->
  //   back to slot+16,
  // so the packet is LOOP READ #1, and the CNT/10 ending init + its hop are the
  // GL "ending" block (Hfrag.cpp:118-128). The old walk had one extra positional
  // read ("first nop") that ate the packet and then broke on the NEXT hop -- zero
  // packets captured on EVERY hardware run. Every read peeks the tag first
  // (tag_reads_safely) so a death/warp chain rebuild cannot ASSERT-exit the game.
  if (!tag_reads_safely(b)) {
    s_diag.bad_tag++;
    return;
  }
  auto nop1 = b.read_and_advance();  // the bucket's own head (GL nop1: NEXT to data, or the empty nop)
  if (b.current_tag().kind == DmaTag::Kind::CALL) {
    s_diag.head_call++;
    return;  // renderer didn't run this frame (jak1 empty-bucket trampoline)
  }
  // GL (Hfrag.cpp:66) asserts is_dma_init_nop on nop1 -- the slot tag itself --
  // before anything else. If this fails the chain is not a bucket head at all.
  if (!is_dma_init_nop(nop1)) {
    s_diag.walk_break++;
    return;  // unexpected head shape -- the FIX-144 dump names it
  }
  if (b.current_tag_offset() == next) {
    s_diag.empty++;
    return;  // empty bucket: the head was a size-0 nop, we are at slot+16
  }
  if (!tag_reads_safely(b)) {
    s_diag.bad_tag++;
    return;
  }
  {  // GL default_init: always FLUSHA + DIRECT, 10 * 16 bytes (160 B)
    auto default_init = b.read_and_advance();
    if (default_init.size_bytes != 10 * 16 ||
        default_init.vifcode0().kind != VifCode::Kind::FLUSHA ||
        default_init.vifcode1().kind != VifCode::Kind::DIRECT) {
      s_diag.walk_break++;
      return;  // not the expected bucket setup -- the FIX-144 dump names it
    }
  }
  if (!tag_reads_safely(b)) {
    s_diag.bad_tag++;
    return;
  }
  b.read_and_advance();  // the nop after the setup (a NEXT hop on gen-2 chains)
  // GL packet loop (Hfrag.cpp:85-115): a nop read ends the loop, anything else must
  // be a TfragPcPortData packet. FIX 145: the post-packet read used to be unguarded
  // -- on a chain rebuilt mid-walk it could still ASSERT-exit (the crash class this
  // fix exists to remove), so every read peeks the tag first.
  int guard = 0;
  if (!tag_reads_safely(b)) {
    s_diag.bad_tag++;
    return;
  }
  auto xfer = b.read_and_advance();
  while (!is_dma_nop(xfer)) {
    if (xfer.size_bytes != sizeof(TfragPcPortData) || ++guard >= 64) {
      s_diag.walk_break++;  // unexpected -- keep whatever we got
      return;
    }
    if (s_ncap < kMaxLevels) {
      memcpy(&s_cap[s_ncap].pc, xfer.data, sizeof(TfragPcPortData));
      s_cap[s_ncap].pc.level_name[11] = '\0';
      s_cap[s_ncap].valid = true;
      s_cap[s_ncap].level = xfer.vifcode1().immediate;
      s_ncap++;
      s_diag.packets++;
      if (!s_first_pkt_logged) {  // FIX 144: instant positive confirmation on HW
        s_first_pkt_logged = true;
        // FIX 145: s_ncap was already incremented above -- log the slot we
        // actually wrote, not the next (uninitialized) one.
        switch_run_logf("[dk] hfrag first pkt: level '%s' imm=%u",
                        s_cap[s_ncap - 1].pc.level_name, xfer.vifcode1().immediate);
      }
    }
    if (b.current_tag_offset() == next || b.ended()) {
      return;  // chain ends right after the packet -- no ending block to read
    }
    if (!tag_reads_safely(b)) {
      s_diag.bad_tag++;  // FIX 145: refused instead of ASSERT-exiting
      return;
    }
    xfer = b.read_and_advance();
  }
  // GL ending (Hfrag.cpp:118-128): the second FLUSHA+DIRECT init + the end nop,
  // then the follower sits on `next` (slot+16). The FIX-144 raw dump #3 shows the
  // real desert shape (head NEXT, init, hop, pkt, hop, ending init, hop, end) --
  // without these reads the walk would count a walk_break every desert frame.
  if (b.current_tag_offset() == next || b.ended()) {
    return;  // already at the next bucket (no ending block on this chain)
  }
  if (!tag_reads_safely(b)) {
    s_diag.bad_tag++;
    return;
  }
  {
    auto end_init = b.read_and_advance();
    if (end_init.size_bytes != 10 * 16 ||
        end_init.vifcode0().kind != VifCode::Kind::FLUSHA ||
        end_init.vifcode1().kind != VifCode::Kind::DIRECT) {
      s_diag.walk_break++;  // not the expected ending -- the FIX-144 dump names it
      return;
    }
  }
  if (b.current_tag_offset() == next || b.ended()) {
    return;
  }
  if (!tag_reads_safely(b)) {
    s_diag.bad_tag++;
    return;
  }
  {
    auto end_nop = b.read_and_advance();
    if (!is_dma_nop(end_nop)) {
      s_diag.walk_break++;
    }
  }
}

// ---- level cache (2 slots, GL kMaxLevels) -----------------------------------
namespace {

struct Level {
  bool in_use = false;
  std::string name;
  uint64_t load_id = 0;
  const tfrag3::Hfragment* hf = nullptr;
  uint64_t vert_gpu = 0;
  uint64_t vert_bytes = 0;
  uint64_t idx_gpu = 0;
  uint32_t wang_id = 0;      // dktexgpu id
  uint32_t tod_id = 0;       // dktexgpu id (8192 x 1)
  math::Vector<s32, 4> tod_itimes[4];
  bool tod_valid = false;
  uint32_t rt[kNumBuckets] = {};  // dktexgpu render-target ids
  bool rts_ok = false;
  uint64_t montage_vb = 0;  // 17 x 16 x 4 verts x 16 B
  uint64_t last_build = 0;
  uint64_t failed_build = 0;  // FIX 200: load_level failed then; wait before the next try
  // per-frame:
  bool cam_valid = false;
  bool bucket_used[kNumBuckets] = {};
  bool corner_vis[kNumCorners] = {};
  dktf::CamParams cam;
};

Level s_lev[kMaxLevels];
uint64_t s_build = 0;
uint64_t s_montage_ib = 0;  // shared: 17 buckets x 80 u32 (4 + restart per tile)
uint64_t s_stats_frames = 0, s_stats_draws = 0, s_stats_corners = 0, s_stats_misses = 0;
uint64_t s_stats_ubo_fail = 0, s_stats_levels = 0;

// Shared montage index buffer (GL m_montage_indices): one continuous vertex
// counter over every bucket's tiles, 4 indices + UINT32_MAX restart per tile.
void ensure_montage_indices() {
  if (s_montage_ib != 0) {
    return;
  }
  static uint32_t idx[kNumBuckets * kIndsPerBucket];
  uint32_t vi = 0;
  for (int bi = 0; bi < kNumBuckets; bi++) {
    for (int t = 0; t < kNumTiles; t++) {
      idx[bi * kIndsPerBucket + t * kIndsPerTile + 0] = vi++;
      idx[bi * kIndsPerBucket + t * kIndsPerTile + 1] = vi++;
      idx[bi * kIndsPerBucket + t * kIndsPerTile + 2] = vi++;
      idx[bi * kIndsPerBucket + t * kIndsPerTile + 3] = vi++;
      idx[bi * kIndsPerBucket + t * kIndsPerTile + 4] = UINT32_MAX;
    }
  }
  dkpool::BufferPool* pool = dkdev::buffer_pool();
  if (pool == nullptr) {
    return;
  }
  const dkpool::PoolBuffer pb = pool->acquire(sizeof(idx));
  if (!pb.ok() || !dkdev::copy_to_gpu(pb.gpu, idx, sizeof(idx)).ok) {
    switch_run_logf("[dk] hfrag montage indices %u B FAILED", (unsigned)sizeof(idx));
    return;
  }
  s_montage_ib = pb.gpu;
}

bool load_level(Level* L, const LevelData* ld, const std::string& name) {
  const tfrag3::Hfragment* hf = &ld->level->hfrag;
  if (hf->buckets.size() != (size_t)kNumBuckets || hf->corners.size() > (size_t)kNumCorners ||
      hf->vertices.empty() || hf->indices.empty()) {
    s_diag.bad_data++;  // FIX 117
    switch_run_logf("[dk] hfrag level %s: bad data (buckets %zu corners %zu)", name.c_str(),
                    hf->buckets.size(), hf->corners.size());
    return false;
  }
  const dkpool::PoolBuffer* vb = dk_loader_buffer_find(ld->hfrag_vertices);
  const dkpool::PoolBuffer* ib = dk_loader_buffer_find(ld->hfrag_indices);
  if (vb == nullptr || ib == nullptr) {
    s_diag.no_buffers++;  // FIX 117
    switch_run_logf("[dk] hfrag level %s: loader buffers missing", name.c_str());
    return false;
  }
  if (hf->wang_tree_tex_id[0] < 0 || (size_t)hf->wang_tree_tex_id[0] >= ld->textures.size()) {
    switch_run_logf("[dk] hfrag level %s: wang tex id %d out of range (%zu)", name.c_str(),
                    hf->wang_tree_tex_id[0], ld->textures.size());
    return false;
  }
  ensure_montage_indices();
  if (s_montage_ib == 0) {
    return false;
  }
  dkpool::BufferPool* pool = dkdev::buffer_pool();
  if (pool == nullptr) {
    return false;
  }
  // Montage vertex buffer (GL load_hfrag_level's montage generation).
  struct MontageVertex {
    float x, y, u, v;
  };
  static MontageVertex mont[kNumBuckets * kNumTiles * 4];
  for (int bucket_idx = 0; bucket_idx < kNumBuckets; bucket_idx++) {
    for (int tile_idx = 0; tile_idx < kNumTiles; tile_idx++) {
      MontageVertex* tile = &mont[(bucket_idx * kNumTiles + tile_idx) * 4];
      const int tx = tile_idx % 4;
      const int ty = tile_idx / 4;
      tile[0].x = tx * 0.25f;
      tile[1].x = tx * 0.25f + 0.25f;
      tile[2].x = tx * 0.25f;
      tile[3].x = tx * 0.25f + 0.25f;
      tile[0].y = ty * 0.25f;
      tile[1].y = ty * 0.25f;
      tile[2].y = ty * 0.25f + 0.25f;
      tile[3].y = ty * 0.25f + 0.25f;
      const int montage_idx = hf->buckets[bucket_idx].montage_table[tile_idx];
      const int mx = montage_idx & 15;
      const int my = montage_idx / 16;
      tile[0].u = mx * 0.0625f;
      tile[1].u = mx * 0.0625f + 0.0625f;
      tile[2].u = mx * 0.0625f;
      tile[3].u = mx * 0.0625f + 0.0625f;
      tile[0].v = my * 0.125f;
      tile[1].v = my * 0.125f;
      tile[2].v = my * 0.125f + 0.125f;
      tile[3].v = my * 0.125f + 0.125f;
    }
  }
  const uint32_t mont_bytes = kNumBuckets * kNumTiles * 4 * (uint32_t)sizeof(MontageVertex);
  // FIX 200 (AI-assisted): one buffer per slot, reused (always the same size). It was acquired again
  // at every level load and never released.
  if (L->montage_vb == 0) {
    const dkpool::PoolBuffer mvb = pool->acquire(mont_bytes);
    L->montage_vb = mvb.ok() ? mvb.gpu : 0;
  }
  if (L->montage_vb == 0 || !dkdev::copy_to_gpu(L->montage_vb, mont, mont_bytes).ok) {
    switch_run_logf("[dk] hfrag level %s: montage verts FAILED", name.c_str());
    return false;
  }
  L->in_use = true;
  L->name = name;
  L->load_id = ld->load_id;
  L->hf = hf;
  L->vert_gpu = vb->gpu;
  L->vert_bytes = (uint64_t)hf->vertices.size() * sizeof(tfrag3::HfragmentVertex);
  L->idx_gpu = ib->gpu;
  L->wang_id = ld->textures[hf->wang_tree_tex_id[0]];
  L->tod_valid = false;
  // Render targets + tod palette are per SLOT and never freed (image memory
  // never comes back, P8): reused when a slot reloads.
  if (!L->rts_ok) {
    bool ok = true;
    for (int i = 0; i < kNumBuckets; i++) {
      if (L->rt[i] == 0) {
        L->rt[i] = dktexgpu::create_render_target(kMontSize, kMontSize);
      }
      ok = ok && L->rt[i] != 0;
    }
    L->rts_ok = ok;
    if (!ok) {
      switch_run_logf("[dk] hfrag level %s: render targets FAILED", name.c_str());
    }
  }
  if (L->tod_id == 0) {
    static uint8_t zeros[kTodColors * 4] = {};
    L->tod_id = dktexgpu::upload_rgba8(kTodColors, 1, zeros);
    if (L->tod_id == 0) {
      switch_run_logf("[dk] hfrag level %s: tod texture FAILED", name.c_str());
    }
  }
  switch_run_logf("[dk] hfrag level %s loaded: verts %zu corners %zu", name.c_str(),
                  hf->vertices.size(), hf->corners.size());
  return L->rts_ok && L->tod_id != 0;
}

bool itimes_eq(const math::Vector<s32, 4> a[4], const math::Vector<s32, 4> b[4]) {
  return memcmp(a, b, sizeof(math::Vector<s32, 4>) * 4) == 0;
}

}  // namespace

void on_level_unload(uint64_t load_id) {
  // record_world can run again without a new build_frame (no new frame from the game), so the
  // pointer into the level must go now.
  for (auto& L : s_lev) {
    if (L.in_use && L.load_id == load_id) {
      L.in_use = false;
      L.cam_valid = false;
      L.hf = nullptr;
    }
  }
}

int levels_to_draw() {
  int n = 0;
  for (const auto& L : s_lev) {
    n += L.in_use && L.cam_valid;
  }
  return n;
}

void build_frame(Loader* loader) {
  for (auto& Lv : s_lev) {
    Lv.cam_valid = false;
  }
  // FIX 144 (AI-assisted): count and report EVERY build call, including the ones that
  // captured nothing. T113/FIX 117 printed this summary only after `s_ncap != 0`, so the
  // real hardware failure -- bucket 8 has never yielded a packet on any run (jak1 and
  // jak3 alike; the jak3 desert ground / hfrag terrain never drew a pixel) -- returned
  // at the `s_ncap == 0` early-out BEFORE the diag line could fire. cap0 counts the
  // empty builds so one run log now names the failure mode instead of printing nothing.
  s_build++;
  if (s_ncap == 0) {
    s_diag.no_data++;
  }
  if (s_build == 1 || s_build % 600 == 0) {
    switch_run_logf(
        "[dk] hfrag cap %llu | pkts %llu head-call %llu empty %llu break %llu bad-tag %llu | "
        "no-level %llu load-fail %llu ok %llu | cap0 %llu",
        (unsigned long long)s_build, (unsigned long long)s_diag.packets,
        (unsigned long long)s_diag.head_call, (unsigned long long)s_diag.empty,
        (unsigned long long)s_diag.walk_break, (unsigned long long)s_diag.bad_tag,
        (unsigned long long)s_diag.no_level,
        (unsigned long long)s_diag.load_fail, (unsigned long long)s_diag.level_ok,
        (unsigned long long)s_diag.no_data);
  }
  if (DKHF_NEED_LOADER && loader == nullptr) {
    return;
  }
  if (s_ncap == 0) {
    return;
  }
  for (uint32_t c = 0; c < s_ncap; c++) {
    std::string name = s_cap[c].pc.level_name;
    if (name == "desert-vis") {  // GL's rename
      name = "dst";
    }
    const LevelData* ld = DKHF_LEVEL(loader, name);
    if (ld == nullptr || !ld->level) {
      // FIX 117: this was silent on hardware -- count it and name it once.
      s_diag.no_level++;
      bool known = false;
      for (int i = 0; i < s_no_level_names; i++) {
        if (name == s_no_level_name[i]) {
          known = true;
          break;
        }
      }
      if (!known && s_no_level_names < 4) {
        snprintf(s_no_level_name[s_no_level_names], sizeof(s_no_level_name[0]), "%.15s",
                 name.c_str());
        s_no_level_names++;
        switch_run_logf("[dk] hfrag: level '%s' not loaded (loader miss)", name.c_str());
      }
      continue;
    }
    // Resolve a slot (GL get_hfrag_level): reuse by name+load_id, else a free
    // slot, else the least recently used one.
    Level* L = nullptr;
    for (auto& cand : s_lev) {
      if (cand.in_use && cand.name == name && cand.load_id == ld->load_id) {
        L = &cand;
        break;
      }
    }
    if (L == nullptr) {
      for (auto& cand : s_lev) {
        if (!cand.in_use) {
          L = &cand;
          break;
        }
      }
    }
    if (L == nullptr) {
      L = &s_lev[0];
      for (auto& cand : s_lev) {
        if (cand.last_build < L->last_build) {
          L = &cand;
        }
      }
    }
    if (!L->in_use || L->name != name || L->load_id != ld->load_id) {
      if (L->failed_build != 0 && s_build - L->failed_build < 60) {
        continue;
      }
      const bool loaded = load_level(L, ld, name);
      L->failed_build = loaded ? 0 : s_build;
      if (!loaded) {
        s_diag.load_fail++;
        L->in_use = false;
        L->hf = nullptr;
        continue;
      }
      s_stats_levels++;
    }
    s_diag.level_ok++;
    L->last_build = s_build;
    // Visibility: in view and, FIX 202, not hidden by the level's visibility string (GL
    // render_hfrag_level). Every hidden corner is ground, and montage tiles, not drawn.
    const uint8_t* occ = dktf::occlusion_string_level(s_cap[c].level);
    for (auto& b : L->bucket_used) {
      b = false;
    }
    uint32_t vis_count = 0, used_count = 0;
    for (size_t bucket_idx = 1; bucket_idx < L->hf->buckets.size(); bucket_idx++) {
      for (u32 corner_idx : L->hf->buckets[bucket_idx].corners) {
        if (corner_idx >= L->hf->corners.size() || corner_idx >= (size_t)kNumCorners) {
          continue;
        }
        const auto& corner = L->hf->corners[corner_idx];
        bool vis = sphere_in_view_ref(corner.bsphere, s_cap[c].pc.camera.planes);
        const size_t occ_byte = (size_t)L->hf->occlusion_offset + corner.vis_id / 8;
        if (vis && occ != nullptr && occ_byte < 128 * 16) {
          vis = (occ[occ_byte] & (1 << (7 - (corner.vis_id & 7)))) != 0;
        }
        L->corner_vis[corner_idx] = vis;
        if (vis) {
          L->bucket_used[bucket_idx] = true;
          vis_count++;
        }
      }
    }
    for (bool used : L->bucket_used) {
      if (used) {
        used_count++;
      }
    }
    s_diag.vis_corners = vis_count;
    s_diag.used_buckets = used_count;
    // Camera (same inputs as the tfrag build).
    const auto& cam = s_cap[c].pc.camera;
    memcpy(L->cam.camera, cam.camera, sizeof(L->cam.camera));
    const auto pcm = make_new_cam_mat(cam.rot, cam.perspective, cam.fog.x(), cam.hvdf_off.z());
    memcpy(L->cam.pc_camera, pcm.data(), sizeof(L->cam.pc_camera));
    L->cam.hvdf_off = cam.hvdf_off;
    L->cam.trans = cam.trans;
    L->cam.fog = cam.fog;
    L->cam_valid = true;
    // Time-of-day palette (deferred upload; recorded by the world recorder).
    if (L->tod_id != 0 && (!L->tod_valid || !itimes_eq(L->tod_itimes, cam.itimes))) {
      static std::vector<math::Vector<u8, 4>> colors;
      colors.resize(L->hf->time_of_day_colors.color_count);
      interp_time_of_day(cam.itimes, L->hf->time_of_day_colors, colors.data());
      if (dktexgpu::update_rgba8_deferred(L->tod_id, L->hf->time_of_day_colors.color_count, 1,
                                          colors.data())) {
        memcpy(L->tod_itimes, cam.itimes, sizeof(L->tod_itimes));
        L->tod_valid = true;
      }
    }
  }
}

// ---- GPU half: Switch only (DK_HOST_REPLAY links just the CPU half above) ----
#if defined(__SWITCH__)

// GL's montage state: no depth test, no blend, no cull.
void record_montage_state(DkCmdBuf cb) {
  DkDepthStencilState ds;
  dkDepthStencilStateDefaults(&ds);
  ds.depthTestEnable = false;
  ds.depthWriteEnable = false;
  dkCmdBufBindDepthStencilState(cb, &ds);
  DkColorState cs;
  dkColorStateDefaults(&cs);
  dkCmdBufBindColorState(cb, &cs);
  DkBlendState bs;
  dkBlendStateDefaults(&bs);
  dkCmdBufBindBlendStates(cb, 0, &bs, 1);
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  dkCmdBufBindRasterizerState(cb, &rs);
}

// HfragmentVertex (16 B): height f32 @0, vi u32 @4, color_index u16 @8,
// u,v u8 x2 @10 (shader locations 0..3, GL load_hfrag_level attrib order).
const DkVtxAttribState kHfragAttribs[] = {
    {0, 0, 0, DkVtxAttribSize_1x32, DkVtxAttribType_Float, 0},
    {0, 0, 8, DkVtxAttribSize_1x16, DkVtxAttribType_Uint, 0},
    {0, 0, 10, DkVtxAttribSize_2x8, DkVtxAttribType_Uint, 0},
    {0, 0, 4, DkVtxAttribSize_1x32, DkVtxAttribType_Uint, 0},
};
const DkVtxAttribState kMontageAttribs[] = {
    {0, 0, 0, DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
    {0, 0, 8, DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
};

void record_world(int fb_w, int fb_h) {
  if (!dkdev::hfrag_shaders_loaded() || !dkdev::hfrag_montage_shaders_loaded()) {
    return;
  }
  if (levels_to_draw() == 0) {
    return;
  }
  dkring::FrameRing* ring = dkdev::ubo_ring();
  if (ring == nullptr || ring->segment_size() == 0) {
    return;
  }
  DkCmdBuf cb = dkdev::cmd_handle();
  const DkGpuAddr data = dkMemBlockGetGpuAddr(dkdev::data_mem());
  dkCmdBufBindImageDescriptorSet(cb, data + dkdev::desc_off() + 0x100, kTexImages);
  if (const uint32_t inv = dktexgpu::desc_invalidate_flags()) {  // FIX 159
    dkCmdBufBarrier(cb, DkBarrier_None, inv);
  }
  dkCmdBufBindSamplerDescriptorSet(cb, data + dkdev::sampler_set_off(),
                                   dkdev::sampler_set_count());

  // ---- montage pass: wang tree -> 128x128 RT per used bucket -----------------
  uint8_t samp = 0;
  if (!dkpipe::find_sampler(false, false, true, false, &samp)) {  // REPEAT + LINEAR
    s_stats_misses++;
    return;
  }
  {
    DkShader vsh = dkdev::hfrag_montage_vsh();
    DkShader fsh = dkdev::hfrag_montage_fsh();
    DkShader const* sh[] = {&vsh, &fsh};
    dkCmdBufBindShaders(cb, DkStageFlag_GraphicsMask, sh, 2);
    const DkVtxBufferState vbuf = {16, 0};
    dkCmdBufBindVtxAttribState(cb, kMontageAttribs, 2);
    dkCmdBufBindVtxBufferState(cb, &vbuf, 1);
    dkCmdBufSetPrimitiveRestart(cb, true, UINT32_MAX);
    record_montage_state(cb);
    DkViewport vp = {0.0f, 0.0f, (float)kMontSize, (float)kMontSize, 0.0f, 1.0f};
    DkScissor sc = {0, 0, kMontSize, kMontSize};
    bool first = true;
    for (auto& Lv : s_lev) {
      Level* L = &Lv;
      if (!L->in_use || !L->cam_valid || L->montage_vb == 0) {
        continue;
      }
      const uint32_t wang_slot = dktexgpu::slot_of(L->wang_id);
      if (wang_slot == UINT32_MAX) {
        s_stats_misses++;
        continue;
      }
      if (first) {
        dkCmdBufBindVtxBuffer(cb, 0, L->montage_vb, kNumBuckets * kNumTiles * 4 * 16);
        dkCmdBufBindIdxBuffer(cb, DkIdxFormat_Uint32, s_montage_ib);
        first = false;
      } else {
        dkCmdBufBindVtxBuffer(cb, 0, L->montage_vb, kNumBuckets * kNumTiles * 4 * 16);
      }
      dkCmdBufBindTexture(cb, DkStage_Fragment, 0, dkMakeTextureHandle(wang_slot, samp));
      for (int bi = 1; bi < kNumBuckets; bi++) {  // bucket 0 is not drawn (GL)
        if (!L->bucket_used[bi] || L->rt[bi] == 0) {
          continue;
        }
        const DkImage* img = (const DkImage*)dktexgpu::image_of(L->rt[bi]);
        if (img == nullptr) {
          continue;
        }
        DkImageView view;
        dkImageViewDefaults(&view, img);
        dkCmdBufBindRenderTarget(cb, &view, nullptr);
        dkCmdBufSetViewports(cb, 0, &vp, 1);
        dkCmdBufSetScissors(cb, 0, &sc, 1);
        dkCmdBufDrawIndexed(cb, DkPrimitive_TriangleStrip, kIndsPerBucket, 1,
                            bi * kIndsPerBucket, 0, 0);
      }
    }
    // The main pass samples the RTs this pass just wrote (same barrier as the
    // ocean texture pass / eye pass).
    dkCmdBufBarrier(cb, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    dkdev::rebind_frame_target();
  }

  // ---- main pass: the visible corner strips ----------------------------------
  const uint8_t* fog = dktf::frame_draws().fog_rgba;
  {
    DkShader vsh = dkdev::hfrag_vsh();
    DkShader fsh = dkdev::hfrag_fsh();
    DkShader const* sh[] = {&vsh, &fsh};
    dkCmdBufBindShaders(cb, DkStageFlag_GraphicsMask, sh, 2);
    const DkVtxBufferState vbuf = {16, 0};
    dkCmdBufBindVtxAttribState(cb, kHfragAttribs, 4);
    dkCmdBufBindVtxBufferState(cb, &vbuf, 1);
    dkCmdBufSetPrimitiveRestart(cb, true, UINT32_MAX);
    DkViewport vp = {0.0f, 0.0f, (float)fb_w, (float)fb_h, 0.0f, 1.0f};
    DkScissor sc = {0, 0, (uint32_t)fb_w, (uint32_t)fb_h};
    dkCmdBufSetViewports(cb, 0, &vp, 1);
    dkCmdBufSetScissors(cb, 0, &sc, 1);

    s_stats_frames++;
    uint32_t draws = 0, corners = 0;
    for (auto& Lv : s_lev) {
      Level* L = &Lv;
      if (!L->in_use || !L->cam_valid) {
        continue;
      }
      const uint32_t tod_slot = dktexgpu::slot_of(L->tod_id);
      if (tod_slot == UINT32_MAX) {
        s_stats_misses++;
        continue;
      }
      // Draw mode -> pipeline state (GL setup_opengl_from_draw_mode, mipmap off).
      dktf::DrawCmd c = {};
      dktf::fill_draw_state(L->hf->draw_mode, &c);
      dkpipe::DrawModeAxes ax;
      ax.depth_test = c.depth_test;
      ax.depth_op = c.depth_test ? (dkpipe::Compare)c.depth_op : dkpipe::Compare::Always;
      ax.depth_write = c.depth_write;
      ax.blend = (dkpipe::Blend)c.blend;
      ax.clamp_s = c.clamp_s;
      ax.clamp_t = c.clamp_t;
      ax.filt = c.filt;
      ax.mipmap = false;  // GL setup_opengl_from_draw_mode(..., false)
      uint8_t msamp = 0;
      const dkpipe::PipelineDesc* desc = dkpipe::find_for_draw_mode(ax, &msamp);
      if (desc == nullptr) {
        s_stats_misses++;
        continue;
      }
      // The montage textures use REPEAT + LINEAR regardless of the draw mode
      // (GL sets both explicitly before drawing).
      uint8_t tsamp = 0;
      if (!dkpipe::find_sampler(false, false, true, false, &tsamp)) {
        s_stats_misses++;
        continue;
      }
      // Per-level UBOs: camera (vertex) + fog (fragment).
      dkring::Alloc va = ring->alloc(kUboSize, 0x100);
      dkring::Alloc fa = ring->alloc(kUboSize, 0x100);
      if (!va.ok() || !fa.ok()) {
        s_stats_ubo_fail++;
        continue;
      }
      dktf::VertParams vp0;
      dktf::fill_vert(&vp0, L->cam.camera, L->cam.pc_camera, L->cam.hvdf_off, L->cam.trans,
                      L->cam.fog, false);
      memcpy(va.cpu, &vp0, sizeof(vp0));
      dktf::FragParams fp0;
      math::Vector<uint8_t, 4> fogv(fog[0], fog[1], fog[2], fog[3]);
      dktf::fill_frag(&fp0, -dktf::kAlphaMaxNormal, dktf::kAlphaMaxNormal, fogv, 1.f, false);
      memcpy(fa.cpu, &fp0, sizeof(fp0));

      dkpipe::record_graphics_state(cb, *desc);
      dkCmdBufBindVtxBuffer(cb, 0, L->vert_gpu, L->vert_bytes);
      dkCmdBufBindIdxBuffer(cb, DkIdxFormat_Uint32, L->idx_gpu);
      dkCmdBufBindUniformBuffer(cb, DkStage_Vertex, 7, va.gpu, kUboSize);
      dkCmdBufBindUniformBuffer(cb, DkStage_Fragment, 7, fa.gpu, kUboSize);
      dkCmdBufBindTexture(cb, DkStage_Vertex, 0, dkMakeTextureHandle(tod_slot, 0));
      for (int bi = 1; bi < kNumBuckets; bi++) {
        if (!L->bucket_used[bi] || L->rt[bi] == 0) {
          continue;
        }
        const uint32_t mont_slot = dktexgpu::slot_of(L->rt[bi]);
        if (mont_slot == UINT32_MAX) {
          s_stats_misses++;
          continue;
        }
        dkCmdBufBindTexture(cb, DkStage_Fragment, 0, dkMakeTextureHandle(mont_slot, tsamp));
        for (u32 corner_idx : L->hf->buckets[bi].corners) {
          if (corner_idx >= L->hf->corners.size() || !L->corner_vis[corner_idx]) {
            continue;
          }
          const auto& corner = L->hf->corners[corner_idx];
          dkCmdBufDrawIndexed(cb, DkPrimitive_TriangleStrip, corner.index_length, 1,
                              corner.index_start, 0, 0);
          draws++;
          corners++;
        }
      }
    }
    s_stats_draws += draws;
    s_stats_corners += corners;
    if (s_stats_frames == 1 || s_stats_frames % 600 == 0) {
      switch_run_logf("[dk] hfrag frame %llu: levels %llu draws %llu corners %llu misses %llu "
                      "ubo_fail %llu",
                      (unsigned long long)s_stats_frames, (unsigned long long)s_stats_levels,
                      (unsigned long long)draws, (unsigned long long)corners,
                      (unsigned long long)s_stats_misses, (unsigned long long)s_stats_ubo_fail);
    }
  }
}

#endif  // __SWITCH__

// FIX 117: diagnostics accessor (host replay test + "[dk] hfrag cap" line).
const Diag& diag() {
  return s_diag;
}

// FIX 117: test hook -- see HfragDk.h. Appends one packet to this frame's capture.
void capture_packet(const TfragPcPortData* pc, int level) {
  if (pc == nullptr || s_ncap >= kMaxLevels) {
    return;
  }
  memcpy(&s_cap[s_ncap].pc, pc, sizeof(TfragPcPortData));
  s_cap[s_ncap].pc.level_name[11] = '\0';
  s_cap[s_ncap].valid = true;
  s_cap[s_ncap].level = level;
  s_ncap++;
  s_diag.packets++;
}

}  // namespace dkhfrag

#endif  // __SWITCH__ || DK_HOST_REPLAY

