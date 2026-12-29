// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_browser_export.h"

#include <map>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/stringprintf.h"
#include "sql/database.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/zip.h"

namespace clu {
namespace {

// 2026-11-07T12:00:00Z.
constexpr int64_t kNow = 1'794'052'800'000;

constexpr char kHtml[] = R"html(<!DOCTYPE NETSCAPE-Bookmark-file-1>
<!-- a comment with <A HREF="https://no.example/">no</A> -->
<TITLE>Bookmarks</TITLE><H1>Bookmarks</H1>
<DL><p>
  <DT><H3 ADD_DATE="1" PERSONAL_TOOLBAR_FOLDER="true">Bar &amp; more</H3>
  <DL><p>
    <DT><A HREF="https://a.example/?x=1&amp;y=2" ADD_DATE="1" ICON="data:image/png;base64,a>b">A &lt;b&gt;</A>
    <DT><H3>Inner</H3>
    <DL><p><DT><a href='https://b.example/'>B</a></DL><p>
  </DL><p>
  <DT><A HREF="javascript:alert(1)">Bookmarklet</A>
  <DT><A HREF="https://c.example/">C</A>
</DL>)html";

class CluBrowserExportTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(dir_.CreateUniqueTempDir()); }

  void WriteExport(const base::FilePath& folder) {
    ASSERT_TRUE(base::CreateDirectory(folder));
    ASSERT_TRUE(base::WriteFile(folder.Append("Bookmarks.html"), kHtml));
    ASSERT_TRUE(base::WriteFile(
        folder.Append("History.json"),
        base::StringPrintf(R"({"metadata":{},"history":[{"url":"https://a.example/","title":"A","visit_count":2,)"
                           R"("time_usec":%lld},{"url":"https://old.example/","time_usec":1000000}]})",
                           static_cast<long long>(kNow - 5) * 1000)));
    ASSERT_TRUE(base::WriteFile(folder.Append("Passwords.csv"),
                                "Title,URL,Username,Password,Notes,OTPAuth\n"
                                "A,https://a.example/login?next=1,ada,\"p,\"\"w\n1\",,\n"
                                "B,not a url,ada,pw,,\n"));
  }

  base::ScopedTempDir dir_;
};

TEST_F(CluBrowserExportTest, ReadsABookmarksFile) {
  const std::vector<RawBookmark> r = ParseBookmarksHtml(kHtml);
  ASSERT_EQ(r.size(), 6u);
  EXPECT_EQ(r[0].title, "Bar & more");
  EXPECT_TRUE(r[0].folder);
  EXPECT_EQ(r[1].url, "https://a.example/?x=1&y=2");
  EXPECT_EQ(r[1].title, "A <b>");
  EXPECT_EQ(r[1].parent, 0);
  EXPECT_EQ(r[2].title, "Inner");
  EXPECT_EQ(r[3].url, "https://b.example/");
  EXPECT_EQ(r[3].parent, 2);
  EXPECT_EQ(r[5].url, "https://c.example/");
  EXPECT_EQ(r[5].parent, -1);
}

TEST_F(CluBrowserExportTest, ACutBookmarksFileGivesWhatItHolds) {
  const std::string_view html(kHtml);
  for (size_t size = 0; size <= html.size(); ++size) {
    ParseBookmarksHtml(html.substr(0, size));
  }
  EXPECT_TRUE(ParseBookmarksHtml("<a href>x</a><a href=>y</a></dl></dl><dl><h3>").size() <= 1);
}

TEST_F(CluBrowserExportTest, ReadsAFolderAndAZipTheSame) {
  const base::FilePath folder = dir_.GetPath().Append("Export");
  WriteExport(folder);
  const base::FilePath zip = dir_.GetPath().Append("Export.zip");
  ASSERT_TRUE(zip::Zip(folder, zip, /*include_hidden_files=*/false));
  for (const base::FilePath& picked : {folder, zip}) {
    const BrowserExport r = ReadBrowserExport(picked, "file", kNow);
    ASSERT_FALSE(r.error) << picked;
    EXPECT_EQ(r.bookmarks.bookmarks, 3);
    EXPECT_EQ(r.bookmarks.skipped, 1);
    ASSERT_EQ(r.history.rows.size(), 1u);
    EXPECT_EQ(r.history.rows[0].last_visit_at, kNow - 5);
    EXPECT_EQ(r.history.rows[0].visit_count, 2);
    ASSERT_EQ(r.logins.size(), 1u);
    EXPECT_EQ(r.logins[0].origin_url, "https://a.example/login");
    EXPECT_EQ(r.logins[0].signon_realm, "https://a.example/");
    EXPECT_EQ(r.logins[0].username, "ada");
    EXPECT_EQ(r.logins[0].password, "p,\"w\n1");
    EXPECT_EQ(r.bad_logins, 1);
  }
}

