// FIX 195-200 (AI-assisted): each test repeats a bug found on 2026-12-24.
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

#include "common/util/FileUtil.h"
#include "common/util/compress.h"
#include "common/versions/versions.h"

#include "game/graphics/deko3d_renderer/HfragDk.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/loader/common.h"
#include "game/graphics/opengl_renderer/loader/loader_chunks.h"
#include "game/graphics/opengl_renderer/loader/loader_request.h"
#include "game/graphics/pipelines/dk_device.h"
#include "game/graphics/pipelines/opengl.h"
#include "game/graphics/texture/TexturePool.h"
#include "game/kernel/common/Ptr.h"
#include "game/kernel/common/kmemcard.h"
#include "game/runtime.h"
#include "game/switch/net_log_host.h"

#include "gtest/gtest.h"

void mc_mark_card_dirty();
void dktf_host_set_level(const char* name, std::unique_ptr<LevelData> ld);

// ---------------- FIX 195: a save cut short by a crash ----------------
namespace {
class SaveFiles : public ::testing::Test {
 protected:
  static constexpr u32 kData = 0x100000, kSummary = 0x200000, kOut = 0x300000, kInfo = 0x700000;

  void SetUp() override {
    m_old_mem = g_ee_main_mem;
    m_old_version = g_game_version;
    m_mem.assign(16 << 20, 0);
    g_ee_main_mem = m_mem.data();
    g_game_version = GameVersion::Jak1;
    m_dir = fs::temp_directory_path() / "jak-save-test";
    fs::remove_all(m_dir);
    fs::create_directories(m_dir);
    file_util::override_user_config_dir(m_dir, true);
    restart();
  }
  void TearDown() override {
    g_ee_main_mem = m_old_mem;
    g_game_version = m_old_version;
    fs::remove_all(m_dir);
  }
  void restart() {  // like starting the game again
    kmemcard_init_globals();
    mc_mark_card_dirty();
    poll();
  }
  void poll() {
    for (int i = 0; i < 8; i++) {
      MC_get_status(0, Ptr<mc_slot_info>(kInfo));
    }
  }
  bool shown() {
    poll();
    return Ptr<mc_slot_info>(kInfo)->files[0].present != 0;
  }
  int run() {
    for (int i = 0; i < 20000 && MC_check_result() == 0; i++) {
      MC_run();
    }
    return (int)MC_check_result();
  }
  // every save has its own number everywhere in the data
  int save(u8 v) {
    memset(m_mem.data() + kData, v, 0x40000);
    memset(m_mem.data() + kSummary, v, 256);
    MC_save(0, 0, Ptr<u8>(kData), Ptr<u8>(kSummary));
    return run();
  }
  // number of the loaded save, or minus the error
  int load() {
    memset(m_mem.data() + kOut, 0, 0x100000);
    MC_load(0, 0, Ptr<u8>(kOut));
    const int r = run();
    return r == (int)McStatusCode::OK ? m_mem[kOut + 1000] : -r;
  }
  fs::path bank(int b) {
    std::vector<fs::path> v;
    for (auto& e : fs::recursive_directory_iterator(m_dir)) {
      if (e.is_regular_file()) {
        v.push_back(e.path());
      }
    }
    std::sort(v.begin(), v.end());
    return v.at(b);
  }
  void damage(int b, int how) {
    const auto path = bank(b);
    if (how == 0) {
      fs::resize_file(path, 0);  // crash right after opening
    } else if (how == 1) {
      fs::resize_file(path, fs::file_size(path) / 2);  // crash half way
    } else {
      auto data = file_util::read_binary_file(path);  // right size, wrong contents
      data.at(data.size() / 2) ^= 0xff;
      file_util::write_binary_file(path, data.data(), data.size());
    }
  }

  std::vector<u8> m_mem;
  u8* m_old_mem = nullptr;
  GameVersion m_old_version;
  fs::path m_dir;
};
const int kOk = (int)McStatusCode::OK;
}  // namespace

