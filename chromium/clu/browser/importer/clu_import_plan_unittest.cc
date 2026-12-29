// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_plan.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_import_detect.h"
#include "clu/browser/importer/clu_import_test_util.h"
#include "clu/browser/importer/clu_sidebar_file.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "testing/gtest/include/gtest/gtest.h"

// Imported trees to rows: positions and parents, a re-import that adds nothing, a deleted row that comes back, folders
// that would sit too deep, favorites with duplicates and the 12-favorite cap, and the same Chrome profile folder in two
// channels.
namespace clu {
namespace {

constexpr int64_t kNow = 1'800'000'000'000;
constexpr char kSpace[] = "11111111-1111-4111-8111-111111111111";
constexpr char kOtherSpace[] = "22222222-2222-4222-8222-222222222222";

ImportNode Folder(const std::string& key, const std::string& parent, const std::string& title) {
  ImportNode n;
  n.key = key;
  n.parent_key = parent;
  n.folder = true;
  n.title = title;
  return n;
}

ImportNode Tab(const std::string& key, const std::string& parent, const std::string& url) {
  ImportNode n;
  n.key = key;
  n.parent_key = parent;
  n.url = url;
  n.title = key;
  return n;
}

class CluImportPlanTest : public testing::Test {
 protected:
  void SetUp() override { tree_.SetSpaces({kSpace, kOtherSpace}); }

  NewIdCallback Ids() {
    return base::BindRepeating(
        [](int* next) { return "id-" + base::NumberToString((*next)++); }, &next_);
  }

  // Applies rows to the tree and returns the import map they make.
  std::map<std::string, std::string> Apply(ImportRows rows) {
    std::map<std::string, std::string> map(rows.mapped.begin(), rows.mapped.end());
    tree_.AddNodes(std::move(rows.rows));
    return map;
  }

