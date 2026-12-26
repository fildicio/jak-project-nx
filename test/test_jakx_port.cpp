// Jak X port (AI-assisted): host tests for the shared-code changes. No ISO needed.
// Each group checks the Jak X behaviour and, where code is shared, that Jak 1/2/3 did not move.

#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "common/custom_data/Tfrag3Data.h"
#include "common/goos/Reader.h"
#include "common/serialization/subtitles/subtitles.h"
#include "common/texture/texture_slots.h"
#include "common/type_system/TypeSystem.h"
#include "common/type_system/deftype.h"
#include "common/util/FileUtil.h"
#include "common/util/font/font_utils.h"
#include "common/versions/versions.h"

#include "decompiler/extractor/extractor_util.h"
#include "decompiler/level_extractor/extract_level.h"
#include "goalc/data_compiler/DataObjectGenerator.h"
#include "goalc/data_compiler/game_text_common.h"
#include "gtest/gtest.h"

// ---------------- texture slots ----------------

TEST(JakXPort, AnimatedTextureSlots) {
  const auto& slots = jakx_animated_texture_slots();
  ASSERT_EQ(slots.size(), 52);
  // the order is the slot index used by the game, so pin both ends
  EXPECT_EQ(slots.front(), "clouds");
  EXPECT_EQ(slots.back(), "environment-interface-screen-02-dest");
  EXPECT_EQ(std::set<std::string>(slots.begin(), slots.end()).size(), slots.size());
  EXPECT_EQ(jak2_animated_texture_slots().size(), 32);
  EXPECT_EQ(jak3_animated_texture_slots().size(), 100);
}

// ---------------- fonts and languages ----------------

TEST(JakXPort, FontBankLookup) {
  auto* bank = get_font_bank(GameTextVersion::JAKX);
  ASSERT_NE(bank, nullptr);
  EXPECT_EQ(bank->version(), GameTextVersion::JAKX);
  EXPECT_EQ(get_font_bank("jakx"), bank);
  EXPECT_EQ(get_font_bank_from_game_version(GameVersion::JakX), bank);
  EXPECT_NE(get_font_bank(GameTextVersion::JAK3), bank);
  EXPECT_EQ(get_font_bank_from_game_version(GameVersion::Jak3),
            get_font_bank(GameTextVersion::JAK3));
}

TEST(JakXPort, BackslashDecodingIsJakXOnly) {
  const char* raw = "A\\B";
  EXPECT_EQ(get_font_bank(GameTextVersion::JAKX)->convert_game_to_utf8(raw), "A\\c5cB");
  EXPECT_EQ(get_font_bank(GameTextVersion::JAK3)->convert_game_to_utf8(raw), "A\\\\B");
}

TEST(JakXPort, GameNameAndLocale) {
  EXPECT_TRUE(valid_game_version("jakx"));
  EXPECT_EQ(lookup_locale_code(GameVersion::JakX, 0), "en-US");
  EXPECT_EQ(lookup_locale_code(GameVersion::JakX, 24), "gl-ES");
}

// ---------------- ISO database ----------------

TEST(JakXPort, IsoDatabaseSerials) {
  const auto& db = extractor_iso_database();
  ASSERT_EQ(db.count("SCUS-97429"), 1);
  ASSERT_EQ(db.count("SCES-53286"), 1);
  EXPECT_EQ(db.at("SCUS-97429").size(), 2);  // NTSC v1 and v2
  EXPECT_EQ(db.at("SCES-53286").size(), 1);
  for (const auto* serial : {"SCUS-97429", "SCES-53286"}) {
    for (const auto& [elf_hash, info] : db.at(serial)) {
      EXPECT_EQ(info.game_name, "jakx");
    }
  }
  EXPECT_EQ(db.count("SCUS-97124"), 1);  // Jak 1 is still there
}

// ---------------- game text compiler ----------------

