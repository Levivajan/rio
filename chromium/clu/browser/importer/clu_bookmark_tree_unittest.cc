// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_bookmark_tree.h"

#include <string>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

TEST(CluBookmarkTreeTest, KeepsPagesUnderOneFolderAndLeavesEmptyFoldersOut) {
  const BookmarksResult r = BookmarksFromTree(
      {{.id = "bar", .folder = true, .title = "Bookmarks bar"},
       {.id = "a", .parent = 0, .url = "https://a.example/", .title = " A \n page "},
       {.id = "empty", .parent = 0, .folder = true, .title = "Empty"},
       {.id = "js", .parent = 0, .url = "javascript:alert(1)", .title = "Bad"},
       {.id = "", .url = "https://b.example/"}},
      "p");
  ASSERT_EQ(r.nodes.size(), 4u);
  EXPECT_EQ(r.nodes[0].title, kImportedBookmarksTitle);
  EXPECT_EQ(r.nodes[1].parent_key, r.nodes[0].key);
  EXPECT_EQ(r.nodes[2].key, "p/guid:a");
  EXPECT_EQ(r.nodes[2].title, "A page");
  EXPECT_EQ(r.nodes[2].parent_key, r.nodes[1].key);
  EXPECT_EQ(r.nodes[3].title, "b.example");
  EXPECT_EQ(r.nodes[3].parent_key, r.nodes[0].key);
  EXPECT_EQ(r.bookmarks, 2);
  EXPECT_EQ(r.skipped, 1);
}

TEST(CluBookmarkTreeTest, NoPageGivesNothing) {
  EXPECT_TRUE(BookmarksFromTree({{.id = "f", .folder = true, .title = "F"}}, "p").nodes.empty());
  EXPECT_TRUE(BookmarksFromTree({}, "p").nodes.empty());
}

TEST(CluBookmarkTreeTest, FoldersPastLevelEightFlattenIntoTheirParent) {
  std::vector<RawBookmark> raw;
  for (int i = 0; i < 5000; ++i) {
    raw.push_back({.id = "f" + base::NumberToString(i), .parent = i - 1, .folder = true, .title = "F"});
  }
  raw.push_back({.id = "deep", .parent = 4999, .url = "https://deep.example/"});
  const BookmarksResult r = BookmarksFromTree(raw, "p");
  // The top folder is level 1, so seven of these fit below it.
  ASSERT_EQ(r.nodes.size(), static_cast<size_t>(kMaxImportFolderDepth) + 1);
  EXPECT_EQ(r.nodes.back().url, "https://deep.example/");
  EXPECT_EQ(r.nodes.back().parent_key, "p/guid:f6");
}

TEST(CluBookmarkTreeTest, AParentThatIsNoEarlierFolderIsARoot) {
  const BookmarksResult r = BookmarksFromTree(
      {{.id = "a", .parent = 7, .url = "https://a.example/"}, {.id = "b", .parent = 0, .url = "https://b.example/"}},
      "p");
  ASSERT_EQ(r.nodes.size(), 3u);
  EXPECT_EQ(r.nodes[1].parent_key, r.nodes[0].key);
  EXPECT_EQ(r.nodes[2].parent_key, r.nodes[0].key);
}

}  // namespace
}  // namespace clu
