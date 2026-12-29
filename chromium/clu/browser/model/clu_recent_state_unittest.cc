// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_recent_state.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr int64_t kNow = 1'800'000'000'000;
constexpr char kSpace[] = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
constexpr char kFolder[] = "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
constexpr char kA[] = "cccccccc-cccc-4ccc-8ccc-ccccccccccc1";
constexpr char kB[] = "cccccccc-cccc-4ccc-8ccc-ccccccccccc2";
constexpr char kC[] = "cccccccc-cccc-4ccc-8ccc-ccccccccccc3";
constexpr char kGroup[] = "dddddddd-dddd-4ddd-8ddd-dddddddddddd";
constexpr char kSplit[] = "eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee";

ClosedGroup Closed(std::vector<std::string> ids, bool whole) {
  ClosedGroup closed;
  closed.group.id = kGroup;
  closed.group.space_id = kSpace;
  closed.group.name = "Trip";
  closed.group.color = "green";
  closed.tab_ids = std::move(ids);
  closed.whole = whole;
  return closed;
}

SplitRow SplitOf(std::vector<std::string> ids) {
  SplitRow split;
  split.id = kSplit;
  split.space_id = kSpace;
  split.dir = SplitDir::kCol;
  split.ratio = 0.25;
  split.focused_tab_id = ids.back();
  split.tab_ids = std::move(ids);
  return split;
}

DeletedSpace Work() {
  DeletedSpace space;
  space.space_id = kSpace;
  space.deleted_at = kNow;
  TabNode folder;
  folder.id = kFolder;
  folder.space_id = kSpace;
  folder.section = Section::kPinned;
  folder.kind = NodeKind::kFolder;
  folder.title_override = "Docs";
  folder.collapsed = true;
  TabNode tab;
  tab.id = kA;
  tab.space_id = kSpace;
  tab.section = Section::kPinned;
  tab.parent_id = kFolder;
  tab.position = 2;
  tab.url = "https://secret.test/";
  tab.title = "Secret";
  tab.title_override = "Renamed";
  tab.muted = true;
  tab.group_id = kGroup;
  space.nodes = {folder, tab};
  space.groups = {Closed({kA}, true).group};
  space.splits = {SplitOf({kB, kC})};
  space.state.active_tab_id = kA;
  space.state.pinned_collapsed = true;
  return space;
}

TEST(CluRecentStateTest, ADeletedSpaceIsReadBackWithoutWhatItsTabsShowed) {
  RecentState state;
  state.AddSpace(Work());
  state.moved_out = {kB};
  const std::string json = state.ToJson();
  EXPECT_EQ(json.find("secret"), std::string::npos);
  EXPECT_EQ(json.find("Secret"), std::string::npos);
  EXPECT_EQ(json.find("Renamed"), std::string::npos);

  RecentState back = RecentState::FromJson(json, kNow + 1000);
  EXPECT_EQ(back.moved_out, std::vector<std::string>{kB});
  ASSERT_TRUE(back.NewestSpace());
  const std::optional<DeletedSpace> space = back.TakeSpace(kSpace);
  ASSERT_TRUE(space);
  EXPECT_FALSE(back.NewestSpace());
  EXPECT_EQ(space->deleted_at, kNow);
  ASSERT_EQ(space->nodes.size(), 2u);
  EXPECT_TRUE(space->nodes[0].is_folder());
  EXPECT_EQ(space->nodes[0].title_override, "Docs");
  EXPECT_TRUE(space->nodes[0].collapsed);
  EXPECT_EQ(space->nodes[1].parent_id, kFolder);
  EXPECT_EQ(space->nodes[1].position, 2);
  EXPECT_EQ(space->nodes[1].group_id, kGroup);
  EXPECT_EQ(space->nodes[1].url, "");
  EXPECT_TRUE(space->nodes[1].muted);
  ASSERT_EQ(space->groups.size(), 1u);
  EXPECT_EQ(space->groups[0].name, "Trip");
  ASSERT_EQ(space->splits.size(), 1u);
  EXPECT_EQ(space->splits[0].dir, SplitDir::kCol);
  EXPECT_DOUBLE_EQ(space->splits[0].ratio, 0.25);
  EXPECT_EQ(space->splits[0].focused_tab_id, kC);
  EXPECT_EQ(space->state.active_tab_id, kA);
  EXPECT_TRUE(space->state.pinned_collapsed);
}

TEST(CluRecentStateTest, JunkAndOldSpacesAreSkipped) {
  for (const char* junk : {"", "[]", "{", "{\"spaces\":7,\"groups\":[1,{}]}",
                           "{\"spaces\":[{\"id\":\"x\"}],\"splits\":[{}]}"}) {
    const RecentState state = RecentState::FromJson(junk, kNow);
    EXPECT_TRUE(state.spaces.empty());
    EXPECT_TRUE(state.groups.empty());
    EXPECT_TRUE(state.splits.empty());
  }
  RecentState state;
  state.AddSpace(Work());
  EXPECT_FALSE(
      RecentState::FromJson(state.ToJson(), kNow + kArchiveRetentionMs)
          .NewestSpace());
}

TEST(CluRecentStateTest, ARowCountsInTheGroupItClosedInLast) {
  RecentState state;
  state.NoteClosed({kA}, {Closed({kA}, false)}, {});
  state.NoteClosed({kB}, {Closed({kB}, true)}, {});
  // One group, whole now that its last row closed.
  ASSERT_EQ(state.groups.size(), 1u);
  std::vector<ClosedGroup> found = state.GroupsOf({kA, kC});
  ASSERT_EQ(found.size(), 1u);
  EXPECT_EQ(found[0].tab_ids, std::vector<std::string>{kA});
  EXPECT_TRUE(found[0].whole);
  // Closed again outside it.
  state.NoteClosed({kA}, {}, {});
  EXPECT_TRUE(state.GroupsOf({kA}).empty());
  EXPECT_EQ(state.GroupsOf({kB}).size(), 1u);

  state.NoteClosed({kA, kC}, {}, {SplitOf({kA, kC})});
  EXPECT_TRUE(state.FindSplit(kSplit));
  state.NoteClosed({kC}, {}, {});
  EXPECT_FALSE(state.FindSplit(kSplit));
}

TEST(CluRecentStateTest, ClearedDataTakesNamesWithIt) {
  RecentState state;
  state.AddSpace(Work());
  state.NoteClosed({kA, kB}, {Closed({kA}, true)}, {SplitOf({kA, kB})});
  state.ClearBetween(kNow + 1, kNow + 2);
  EXPECT_TRUE(state.NewestSpace());
  EXPECT_TRUE(state.groups.empty());
  EXPECT_TRUE(state.splits.empty());
  state.ClearBetween(kNow, kNow + 1);
  EXPECT_FALSE(state.NewestSpace());
}

}  // namespace
}  // namespace clu