namespace {
const char* kTextOutput = "jakx_port_test";

std::vector<u8> compile_one_bank(GameTextVersion version,
                                 const std::vector<std::pair<int, std::string>>& lines) {
  GameTextDB db;
  auto bank = std::make_shared<GameTextBank>(0);
  for (const auto& [id, line] : lines) {
    bank->set_line(id, line);
  }
  db.add_bank("common", bank);
  db.set_version(version);
  compile_game_text({}, db, kTextOutput);
  auto data = file_util::read_binary_file(
      file_util::get_file_path({"out", kTextOutput, "iso", "0COMMON.TXT"}));
  fs::remove_all(file_util::get_file_path({"out", kTextOutput}));
  return data;
}

// independent reader for the Jak X text object
std::vector<std::pair<int, std::string>> decode_jakx_text(const std::vector<u8>& file) {
  u32 base = 0;  // the v2 header's length is the offset of the object data
  memcpy(&base, file.data() + 4, 4);
  auto word = [&](u32 byte) {
    u32 v = 0;
    memcpy(&v, file.data() + base + byte, 4);
    return v;
  };
  auto byte = [&](u32 offset) -> u32 { return file.at(base + offset); };

  const u32 count = word(4);
  const u32 dic_index = word(16);
  const u32 dic_data = word(20);
  const u32 text = word(24);
  const u32 text_data = word(28);

  std::vector<std::pair<int, std::string>> result;
  for (u32 i = 0; i < count; i++) {
    const int id = word(text + i * 8);
    u32 at = text_data + word(text + i * 8 + 4);
    u32 entries = byte(at++);
    const bool wide = entries & 0x80;
    entries &= 0x7f;
    if (entries == 127) {
      u32 add;
      do {
        add = byte(at++);
        entries += add;
      } while (add == 255);
    }
    std::string line;
    for (u32 j = 0; j < entries; j++) {
      u32 index = byte(at++);
      if (wide) {
        index |= byte(at++) << 8;
      }
      const u32 entry = dic_data + word(dic_index + index * 4);
      for (u32 k = 0; k < byte(entry); k++) {
        line.push_back(byte(entry + 1 + k));
      }
    }
    result.emplace_back(id, line);
  }
  return result;
}

std::string long_line() {
  // no repeated structure for the pair compression to remove, forces the extended count
  std::string result;
  u32 state = 1;
  for (int i = 0; i < 600; i++) {
    state = state * 1103515245 + 12345;
    result.push_back('A' + (state >> 16) % 26);
  }
  return result;
}
}  // namespace

TEST(JakXPort, TextCompilerIsStableAndDecodable) {
  const std::vector<std::pair<int, std::string>> lines = {{1, "PRESS START"},
                                                          {2, "PRESS START"},
                                                          {3, "START RACE"},
                                                          {4, ""},
                                                          {5, long_line()}};
  const auto first = compile_one_bank(GameTextVersion::JAKX, lines);
  const auto second = compile_one_bank(GameTextVersion::JAKX, lines);
  EXPECT_EQ(first, second);
  EXPECT_EQ(decode_jakx_text(first), lines);
}

TEST(JakXPort, TextOutputOfOtherGamesUnchanged) {
  const std::vector<std::pair<int, std::string>> lines = {{1, "PRESS START"}, {2, "PRESS START"}};

  // the layout used before the Jak X compiler was added
  DataObjectGenerator gen;
  gen.add_type_tag("game-text-info");
  gen.add_word(lines.size());
  gen.add_word(0);
  gen.add_ref_to_string_in_pool("common");
  for (const auto& [id, line] : lines) {
    gen.add_word(id);
    gen.add_ref_to_string_in_pool(line);
  }
  const auto expected = gen.generate_v2();

  for (auto version : {GameTextVersion::JAK1_V1, GameTextVersion::JAK1_V2, GameTextVersion::JAK2,
                       GameTextVersion::JAK3}) {
    EXPECT_EQ(compile_one_bank(version, lines), expected);
  }
}

// ---------------- type system ----------------

namespace {
void add_type(TypeSystem& ts, const std::string& str) {
  goos::Reader reader;
  auto& in = reader.read_from_string(str).as_pair()->cdr.as_pair()->car.as_pair()->cdr;
  parse_deftype(in, &ts);
}
}  // namespace

