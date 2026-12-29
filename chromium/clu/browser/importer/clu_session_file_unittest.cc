// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_session_file.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/numerics/byte_conversions.h"
#include "base/pickle.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// Writes a session file command by command, as components/sessions does.
class SessionWriter {
 public:
  explicit SessionWriter(int32_t version = 3) {
    Add(base::byte_span_from_cstring("SNSS"));
    Int(version);
  }

  void Ints(uint8_t id, int32_t a, int32_t b) {
    Head(id, 8);
    Int(a);
    Int(b);
  }
  void Page(int tab, int index, const std::string& url, const std::u16string& title) {
    base::Pickle pickle;
    pickle.WriteInt(tab);
    pickle.WriteInt(index);
    pickle.WriteString(url);
    pickle.WriteString16(title);
    Head(6, pickle.size());
    Add(base::as_byte_span(pickle));
  }
  std::vector<uint8_t> bytes;

 private:
  void Head(uint8_t id, size_t body) {
    Add(base::U16ToLittleEndian(static_cast<uint16_t>(body + 1)));
    bytes.push_back(id);
  }
  void Int(int32_t v) { Add(base::I32ToLittleEndian(v)); }
  void Add(base::span<const uint8_t> data) { bytes.insert(bytes.end(), data.begin(), data.end()); }
};

SessionWriter TwoTabs() {
  SessionWriter w;
  w.Ints(0, 1, 10);
  w.Ints(0, 1, 11);
  w.Ints(0, 1, 12);
  w.Ints(2, 10, 1);
  w.Ints(2, 11, 0);
  w.Page(10, 0, "https://old.example/", u"Old");
  w.Page(10, 1, "https://second.example/", u"Second");
  w.Ints(7, 10, 1);
  w.Page(11, 0, "https://first.example/", u"");
  w.Page(12, 0, "https://closed.example/", u"Closed");
  // The tab, then when it closed.
  w.Ints(16, 12, 0);
  return w;
}

TEST(CluSessionFileTest, ReadsTheSelectedPageOfEachOpenTabInOrder) {
  const OpenTabsResult r = ParseSessionFile(TwoTabs().bytes, "p");
  EXPECT_FALSE(r.unreadable);
  ASSERT_EQ(r.tabs.size(), 2u);
  EXPECT_EQ(r.tabs[0].url, "https://first.example/");
  EXPECT_EQ(r.tabs[0].title, "first.example");
  EXPECT_EQ(r.tabs[1].url, "https://second.example/");
  EXPECT_EQ(r.tabs[1].title, "Second");
  EXPECT_EQ(r.tabs[1].key, "p/tab:https://second.example/");
}

TEST(CluSessionFileTest, ACutFileGivesTheTabsBeforeTheCut) {
  std::vector<uint8_t> bytes = TwoTabs().bytes;
  for (size_t size = 0; size < bytes.size(); ++size) {
    ParseSessionFile(base::span(bytes).first(size), "p");
  }
  bytes.resize(bytes.size() - 3);
  // The command that closed the third tab is the one cut off.
  EXPECT_EQ(ParseSessionFile(bytes, "p").tabs.size(), 3u);
}

TEST(CluSessionFileTest, RefusesForeignAndEncryptedFiles) {
  EXPECT_TRUE(ParseSessionFile({}, "p").unreadable);
  EXPECT_TRUE(ParseSessionFile(base::byte_span_from_cstring("not a session"), "p").unreadable);
  EXPECT_TRUE(ParseSessionFile(SessionWriter(4).bytes, "p").unreadable);
  EXPECT_FALSE(ParseSessionFile(SessionWriter(1).bytes, "p").unreadable);
}

TEST(CluSessionFileTest, LeavesOutRepeatsAndTheBrowsersOwnPages) {
  SessionWriter w;
  w.Page(1, 0, "https://a.example/", u"A");
  w.Page(2, 0, "https://a.example/", u"A again");
  w.Page(3, 0, "chrome://newtab/", u"New Tab");
  w.Page(4, 0, "file:///etc/passwd", u"File");
  const OpenTabsResult r = ParseSessionFile(w.bytes, "p");
  EXPECT_EQ(r.tabs.size(), 1u);
  EXPECT_EQ(r.skipped, 1);
}

TEST(CluSessionFileTest, ReadsTheNewestFile) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  EXPECT_FALSE(LastSessionFile(dir.GetPath()));
  EXPECT_TRUE(ReadOpenTabs(dir.GetPath(), "p").tabs.empty());
  const base::FilePath sessions = dir.GetPath().Append("Sessions");
  ASSERT_TRUE(base::CreateDirectory(sessions));
  ASSERT_TRUE(base::WriteFile(sessions.Append("Session_13400000000000001"), "junk"));
  ASSERT_TRUE(base::WriteFile(sessions.Append("Session_13400000000000002"), TwoTabs().bytes));
  ASSERT_TRUE(base::WriteFile(sessions.Append("Tabs_13400000000000003"), "junk"));
  EXPECT_EQ(ReadOpenTabs(dir.GetPath(), "p").tabs.size(), 2u);
}

}  // namespace
}  // namespace clu
