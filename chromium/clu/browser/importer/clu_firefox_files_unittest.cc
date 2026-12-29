// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_firefox_files.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/stringprintf.h"
#include "sql/database.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// 2026-11-07T12:00:00Z.
constexpr int64_t kNow = 1'794'052'800'000;

// `text` as one LZ4 block of literals.
std::vector<uint8_t> MozLz4(std::string_view text) {
  std::vector<uint8_t> out = {'m', 'o', 'z', 'L', 'z', '4', '0', 0};
  const auto size = base::U32ToLittleEndian(static_cast<uint32_t>(text.size()));
  out.insert(out.end(), size.begin(), size.end());
  if (text.size() < 15) {
    out.push_back(static_cast<uint8_t>(text.size() << 4));
  } else {
    out.push_back(0xF0);
    size_t left = text.size() - 15;
    for (; left >= 255; left -= 255) {
      out.push_back(255);
    }
    out.push_back(static_cast<uint8_t>(left));
  }
  out.insert(out.end(), text.begin(), text.end());
  return out;
}

class CluFirefoxFilesTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(profile_.CreateUniqueTempDir());
    ASSERT_TRUE(temp_.CreateUniqueTempDir());
  }

  bool Build(const char* name, const std::vector<std::string>& statements) {
    sql::Database db(sql::test::kTestTag);
    if (!db.Open(profile_.GetPath().Append(name))) {
      return false;
    }
    for (const std::string& statement : statements) {
      if (!db.ExecuteScriptForTesting(statement)) {
        return false;
      }
    }
    return true;
  }

  bool BuildPlaces() {
    const int64_t recent = (kNow - 1000) * 1000;
    const int64_t old = (kNow - int64_t{100} * 24 * 60 * 60 * 1000) * 1000;
    return Build(
        "places.sqlite",
        {"CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url TEXT, title TEXT, visit_count INTEGER, hidden INTEGER, "
         "typed INTEGER, last_visit_date INTEGER)",
         "CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER, parent INTEGER, position "
         "INTEGER, title TEXT, guid TEXT)",
         base::StringPrintf("INSERT INTO moz_places VALUES(1,'https://a.example/','A',3,0,1,%lld)",
                            static_cast<long long>(recent)),
         base::StringPrintf("INSERT INTO moz_places VALUES(2,'https://old.example/','Old',1,0,0,%lld)",
                            static_cast<long long>(old)),
         base::StringPrintf("INSERT INTO moz_places VALUES(3,'https://hidden.example/','H',1,1,0,%lld)",
                            static_cast<long long>(recent)),
         "INSERT INTO moz_bookmarks VALUES(1,2,NULL,0,0,'','root________'),(2,2,NULL,1,0,'menu','menu________'),"
         "(3,2,NULL,1,1,'toolbar','toolbar_____'),(4,2,NULL,3,1,'Work','work'),(5,1,1,4,0,NULL,'page'),"
         "(6,1,2,3,0,'Old one','old')"});
  }

  base::ScopedTempDir profile_;
  base::ScopedTempDir temp_;
};

TEST_F(CluFirefoxFilesTest, ReadsBookmarksInOrder) {
  ASSERT_TRUE(BuildPlaces());
  const BookmarksResult r = ReadFirefoxBookmarks(profile_.GetPath(), "p", temp_.GetPath());
  ASSERT_FALSE(r.error);
  std::vector<std::string> titles;
  for (const ImportNode& node : r.nodes) {
    titles.push_back(node.title);
  }
  // A bookmark with no title of its own takes its page's.
  EXPECT_EQ(titles, (std::vector<std::string>{"Imported bookmarks", "Bookmarks bar", "Old one", "Work", "A"}));
  EXPECT_TRUE(base::IsDirectoryEmpty(temp_.GetPath()));
}