TEST_F(SaveFiles, OneDamagedFileNeverHidesTheGoodSave) {
  for (int newest = 0; newest < 2; newest++) {
    for (int broken = 0; broken < 2; broken++) {
      for (int how = 0; how < 3; how++) {
        SCOPED_TRACE(testing::Message() << "newest " << newest << " broken " << broken << " how "
                                        << how);
        SetUp();
        ASSERT_EQ(save(11), kOk);  // file 0
        ASSERT_EQ(save(22), kOk);  // file 1
        if (newest == 0) {
          ASSERT_EQ(save(33), kOk);  // file 0 again
        }
        const int in_file[2] = {newest == 0 ? 33 : 11, 22};
        EXPECT_EQ(load(), in_file[newest]);
        damage(broken, how);
        restart();
        EXPECT_TRUE(shown());
        EXPECT_EQ(load(), in_file[broken ^ 1]);
        // the next save must be the one that loads, also after a restart
        EXPECT_EQ(save(44), kOk);
        EXPECT_EQ(load(), 44);
        restart();
        EXPECT_EQ(load(), 44);
        EXPECT_EQ(save(55), kOk);
        restart();
        EXPECT_EQ(load(), 55);
      }
    }
  }
}

TEST_F(SaveFiles, SaveWithoutLoadingFirstAfterACrash) {
  ASSERT_EQ(save(11), kOk);
  ASSERT_EQ(save(22), kOk);
  damage(0, 0);
  restart();
  EXPECT_EQ(save(44), kOk);
  restart();
  EXPECT_EQ(load(), 44);
}

TEST_F(SaveFiles, UnchangedSaveKeepsTheNewestFileSafe) {
  ASSERT_EQ(save(11), kOk);  // file 0
  ASSERT_EQ(save(22), kOk);  // file 1 = newest
  ASSERT_EQ(save(22), kOk);  // skipped: nothing changed
  ASSERT_EQ(save(33), kOk);  // must go to file 0, not over 22
  damage(0, 1);              // this one was cut short
  restart();
  EXPECT_EQ(load(), 22);
}

TEST_F(SaveFiles, EmptyAndFullyDamagedSlots) {
  EXPECT_FALSE(shown());
  EXPECT_LT(load(), 0);
  ASSERT_EQ(save(11), kOk);
  ASSERT_EQ(save(22), kOk);
  damage(0, 2);
  damage(1, 2);
  restart();
  EXPECT_TRUE(shown());
  EXPECT_LT(load(), 0);  // an error, never wrong data
  EXPECT_EQ(save(33), kOk);
  restart();
  EXPECT_EQ(load(), 33);
}

// ---------------- FIX 196: a cancelled background load ----------------
TEST(LoaderRequest, CancelWhileReadingDoesNotEatTheRealRequest) {
  std::string queued = "swamp", discard, reading = "swamp";  // background load, file being read
  // the game wants another level: cancel (as in Loader::set_want_levels)
  discard = "swamp";
  queued.clear();
  // next frames: this check used to forget the cancel, because nothing was queued any more
  for (int frame = 0; frame < 3; frame++) {
    EXPECT_FALSE(loader_request::discard_is_done(discard, queued, reading, false));
    if (queued.empty()) {
      loader_request::request("village2", &queued, &discard, reading);
    }
  }
  EXPECT_FALSE(loader_request::file_done(&queued, &discard, &reading)) << "swamp must be dropped";
  EXPECT_EQ(queued, "village2") << "the real request must survive";
  EXPECT_TRUE(discard.empty());
  reading = queued;
  EXPECT_TRUE(loader_request::file_done(&queued, &discard, &reading));
  EXPECT_TRUE(queued.empty());
}

TEST(LoaderRequest, CancelledLevelWantedAfterAllIsKept) {
  std::string queued, discard = "swamp", reading = "swamp";
  loader_request::request("swamp", &queued, &discard, reading);
  EXPECT_TRUE(loader_request::file_done(&queued, &discard, &reading));
  EXPECT_TRUE(queued.empty());
}