TEST(JakXPort, ReverseLookupWithTwoStrides) {
  TypeSystem ts;
  ts.add_builtin_types(GameVersion::JakX);
  add_type(ts, "(deftype my-row (structure) ((cells uint32 4)))");
  add_type(ts, "(deftype my-grid (structure) ((rows my-row 8 :inline)))");

  DerefKind deref;
  deref.size = 4;
  deref.sign_extend = false;
  deref.reg_kind = RegClass::GPR_64;

  FieldReverseLookupInput input;
  input.base_type = ts.make_typespec("my-grid");
  input.stride = 16;  // row index
  input.stride2 = 4;  // cell index
  input.deref = deref;
  auto result = ts.reverse_field_lookup(input);
  ASSERT_TRUE(result.success);
  ASSERT_EQ(result.tokens.size(), 4);
  EXPECT_EQ(result.tokens.at(0).print(), "rows");
  EXPECT_EQ(result.tokens.at(1).kind, FieldReverseLookupOutput::Token::Kind::VAR_IDX);
  EXPECT_EQ(result.tokens.at(1).idx, 0);
  EXPECT_EQ(result.tokens.at(2).print(), "cells");
  EXPECT_EQ(result.tokens.at(3).kind, FieldReverseLookupOutput::Token::Kind::VAR_IDX);
  EXPECT_EQ(result.tokens.at(3).idx, 1);

  // the same two strides given in the other order index the same way round
  input.stride = 4;
  input.stride2 = 16;
  result = ts.reverse_field_lookup(input);
  ASSERT_TRUE(result.success);
  EXPECT_EQ(result.tokens.at(1).idx, 1);
  EXPECT_EQ(result.tokens.at(3).idx, 0);
}

TEST(JakXPort, HandleTypeOnField) {
  TypeSystem ts;
  ts.add_builtin_types(GameVersion::JakX);
  add_type(ts, "(deftype handle (uint64) ())");
  add_type(ts, "(deftype my-holder (structure) ((target handle :handle-type string)))");

  DerefKind deref;
  deref.size = 8;
  deref.sign_extend = false;
  deref.reg_kind = RegClass::GPR_64;

  FieldReverseLookupInput input;
  input.base_type = ts.make_typespec("my-holder");
  input.deref = deref;
  auto load = ts.reverse_field_lookup(input);
  ASSERT_TRUE(load.success);
  EXPECT_EQ(load.result_type.print(), "(handle string)");

  input.deref->is_store = true;
  auto store = ts.reverse_field_lookup(input);
  ASSERT_TRUE(store.success);
  EXPECT_EQ(store.result_type.print(), "handle");

  EXPECT_ANY_THROW(
      add_type(ts, "(deftype my-bad (structure) ((target uint64 :handle-type string)))"));
}

// ---------------- extractor ----------------

TEST(JakXPort, RenderTargetTexturesStayUncompressed) {
  auto make = [](const char* name) {
    tfrag3::Texture tex;
    tex.w = 16;
    tex.h = 16;
    tex.data.assign(16 * 16, 0xff204060);
    tex.debug_name = name;
    tex.debug_tpage_name = "cars";
    return tex;
  };

  decompiler::set_bcn_keep_render_targets(true);  // Jak X
  auto target = make("body-dest");
  decompiler::apply_bcn_compression(&target, true);
  EXPECT_EQ(target.format, tfrag3::TEXTURE_FMT_RGBA);
  EXPECT_EQ(target.data.size(), 16 * 16);
  auto source = make("body-base");
  decompiler::apply_bcn_compression(&source, true);
  EXPECT_EQ(source.format, tfrag3::TEXTURE_FMT_BC1);

  decompiler::set_bcn_keep_render_targets(false);  // Jak 1/2/3: names don't matter
  auto other = make("body-dest");
  decompiler::apply_bcn_compression(&other, true);
  EXPECT_EQ(other.format, tfrag3::TEXTURE_FMT_BC1);
}

TEST(JakXPort, ZeroTextureIdIsUntexturedOnlyWhenEnabled) {
  decompiler::TextureDB db;
  EXPECT_EQ(db.remap_untextured(0), 0u);  // Jak 1/2/3 (default): unchanged
  EXPECT_EQ(db.remap_untextured(0x20003), 0x20003u);
  db.zero_id_is_untextured = true;  // Jak X
  EXPECT_EQ(db.remap_untextured(0), (u32)decompiler::TextureDB::kPlaceholderWhiteTexturePage << 16);
  EXPECT_EQ(db.remap_untextured(0x20003), 0x20003u);
}