TEST_F(CluFirefoxFilesTest, ReadsRecentVisibleHistory) {
  ASSERT_TRUE(BuildPlaces());
  const HistoryReadResult r = ReadFirefoxHistory(profile_.GetPath(), kNow, temp_.GetPath());
  ASSERT_FALSE(r.error);
  EXPECT_EQ(r.rows, (std::vector<ImportedVisit>{
                        {.url = "https://a.example/", .title = "A", .visit_count = 3, .typed_count = 1,
                         .last_visit_at = kNow - 1000}}));
}

TEST_F(CluFirefoxFilesTest, ADamagedOrMissingDatabaseIsAnError) {
  EXPECT_TRUE(ReadFirefoxBookmarks(profile_.GetPath(), "p", temp_.GetPath()).error);
  ASSERT_TRUE(base::WriteFile(profile_.GetPath().Append("places.sqlite"), "not a database"));
  EXPECT_TRUE(ReadFirefoxBookmarks(profile_.GetPath(), "p", temp_.GetPath()).error);
  EXPECT_TRUE(ReadFirefoxHistory(profile_.GetPath(), kNow, temp_.GetPath()).error);
}

TEST_F(CluFirefoxFilesTest, ReadsCookiesWithEitherExpiryUnitAndTheirContainer) {
  const long long later = kNow / 1000 + 1000;
  ASSERT_TRUE(Build(
      "cookies.sqlite",
      {"CREATE TABLE moz_cookies(id INTEGER PRIMARY KEY, originAttributes TEXT NOT NULL DEFAULT '', name TEXT, value "
       "TEXT, host TEXT, path TEXT, expiry INTEGER, lastAccessed INTEGER, creationTime INTEGER, isSecure INTEGER, "
       "isHttpOnly INTEGER, sameSite INTEGER)",
       base::StringPrintf("INSERT INTO moz_cookies VALUES(1,'','seconds','v','.a.example','/',%lld,1,1,1,1,1)", later),
       base::StringPrintf("INSERT INTO moz_cookies VALUES(2,'','ms','v','a.example','/',%lld,1,1,0,0,0)", later * 1000),
       base::StringPrintf("INSERT INTO moz_cookies VALUES(3,'^userContextId=1','box','v','a.example','/',%lld,1,1,1,1,1)",
                          later),
       "INSERT INTO moz_cookies VALUES(4,'','gone','v','a.example','/',1000,1,1,1,1,1)",
       base::StringPrintf("INSERT INTO moz_cookies VALUES(5,'^partitionKey=%%28https%%2Cb.example%%29','part','v',"
                          "'a.example','/',%lld,1,1,1,1,1)", later),
       base::StringPrintf("INSERT INTO moz_cookies VALUES(6,'^userContextId=2&partitionKey=x','both','v','a.example','/',"
                          "%lld,1,1,1,1,1)", later),
       base::StringPrintf("INSERT INTO moz_cookies VALUES(7,'','last','v','a.example','/',%lld,1,1,1,1,1)", later)}));
  SidebarSecretsSkips skips;
  const std::vector<SidebarCookie> r = ReadFirefoxCookies(profile_.GetPath(), kNow, temp_.GetPath(), &skips);
  // The plain jar first, then the containers; a partitioned cookie stays behind.
  ASSERT_EQ(r.size(), 4u);
  EXPECT_EQ(r[2].name, "last");
  EXPECT_EQ(r[2].source_container, 0);
  EXPECT_EQ(r[3].name, "box");
  EXPECT_EQ(r[3].source_container, 1);
  EXPECT_EQ(r[0].name, "seconds");
  EXPECT_TRUE(r[0].secure);
  EXPECT_EQ(r[0].samesite, 1);
  EXPECT_EQ(r[0].expires_utc, r[1].expires_utc);
  EXPECT_EQ(r[1].samesite, -1);
}