// The file names no ids: another import, even of a file with more in it, must find what the first one brought.
TEST_F(CluBrowserExportTest, ABookmarkKeepsItsKeyAcrossFiles) {
  const auto keys = [&](const char* name, const std::string& html) {
    const base::FilePath file = dir_.GetPath().Append(name);
    EXPECT_TRUE(base::WriteFile(file, html));
    std::map<std::string, std::string> out;
    const BrowserExport read = ReadBrowserExport(file, "file", kNow);
    for (const ImportNode& node : read.bookmarks.nodes) {
      EXPECT_TRUE(out.emplace(node.key, node.url + node.title).second);
    }
    return out;
  };
  const std::string twice = "<DT><A HREF=\"https://a.example/\">A</A><DT><A HREF=\"https://a.example/\">A</A>";
  const auto first = keys("one.html", "<DL><DT><H3>Work</H3><DL>" + twice + "</DL></DL>");
  const auto second = keys("two.html", "<DL><DT><A HREF=\"https://new.example/\">New</A><DT><H3>Work</H3><DL>" + twice +
                                           "</DL></DL>");
  EXPECT_EQ(first.size(), 4u);
  EXPECT_EQ(second.size(), 5u);
  for (const auto& [key, what] : first) {
    EXPECT_TRUE(second.contains(key)) << what;
  }
}

TEST_F(CluBrowserExportTest, SaysWhenThereIsNothingToImport) {
  EXPECT_EQ(ReadBrowserExport(dir_.GetPath().Append("missing.zip"), "file", kNow).error, kExportUnreadable);
  EXPECT_EQ(ReadBrowserExport(dir_.GetPath(), "file", kNow).error, kExportUnsupported);
  const base::FilePath text = dir_.GetPath().Append("notes.txt");
  ASSERT_TRUE(base::WriteFile(text, "x"));
  EXPECT_EQ(ReadBrowserExport(text, "file", kNow).error, kExportUnsupported);
  const base::FilePath zip = dir_.GetPath().Append("bad.zip");
  ASSERT_TRUE(base::WriteFile(zip, "not a zip"));
  EXPECT_EQ(ReadBrowserExport(zip, "file", kNow).error, kExportUnreadable);
}

TEST_F(CluBrowserExportTest, ReadsABookmarksPlist) {
  constexpr char kPlist[] = R"(<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>
<key>Children</key><array>
 <dict><key>WebBookmarkType</key><string>WebBookmarkTypeProxy</string></dict>
 <dict><key>WebBookmarkType</key><string>WebBookmarkTypeList</string><key>Title</key><string>BookmarksBar</string>
  <key>WebBookmarkUUID</key><string>bar</string><key>Children</key><array>
   <dict><key>WebBookmarkType</key><string>WebBookmarkTypeLeaf</string><key>URLString</key>
    <string>https://a.example/</string><key>URIDictionary</key><dict><key>title</key><string>A</string></dict></dict>
  </array></dict>
</array></dict></plist>)";
  const std::optional<std::vector<RawBookmark>> r = ParseBookmarksPlist(base::byte_span_from_cstring(kPlist));
  ASSERT_TRUE(r);
  ASSERT_EQ(r->size(), 2u);
  EXPECT_EQ((*r)[0].title, "Bookmarks bar");
  EXPECT_EQ((*r)[1].title, "A");
  EXPECT_EQ((*r)[1].parent, 0);
  EXPECT_FALSE(ParseBookmarksPlist(base::byte_span_from_cstring("junk")));
  EXPECT_FALSE(ParseBookmarksPlist({}));
}

TEST_F(CluBrowserExportTest, ReadsTheSystemBrowsersHistory) {
  const base::FilePath folder = SystemBrowserDir(dir_.GetPath());
  EXPECT_EQ(CheckSystemBrowser(dir_.GetPath()), SystemBrowserAccess::kNone);
  ASSERT_TRUE(base::CreateDirectory(folder));
  ASSERT_TRUE(base::WriteFile(folder.Append("Bookmarks.plist"), "junk"));
  EXPECT_EQ(CheckSystemBrowser(dir_.GetPath()), SystemBrowserAccess::kReadable);
  EXPECT_TRUE(ReadSystemBrowserBookmarks(folder, "p").error);
  {
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(folder.Append("History.db")));
    ASSERT_TRUE(db.ExecuteScriptForTesting(
        "CREATE TABLE history_items(id INTEGER PRIMARY KEY, url TEXT, visit_count INTEGER);"
        "CREATE TABLE history_visits(id INTEGER PRIMARY KEY, history_item INTEGER, visit_time REAL, title TEXT);"
        "INSERT INTO history_items VALUES(1,'https://a.example/',4);"));
    // An hour before kNow, in seconds since 2001.
    ASSERT_TRUE(db.ExecuteScriptForTesting(
        base::StringPrintf("INSERT INTO history_visits VALUES(1,1,%lld,'A')",
                           static_cast<long long>(kNow / 1000 - 978307200 - 3600))));
  }
  const HistoryReadResult r = ReadSystemBrowserHistory(folder, kNow, dir_.GetPath().Append("tmp"));
  ASSERT_FALSE(r.error);
  ASSERT_EQ(r.rows.size(), 1u);
  EXPECT_EQ(r.rows[0].last_visit_at, kNow - 3600 * 1000);
  EXPECT_EQ(r.rows[0].visit_count, 4);
}

}  // namespace
}  // namespace clu