TEST(LoaderRequest, OldCancelDoesNotBlockForever) {
  EXPECT_TRUE(loader_request::discard_is_done("swamp", "", "", false));
  EXPECT_FALSE(loader_request::discard_is_done("swamp", "", "", true));  // still being uploaded
}

// ---------------- FIX 197: textures that share one GPU id ----------------
namespace {
struct FakeGl {
  static void no_gen(GLsizei n, GLuint* ids) {
    for (int i = 0; i < n; i++) {
      ids[i] = 1;
    }
  }
  FakeGl() {
    glad_glGenTextures = no_gen;
    glad_glGetIntegerv = [](GLenum, GLint* v) { *v = 0; };
    glad_glGetFloatv = [](GLenum, GLfloat* v) { *v = 1; };
    glad_glActiveTexture = [](GLenum) {};
    glad_glBindTexture = [](GLenum, GLuint) {};
    glad_glTexImage2D = [](GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,
                           const void*) {};
    glad_glGenerateMipmap = [](GLenum) {};
    glad_glTexParameterf = [](GLenum, GLenum, GLfloat) {};
    glad_glTexParameteri = [](GLenum, GLenum, GLint) {};
  }
};
void give(TexturePool& pool, PcTextureId id, u64 gpu, u32 slot) {
  TextureInput in;
  in.id = id;
  in.gpu_texture = (GLuint)gpu;
  in.w = in.h = 16;
  pool.give_texture_and_load_to_vram(in, slot);
}
}  // namespace

TEST(SharedTextures, IdLivesUntilTheLastEntryIsDone) {
  FakeGl gl;
  auto pool = std::make_unique<TexturePool>(GameVersion::Jak2);
  pool->set_defer_frames(10);
  pool->set_slot_guard_frames(10);
  const PcTextureId a(100, 0), b(101, 0);
  const u64 id = 500;
  give(*pool, a, id, 1);
  give(*pool, b, id, 2);
  for (int i = 0; i < 5; i++) {
    pool->tick_frame();
  }
  // level unload: both entries were drawn a moment ago
  EXPECT_FALSE(pool->unload_texture_if_idle(a, id));
  EXPECT_FALSE(pool->unload_texture_if_idle(b, id));
  EXPECT_TRUE(pool->is_unload_deferred(id));  // the loader must not delete its own copy either
  std::vector<u64> released;
  for (int i = 0; i < 40; i++) {
    pool->tick_frame();
    ASSERT_TRUE(pool->lookup(2).has_value());  // b is still on screen
    pool->retry_deferred_unloads(released);
    ASSERT_TRUE(released.empty()) << "deleted while still drawn, frame " << i;
    ASSERT_EQ(*pool->lookup(2), id);
  }
  for (int i = 0; i < 20; i++) {
    pool->tick_frame();
    pool->retry_deferred_unloads(released);
  }
  EXPECT_EQ(released, std::vector<u64>{id}) << "released exactly once";
  EXPECT_FALSE(pool->is_unload_deferred(id));
  EXPECT_EQ(*pool->lookup(1), pool->get_placeholder_texture());
  EXPECT_EQ(*pool->lookup(2), pool->get_placeholder_texture());
}

TEST(SharedTextures, SameTextureTwiceInOneEntry) {
  FakeGl gl;
  auto pool = std::make_unique<TexturePool>(GameVersion::Jak2);
  pool->set_defer_frames(10);
  pool->set_slot_guard_frames(0xFFFFFFFFu);  // normal play: hold while the game links it
  const PcTextureId a(100, 0);
  give(*pool, a, 500, 1);
  give(*pool, a, 500, 1);
  for (int i = 0; i < 100; i++) {
    pool->tick_frame();
  }
  EXPECT_FALSE(pool->unload_texture_if_idle(a, 500));
  EXPECT_FALSE(pool->unload_texture_if_idle(a, 500));
  EXPECT_TRUE(pool->is_unload_deferred(500));
  EXPECT_EQ(*pool->lookup(1), 500u);
  // the level comes back with a new id: now the old one can go
  give(*pool, a, 501, 1);
  std::vector<u64> released;
  for (int i = 0; i < 20; i++) {
    pool->tick_frame();
    pool->retry_deferred_unloads(released);
  }
  EXPECT_EQ(released, std::vector<u64>{500});
  EXPECT_EQ(*pool->lookup(1), 501u);
}