TEST_F(CluFirefoxFilesTest, ReadsTheProfileListWithTheBrowsersOwnDefaultFirst) {
  const base::FilePath data("/data");
  const std::vector<FirefoxProfile> r = ParseFirefoxProfiles(
      "[Install0123]\nDefault=Profiles/b.release\n\n[Profile1]\nName=Old\nIsRelative=1\nPath=Profiles/a.old\nDefault=1\n"
      "[Profile0]\r\nName=Main\r\nIsRelative=1\r\nPath=Profiles/b.release\r\n"
      "[Profile2]\nName=Escape\nIsRelative=1\nPath=../../etc\n[Profile3]\nName=\nIsRelative=0\nPath=/elsewhere/c\n",
      data);
  ASSERT_EQ(r.size(), 3u);
  EXPECT_EQ(r[0].dir, "b.release");
  EXPECT_EQ(r[0].name, "Main");
  EXPECT_EQ(r[0].path, data.Append("Profiles/b.release"));
  EXPECT_EQ(r[1].dir, "a.old");
  EXPECT_EQ(r[2].name, "c");
}

TEST_F(CluFirefoxFilesTest, ReadsOpenTabsFromTheSessionStore) {
  const std::vector<uint8_t> file = MozLz4(
      R"({"windows":[{"tabs":[{"entries":[{"url":"https://a.example/","title":"A"},{"url":"https://b.example/"}],)"
      R"("index":1},{"entries":[{"url":"about:newtab"}]},{"entries":[]},{"entries":[{"url":"https://c.example/",)"
      R"("title":"C"}],"index":99}]}]})");
  ASSERT_TRUE(base::CreateDirectory(profile_.GetPath().Append("sessionstore-backups")));
  ASSERT_TRUE(base::WriteFile(profile_.GetPath().Append("sessionstore-backups/recovery.jsonlz4"), file));
  const OpenTabsResult r = ReadFirefoxTabs(profile_.GetPath(), "p");
  EXPECT_FALSE(r.unreadable);
  ASSERT_EQ(r.tabs.size(), 2u);
  EXPECT_EQ(r.tabs[0].url, "https://a.example/");
  EXPECT_EQ(r.tabs[1].url, "https://c.example/");
}

TEST_F(CluFirefoxFilesTest, ATabOfAContainerIsAnotherTab) {
  const OpenTabsResult r = ParseFirefoxSession(
      MozLz4(R"({"windows":[{"tabs":[{"entries":[{"url":"https://a.example/"}]},{"userContextId":2,"entries":[{"url":)"
             R"("https://a.example/"}]},{"userContextId":2,"entries":[{"url":"https://a.example/"}]}]}]})"),
      "p");
  ASSERT_EQ(r.tabs.size(), 2u);
  EXPECT_EQ(r.tabs[0].source_container, 0);
  EXPECT_EQ(r.tabs[1].source_container, 2);
  EXPECT_NE(r.tabs[0].key, r.tabs[1].key);
}

TEST_F(CluFirefoxFilesTest, DecodesMatchesAndRefusesDamage) {
  // "ab", then a match of 8 from 2 back, then the literal "c".
  const std::vector<uint8_t> good = {'m', 'o', 'z', 'L', 'z', '4', '0', 0, 11, 0, 0, 0, 0x24, 'a', 'b', 2, 0, 0x10, 'c'};
  EXPECT_EQ(DecodeMozLz4(good), "ababababab" "c");
  for (size_t size = 0; size < good.size(); ++size) {
    EXPECT_FALSE(DecodeMozLz4(base::span(good).first(size))) << size;
  }
  std::vector<uint8_t> bad = good;
  bad[15] = 9;  // Reaches before the start.
  EXPECT_FALSE(DecodeMozLz4(bad));
  bad = good;
  bad[11] = 0xFF;  // Claims about 4 GB.
  EXPECT_FALSE(DecodeMozLz4(bad));
  EXPECT_TRUE(ParseFirefoxSession(MozLz4("[]"), "p").unreadable);
}

}  // namespace
}  // namespace clu