  CluTabTree tree_;
  int next_ = 0;
};

TEST_F(CluImportPlanTest, RowsKeepTheTreeAndOrderAndAReimportAddsNothing) {
  const std::vector<ImportNode> nodes = {
      Folder("root", "", "Imported from Google Chrome"), Folder("bar", "root", "Bookmarks bar"),
      Tab("a", "bar", "https://a.example/"), Tab("b", "bar", "https://b.example/"),
      Tab("c", "root", "https://c.example/")};
  ImportRows rows = PlanPinnedRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  EXPECT_EQ(rows.tabs, 3);
  ASSERT_EQ(rows.rows.size(), 5u);
  EXPECT_EQ(rows.rows[0].title_override, "Imported from Google Chrome");
  EXPECT_TRUE(rows.rows[0].is_folder());
  EXPECT_EQ(rows.rows[2].pinned_url, "https://a.example/");
  EXPECT_EQ(rows.rows[2].section, Section::kPinned);
  const std::map<std::string, std::string> map = Apply(std::move(rows));
  ASSERT_EQ(tree_.Pinned(kSpace).size(), 1u);
  const std::string root = tree_.Pinned(kSpace)[0];
  ASSERT_EQ(tree_.Children(root).size(), 2u);
  EXPECT_EQ(tree_.Get(tree_.Children(root)[1])->url, "https://c.example/");
  const std::string bar = tree_.Children(root)[0];
  ASSERT_EQ(tree_.Children(bar).size(), 2u);
  EXPECT_EQ(tree_.Get(tree_.Children(bar)[0])->url, "https://a.example/");
  EXPECT_EQ(tree_.Get(tree_.Children(bar)[1])->url, "https://b.example/");

  // Again with the map: nothing new.
  const ImportRows again = PlanPinnedRows(nodes, kSpace, map, tree_, Ids(), kNow);
  EXPECT_TRUE(again.rows.empty());
  EXPECT_EQ(again.tabs, 0);

  // A deleted bookmark comes back into the folder it had; a new one lands after the rows already there.
  ASSERT_TRUE(tree_.RemoveTab(tree_.Children(bar)[0]));
  std::vector<ImportNode> more = nodes;
  more.push_back(Tab("d", "bar", "https://d.example/"));
  ImportRows back = PlanPinnedRows(more, kSpace, map, tree_, Ids(), kNow);
  EXPECT_EQ(back.tabs, 2);
  Apply(std::move(back));
  std::vector<std::string> urls;
  for (const std::string& id : tree_.Children(bar)) {
    urls.push_back(tree_.Get(id)->url);
  }
  EXPECT_EQ(urls, (std::vector<std::string>{"https://b.example/", "https://a.example/",
                                            "https://d.example/"}));
}

TEST_F(CluImportPlanTest, FoldersPastDepthEightFlattenIntoTheirParent) {
  std::vector<ImportNode> nodes;
  std::string parent;
  for (int i = 1; i <= 10; ++i) {
    const std::string key = "f" + base::NumberToString(i);
    nodes.push_back(Folder(key, parent, key));
    nodes.push_back(Tab("t" + base::NumberToString(i), key, "https://x.example/" + key));
    parent = key;
  }
  ImportRows rows = PlanPinnedRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  EXPECT_EQ(rows.tabs, 10);
  Apply(std::move(rows));
  std::string folder = tree_.Pinned(kSpace)[0];
  int depth = 1;
  while (true) {
    std::string next;
    for (const std::string& id : tree_.Children(folder)) {
      if (tree_.Get(id)->is_folder()) {
        next = id;
      }
    }
    if (next.empty()) {
      break;
    }
    folder = next;
    ++depth;
  }
  EXPECT_EQ(depth, kMaxFolderDepth);
  EXPECT_EQ(tree_.Depth(folder), kMaxFolderDepth);
  // Tabs 8, 9 and 10 sit in the level-8 folder.
  EXPECT_EQ(tree_.Children(folder).size(), 3u);
}

TEST_F(CluImportPlanTest, FavoritesSkipDuplicatesAndStopAtTheCap) {
  std::vector<ImportNode> nodes = {Tab("a", "", "https://a.example/"),
                                   Tab("a2", "", "https://a.example/"),
                                   Folder("f", "", "ignored")};
  for (int i = 0; i < kMaxFavorites + 2; ++i) {
    nodes.push_back(Tab("n" + base::NumberToString(i), "",
                        "https://n.example/" + base::NumberToString(i)));
  }
  ImportRows rows = PlanFavoriteRows(nodes, {}, tree_, Ids(), kNow);
  EXPECT_EQ(rows.tabs, kMaxFavorites);
  EXPECT_EQ(rows.duplicates, 1);
  EXPECT_EQ(rows.over_cap, 3);
  EXPECT_TRUE(std::all_of(rows.rows.begin(), rows.rows.end(), [](const TabNode& n) {
    return n.section == Section::kFavorite && n.space_id.empty() && n.is_tab();
  }));
  const std::map<std::string, std::string> map = Apply(std::move(rows));
  EXPECT_EQ(tree_.Favorites().size(), static_cast<size_t>(kMaxFavorites));
  // Again: everything mapped or full.
  const ImportRows again = PlanFavoriteRows(nodes, map, tree_, Ids(), kNow);
  EXPECT_EQ(again.tabs, 0);
}

TEST_F(CluImportPlanTest, ATabKeepsItsContainerAndAPageInTwoIsTwoFavorites) {
  std::vector<ImportNode> nodes = {Tab("a", "", "https://mail.example/"), Tab("b", "", "https://mail.example/"),
                                   Tab("c", "", "https://mail.example/")};
  nodes[1].container_id = nodes[2].container_id = "work";
  ImportRows favorites = PlanFavoriteRows(nodes, {}, tree_, Ids(), kNow);
  EXPECT_EQ(favorites.duplicates, 1);
  ASSERT_EQ(favorites.rows.size(), 2u);
  EXPECT_EQ(favorites.rows[0].container_id, "");
  EXPECT_EQ(favorites.rows[1].container_id, "work");
  Apply(std::move(favorites));
  // The ones the profile has count with their container too.
  EXPECT_EQ(PlanFavoriteRows(nodes, {}, tree_, Ids(), kNow).duplicates, 3);
  const ImportRows today = PlanTodayRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  ASSERT_EQ(today.rows.size(), 3u);
  EXPECT_EQ(today.rows[2].container_id, "work");
}

TEST_F(CluImportPlanTest, TodayTabsLandAfterTheSpacesTodayRowsAndOnlyOnce) {
  NewTab open;
  open.url = "https://open.example/";
  ASSERT_TRUE(tree_.InsertTab(open, DropTarget::Today(kSpace, 0), kNow).has_value());
  const std::vector<ImportNode> nodes = {Tab("t1", "", "https://t1.example/"),
                                         Folder("f", "", "ignored"),
                                         Tab("t2", "", "https://t2.example/")};
  ImportRows rows = PlanTodayRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  EXPECT_EQ(rows.tabs, 2);
  EXPECT_TRUE(std::all_of(rows.rows.begin(), rows.rows.end(), [](const TabNode& n) {
    return n.section == Section::kToday && n.space_id == kSpace && n.is_tab() &&
           !n.pinned_url.has_value();
  }));
  std::map<std::string, std::string> map = Apply(std::move(rows));
  ASSERT_EQ(tree_.Today(kSpace).size(), 3u);
  EXPECT_EQ(tree_.Get(tree_.Today(kSpace)[1])->url, "https://t1.example/");
  EXPECT_EQ(tree_.Get(tree_.Today(kSpace)[2])->url, "https://t2.example/");
  // Again: nothing new. A row the user since closed comes back.
  EXPECT_EQ(PlanTodayRows(nodes, kSpace, map, tree_, Ids(), kNow).tabs, 0);
  ASSERT_TRUE(tree_.RemoveTab(map.at("t1")));
  const ImportRows back = PlanTodayRows(nodes, kSpace, map, tree_, Ids(), kNow);
  ASSERT_EQ(back.tabs, 1);
  EXPECT_EQ(back.rows[0].url, "https://t1.example/");
}

// The bookmarks file lands as one collapsed folder (its folders collapsed too), and a bookmark of a page the
// profile already has a row for adds no second row. A second run adds nothing.
TEST_F(CluImportPlanTest, BookmarksLandCollapsedWithoutRowsTheProfileHas) {
  Apply(PlanPinnedRows({Tab("pinned", "", "https://a.example/")}, kSpace, {}, tree_, Ids(), kNow));
  const std::vector<ImportNode> nodes = {
      Folder("root", "", "Imported bookmarks"), Folder("bar", "root", "Bookmarks bar"),
      Tab("a", "bar", "https://a.example/"), Tab("b", "bar", "https://b.example/"),
      Folder("other", "root", "Other bookmarks"), Tab("c", "other", "https://c.example/")};
  ImportRows rows = PlanBookmarkRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  EXPECT_EQ(rows.tabs, 2);
  EXPECT_EQ(rows.duplicates, 1);
  ASSERT_EQ(rows.rows.size(), 5u);
  for (const TabNode& row : rows.rows) {
    EXPECT_EQ(row.section, Section::kPinned);
    EXPECT_EQ(row.space_id, kSpace);
    EXPECT_EQ(row.collapsed, row.is_folder()) << row.id;
  }
  const std::map<std::string, std::string> map = Apply(std::move(rows));
  // The space's pinned root gains the one folder beside its own row.
  ASSERT_EQ(tree_.Pinned(kSpace).size(), 2u);
  EXPECT_EQ(std::ranges::count_if(tree_.Pinned(kSpace),
                                  [&](const std::string& id) {
                                    const TabNode* row = tree_.Get(id);
                                    return row && row->is_folder() &&
                                           row->title_override == "Imported bookmarks";
                                  }),
            1);
  const ImportRows again = PlanBookmarkRows(nodes, kSpace, map, tree_, Ids(), kNow);
  EXPECT_EQ(again.tabs, 0);
  EXPECT_TRUE(again.rows.empty());
}

TEST_F(CluImportPlanTest, BookmarksOfTodayRowsAndMovedPinnedPagesStillLand) {
  Apply(PlanTodayRows({Tab("today", "", "https://today.example/")}, kSpace, {}, tree_, Ids(), kNow));
  ImportRows pinned = PlanPinnedRows({Tab("pinned", "", "https://home.example/")}, kSpace, {}, tree_, Ids(), kNow);
  ASSERT_EQ(pinned.rows.size(), 1u);
  pinned.rows[0].url = "https://moved.example/";
  Apply(std::move(pinned));
  Apply(PlanFavoriteRows({Tab("fav", "", "https://fav.example/")}, {}, tree_, Ids(), kNow));
  const std::vector<ImportNode> nodes = {
      Folder("root", "", "Imported bookmarks"), Tab("t", "root", "https://today.example/"),
      Tab("m", "root", "https://moved.example/"), Tab("h", "root", "https://home.example/"),
      Tab("f", "root", "https://fav.example/")};
  const ImportRows rows = PlanBookmarkRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  // The Today row and the pinned row's current page don't stay, so their bookmarks land; the kept URLs don't.
  EXPECT_EQ(rows.tabs, 2);
  EXPECT_EQ(rows.duplicates, 2);
  std::vector<std::string> urls;
  for (const TabNode& row : rows.rows) {
    if (row.is_tab()) {
      urls.push_back(row.url);
    }
  }
  EXPECT_EQ(urls, (std::vector<std::string>{"https://today.example/", "https://moved.example/"}));
}

TEST_F(CluImportPlanTest, BookmarkFoldersWithNoTabLeftAreDropped) {
  Apply(PlanPinnedRows({Tab("pinned", "", "https://a.example/")}, kSpace, {}, tree_, Ids(), kNow));
  // Every bookmark mirrors the pinned row: nothing lands, not even the root.
  const std::vector<ImportNode> mirror = {
      Folder("root", "", "Imported bookmarks"), Folder("bar", "root", "Bookmarks bar"),
      Folder("deep", "bar", "Deep"), Tab("a", "deep", "https://a.example/"),
      Folder("other", "root", "Other bookmarks")};
  ImportRows none = PlanBookmarkRows(mirror, kSpace, {}, tree_, Ids(), kNow);
  EXPECT_EQ(none.tabs, 0);
  EXPECT_EQ(none.duplicates, 1);
  EXPECT_TRUE(none.rows.empty());

  // One surviving tab keeps its folder chain; the empty sibling folders go.
  const std::vector<ImportNode> nodes = {
      Folder("root", "", "Imported bookmarks"), Folder("bar", "root", "Bookmarks bar"),
      Folder("deep", "bar", "Deep"), Tab("a", "deep", "https://a.example/"),
      Folder("other", "root", "Other bookmarks"), Tab("b", "other", "https://b.example/"),
      Folder("empty", "other", "Empty")};
  ImportRows rows = PlanBookmarkRows(nodes, kSpace, {}, tree_, Ids(), kNow);
  EXPECT_EQ(rows.tabs, 1);
  std::vector<std::string> folders;
  for (const TabNode& row : rows.rows) {
    if (row.is_folder()) {
      folders.push_back(row.title_override.value_or(""));
    }
  }
  EXPECT_EQ(folders, (std::vector<std::string>{"Imported bookmarks", "Other bookmarks"}));
  std::map<std::string, std::string> map = Apply(std::move(rows));

  // A folder an earlier run made stays even when nothing new lands in it.
  const ImportRows again = PlanBookmarkRows(nodes, kSpace, map, tree_, Ids(), kNow);
  EXPECT_EQ(again.tabs, 0);
  EXPECT_TRUE(again.rows.empty());
  const std::vector<ImportNode> more = {
      Folder("root", "", "Imported bookmarks"), Folder("other", "root", "Other bookmarks"),
      Folder("new", "other", "New"), Tab("c", "new", "https://c.example/")};
  const ImportRows added = PlanBookmarkRows(more, kSpace, map, tree_, Ids(), kNow);
  EXPECT_EQ(added.tabs, 1);
  ASSERT_EQ(added.rows.size(), 2u);
  EXPECT_EQ(added.rows[0].title_override, "New");
  EXPECT_EQ(added.rows[0].parent_id, map.at("other"));
}

// Chrome's and Chrome Beta's Default profiles share the folder name, so their bookmark keys must not.
TEST_F(CluImportPlanTest, ChromeThenChromeBetaDefaultBringsBothBookmarkSets) {
  std::string text;
  ASSERT_TRUE(base::ReadFileToString(
      ChromeDataDir(ImportFixtureRoot()).Append("Profile 1").Append("Bookmarks"), &text));
  const BookmarksResult stable = ParseChromeBookmarks(
      text, ChromeImportKeyProfile(ChromeChannel::kStable, "Default"));
  const BookmarksResult beta = ParseChromeBookmarks(
      text, ChromeImportKeyProfile(ChromeChannel::kBeta, "Default"));
  ASSERT_FALSE(stable.nodes.empty());
  ASSERT_EQ(stable.nodes.size(), beta.nodes.size());
  // Stable keeps the keys it had before channels, so earlier imports still dedupe.
  EXPECT_EQ(stable.nodes[0].key, "Default/root");
  EXPECT_EQ(beta.nodes[0].key, "beta:Default/root");

  ImportRows first = PlanPinnedRows(stable.nodes, kSpace, {}, tree_, Ids(), kNow);
  const int tabs = first.tabs;
  const size_t row_count = first.rows.size();
  ASSERT_GT(tabs, 0);
  std::map<std::string, std::string> map = Apply(std::move(first));

  // Beta's Default into another space: every bookmark comes over, under its own folder there.
  ImportRows second = PlanPinnedRows(beta.nodes, kOtherSpace, map, tree_, Ids(), kNow);
  EXPECT_EQ(second.tabs, tabs);
  EXPECT_EQ(second.rows.size(), row_count);
  map.merge(Apply(std::move(second)));
  ASSERT_EQ(tree_.Pinned(kSpace).size(), 1u);
  ASSERT_EQ(tree_.Pinned(kOtherSpace).size(), 1u);
  EXPECT_NE(tree_.Pinned(kSpace)[0], tree_.Pinned(kOtherSpace)[0]);

  // Importing either again adds nothing.
  const ImportRows again = PlanPinnedRows(stable.nodes, kSpace, map, tree_, Ids(), kNow);
  EXPECT_TRUE(again.rows.empty());
  EXPECT_EQ(again.tabs, 0);
  EXPECT_EQ(PlanPinnedRows(beta.nodes, kOtherSpace, map, tree_, Ids(), kNow).tabs, 0);
}

// The profiles a Replace removes leave room, and what they held counts as new again.
TEST(CluImportRoomTest, CountsWhatAReplaceFreesAndMakesAgain) {
  int ids = 0;
  CluSpaceList list(base::BindRepeating(
      [](int* n) { return "cccccccc-cccc-4ccc-8ccc-" + base::NumberToString(100000000000 + ++*n); }, &ids));
  const std::string own = list.AdoptProfile(std::string(), "Default", {});
  const std::string imported = list.AddProfile(std::string("Work"), "Profile 1").value();
  std::map<std::string, std::string, std::less<>> made = {{"profile:default", imported}};
  SidebarPlan plan;
  plan.profiles.emplace_back().key = "default";
  for (const char* key : {"space:a", "space:b"}) {
    SidebarSpacePlan& s = plan.spaces.emplace_back();
    s.key = key;
    s.profile_key = "default";
    made[key] = list.CreateSpace(std::nullopt, std::nullopt, std::nullopt, imported).value();
  }
  while (list.spaces().size() < kMaxSpaces) {
    ASSERT_TRUE(list.CreateSpace(std::nullopt, std::nullopt, std::nullopt, own).has_value());
  }
  const auto mapped = [&](std::string_view key) {
    const auto it = made.find(key);
    return it == made.end() ? std::nullopt : std::optional<std::string>(it->second);
  };
  const auto none = [](std::string_view) { return std::optional<std::string>(); };
  // Full, yet both spaces are there already, or go and come again.
  EXPECT_EQ(RoomForSidebar(plan, list, {}, mapped), SidebarRoom::kFits);
  EXPECT_EQ(RoomForSidebar(plan, list, {imported}, none), SidebarRoom::kFits);
  EXPECT_EQ(RoomForSidebar(plan, list, {}, none), SidebarRoom::kTooManySpaces);
  SidebarSpacePlan& more = plan.spaces.emplace_back();
  more.key = "space:c";
  more.profile_key = "default";
  EXPECT_EQ(RoomForSidebar(plan, list, {}, mapped), SidebarRoom::kTooManySpaces);
  EXPECT_EQ(RoomForSidebar(plan, list, {imported}, none), SidebarRoom::kTooManySpaces);

  plan.spaces.clear();
  for (size_t n = list.profiles().size(); n < kMaxProfiles; ++n) {
    ASSERT_TRUE(list.AddProfile(std::nullopt, "Profile " + base::NumberToString(n + 1)).has_value());
  }
  EXPECT_EQ(RoomForSidebar(plan, list, {}, none), SidebarRoom::kTooManyProfiles);
  EXPECT_EQ(RoomForSidebar(plan, list, {imported}, none), SidebarRoom::kFits);
}

TEST_F(CluImportPlanTest, NewSpacesTakeThePaletteInTurn) {
  EXPECT_EQ(ImportSpaceColor(0), "slate");
  EXPECT_EQ(ImportSpaceColor(1), "red");
  EXPECT_EQ(ImportSpaceColor(3), "amber");
  EXPECT_EQ(ImportSpaceColor(12), "slate");
}

}  // namespace
}  // namespace clu