// ---------------- big textures on Mac/PC ----------------
TEST(LoaderChunks, RgbaRowOffsetIsInPixels) {
  const std::vector<u32> px(1024 * 256);
  EXPECT_EQ(loader_chunks::rgba_row(px.data(), 1024, 0), px.data());
  EXPECT_EQ(loader_chunks::rgba_row(px.data(), 1024, 128), px.data() + 128 * 1024);
}

// ---------------- FIX 198: the log address ----------------
TEST(NetLog, OnlyAnAddressInTheFileTurnsItOn) {
  std::string host;
  int port = 0;
  EXPECT_FALSE(switch_parse_log_host("", &host, &port));
  EXPECT_FALSE(switch_parse_log_host(" \r\n", &host, &port));
  EXPECT_TRUE(switch_parse_log_host("10.0.0.5:1234\r\n", &host, &port));
  EXPECT_EQ(host, "10.0.0.5");
  EXPECT_EQ(port, 1234);
  EXPECT_TRUE(switch_parse_log_host("10.0.0.5\n", &host, &port));
  EXPECT_EQ(port, 9000);
}

// ---------------- FIX 199: files read in slices ----------------
TEST(FileSlices, SameBytesAsOneRead) {
  const auto path = fs::temp_directory_path() / "jak-slice-test.bin";
  for (size_t size : {0ul, 1ul, 512ul * 1024, 512ul * 1024 + 1, 3000000ul}) {
    std::vector<u8> data(size);
    for (size_t i = 0; i < size; i++) {
      data[i] = u8(i * 7 + i / 512);
    }
    file_util::write_binary_file(path, data.data(), data.size());
    EXPECT_EQ(file_util::read_binary_file_sliced(path), data) << size;
  }
  fs::remove(path);
  EXPECT_THROW(file_util::read_binary_file_sliced(path), std::runtime_error);
}

// ---------------- FIX 200: jak3 desert ground ----------------
TEST(HfragUnload, ReloadsDoNotLeakAndAnUnloadedLevelIsNotDrawn) {
  const auto path = file_util::get_jak_project_dir() / "out" / "jak3" / "fr3" / "desert.fr3";
  if (!fs::exists(path)) {
    GTEST_SKIP() << "no jak3 desert.fr3";
  }
  const auto file = file_util::read_binary_file(path);
  const auto raw = compression::decompress_zstd(file.data(), file.size());
  TfragPcPortData pc = {};
  strcpy(pc.level_name, "deserttest");
  dkhfrag::capture_packet(&pc);
  u32 used = 0;
  for (int i = 0; i < 6; i++) {
    auto ld = std::make_unique<LevelData>();
    ld->level = std::make_unique<tfrag3::Level>();
    Serializer ser(raw.data(), raw.size());
    ld->level->serialize(ser);
    ld->textures.resize(ld->level->textures.size(), 1);
    const LevelData* level = ld.get();
    dktf_host_set_level("deserttest", std::move(ld));
    dkhfrag::build_frame(nullptr);
    ASSERT_EQ(dkhfrag::levels_to_draw(), 1);
    if (i == 1) {
      used = dkdev::buffer_pool()->outstanding();
    } else if (i > 1) {
      EXPECT_EQ(dkdev::buffer_pool()->outstanding(), used) << "reload " << i;
    }
    // unload, then draw again without a new frame from the game
    dkhfrag::on_level_unload(level->load_id);
    EXPECT_EQ(dkhfrag::levels_to_draw(), 0);
    dktf_host_set_level("deserttest", nullptr);
  }
}
