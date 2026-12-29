// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_sidebar_tweaks.h"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/leveldatabase/env_chromium.h"
#include "third_party/leveldatabase/src/include/leveldb/db.h"

namespace clu {
namespace {

// A length-delimited protobuf field.
std::string Sized(uint32_t number, std::string_view bytes) {
  std::string out;
  for (uint32_t value : {number << 3 | 2, static_cast<uint32_t>(bytes.size())}) {
    while (value >= 0x80) {
      out.push_back(static_cast<char>(value | 0x80));
      value >>= 7;
    }
    out.push_back(static_cast<char>(value));
  }
  return out.append(bytes);
}

std::string Document(const std::map<std::string, std::string>& fields) {
  std::string document = Sized(1, "projects/p/databases/d/documents/boosts/x");
  for (const auto& [key, value] : fields) {
    document += Sized(2, Sized(1, key) + Sized(2, Sized(17, value)));
  }
  // A varint and a fixed64 field to step over.
  return std::string("\x18\x01\x21\0\0\0\0\0\0\0\0", 11) + Sized(2, document);
}

std::string Key(std::string_view collection, std::string_view id) {
  const std::string end("\x00\x01", 2);
  return base::StrCat({"\x85", "remote_document", end, "\xBE", collection, end, "\xBE", id, end});
}

TEST(CluSidebarTweaksTest, ReadsADocumentsTexts) {
  const std::string document = Document({{"hostPattern", "a.example"}, {"title", "Mine"}});
  EXPECT_EQ(DocumentStrings(base::as_byte_span(document)),
            (std::map<std::string, std::string>{{"hostPattern", "a.example"}, {"title", "Mine"}}));
  for (size_t i = 0; i < document.size(); ++i) {
    DocumentStrings(base::as_byte_span(document).first(i));
  }
}

TEST(CluSidebarTweaksTest, BringsWhatRioCanDo) {
  const std::optional<SiteTweak> tweak = TweakFromFields({
      {"hostPattern", "*.news.example"},
      {"isActive", "true"},
      {"data", R"({"css": "h1 { color: red }", "zaps": ["#ad", "", "a{}"], "font": {"family": "Georgia"},
                   "textTransform": "uppercase", "textZoom": {"level": 125},
                   "colorScheme": {"colorWheelDriven": {"_0": {"primaryHueDegrees": 40, "invertLightness": true,
                     "advancedSettings": {"lightnessShift": -0.5, "preservedLightness": 1}}}}})"},
  });
  ASSERT_TRUE(tweak);
  EXPECT_EQ(tweak->site, "news.example");
  EXPECT_TRUE(tweak->enabled);
  EXPECT_EQ(tweak->css, "body, body * { text-transform: uppercase !important; }\nh1 { color: red }");
  ASSERT_EQ(tweak->zaps.size(), 1u);
  EXPECT_EQ(tweak->zaps[0].selector, "#ad");
  ASSERT_TRUE(tweak->controls);
  EXPECT_EQ(tweak->controls->font_family, "Georgia");
  EXPECT_EQ(tweak->controls->font_scale, 1.25);
  EXPECT_TRUE(tweak->controls->invert);
  EXPECT_EQ(tweak->controls->brightness, 0.75);
  EXPECT_EQ(tweak->controls->contrast, 1.5);
}

TEST(CluSidebarTweaksTest, AFontRioHasNotIsCssAndJavaScriptComesSwitchedOff) {
  const std::optional<SiteTweak> tweak = TweakFromFields(
      {{"hostPattern", "a.example"}, {"isActive", "true"}, {"data", R"json({"js": "x()", "font": {"family": "Futura"}})json"}});
  ASSERT_TRUE(tweak);
  EXPECT_FALSE(tweak->enabled);
  EXPECT_EQ(tweak->js, "x()");
  EXPECT_EQ(tweak->css, "body, body * { font-family: \"Futura\", sans-serif !important; }");
  // A name that would leave its rule is not a font.
  EXPECT_FALSE(TweakFromFields({{"hostPattern", "a.example"}, {"data", R"({"font": {"family": "x\"} body {"}})"}}));
}

TEST(CluSidebarTweaksTest, NothingToChangeOrNoSiteBringsNothing) {
  EXPECT_FALSE(TweakFromFields({}));
  EXPECT_FALSE(TweakFromFields({{"hostPattern", "a.example"}, {"data", "{}"}}));
  EXPECT_FALSE(TweakFromFields({{"hostPattern", "a.example"}, {"data", R"({"css": "  \n", "js": 7, "zaps": "x"})"}}));
  EXPECT_FALSE(TweakFromFields({{"hostPattern", "a.example"}, {"data", "nope"}}));
  EXPECT_FALSE(TweakFromFields({{"hostPattern", "*"}, {"data", R"({"css": "a{}"})"}}));
  EXPECT_FALSE(TweakFromFields({{"hostPattern", "a.example/path"}, {"data", R"({"css": "a{}"})"}}));
}

TEST(CluSidebarTweaksTest, ReadsTheCacheOneTweakPerSite) {
  base::ScopedTempDir home;
  base::ScopedTempDir temp;
  ASSERT_TRUE(home.CreateUniqueTempDir());
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  EXPECT_TRUE(ReadSidebarTweaks(home.GetPath(), temp.GetPath()).empty());
  const base::FilePath cache =
      home.GetPath().Append("Library/Application Support/firestore/Arc/bcny-arc-server/main");
  ASSERT_TRUE(base::CreateDirectory(cache));
  const auto document = [](std::string site, std::string active, std::string changed, std::string css) {
    return Document({{"hostPattern", site}, {"isActive", active}, {"lastModified", changed},
                     {"data", base::StrCat({R"({"css": ")", css, R"("})"})}});
  };
  leveldb_env::Options options;
  options.create_if_missing = true;
  std::unique_ptr<leveldb::DB> db;
  ASSERT_TRUE(leveldb_env::OpenDB(options, cache.AsUTF8Unsafe(), &db).ok());
  const leveldb::WriteOptions write;
  ASSERT_TRUE(db->Put(write, Key("boosts", "1"), document("a.example", "false", "2026-12-01", "newest{}")).ok());
  ASSERT_TRUE(db->Put(write, Key("boosts", "2"), document("a.example", "true", "2026-02-01", "on{}")).ok());
  ASSERT_TRUE(db->Put(write, Key("boosts", "3"), document("a.example", "true", "2026-01-01", "older{}")).ok());
  ASSERT_TRUE(db->Put(write, Key("boosts", "4"), document("b.example", "true", "2026-03-01", "b{}")).ok());
  ASSERT_TRUE(db->Put(write, Key("boosts", "5"), "junk").ok());
  ASSERT_TRUE(db->Put(write, Key("other", "6"), document("c.example", "true", "2026-03-01", "c{}")).ok());
  // Read while the other browser has it open.
  const std::vector<SiteTweak> tweaks = ReadSidebarTweaks(home.GetPath(), temp.GetPath());
  ASSERT_EQ(tweaks.size(), 2u);
  EXPECT_EQ(tweaks[0].css, "b{}");
  EXPECT_EQ(tweaks[1].css, "on{}");
  EXPECT_TRUE(base::IsDirectoryEmpty(temp.GetPath()));
}

}  // namespace
}  // namespace clu
