// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/uuid.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "testing/gtest/include/gtest/gtest.h"

// Tab groups in the tree: members stay neighbours in one list through every change,
// a group goes with its last row, and moves, folders, splits and spaces treat it as src/shared/groups.test.ts and
// computeDrop.test.ts expect.
namespace clu {
namespace {

constexpr int64_t kNow = 1'800'000'000'000;

std::string Id() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

class CluTabTreeGroupsTest : public testing::Test {
 protected:
  void SetUp() override {
    space_ = Id();
    other_ = Id();
    tree_.SetSpaces({space_, other_});
    // Today: a b c d e.
    for (std::string* id : {&e_, &d_, &c_, &b_, &a_}) {
      *id = Insert(DropTarget::Today(space_, 0));
    }
    tree_.TakeChanges();
  }

  std::string Insert(const DropTarget& target) {
    NewTab tab;
    tab.url = "https://a.test/";
    return tree_.InsertTab(tab, target, kNow).value();
  }

  std::string Group(const std::vector<std::string>& ids) {
    return tree_.CreateGroup(ids, "", "", kNow).value();
  }

  using Ids = std::vector<std::string>;
  const Ids& Today() { return tree_.Today(space_); }
  std::string GroupOf(const std::string& id) { return tree_.Get(id)->group_id; }

  // The promise every caller relies on.
  void ExpectGroupsValid() {
    for (const TabGroup* group : tree_.Groups()) {
      const Ids rows = tree_.GroupTabs(group->id);
      ASSERT_FALSE(rows.empty());
      const TabNode& first = *tree_.Get(rows[0]);
      const Ids& list = tree_.ListOf(first);
      const auto at = std::ranges::find(list, rows[0]);
      for (size_t i = 0; i < rows.size(); ++i) {
        EXPECT_EQ(*(at + i), rows[i]);
        EXPECT_EQ(tree_.Get(rows[i])->space_id, group->space_id);
      }
      size_t named = 0;
      for (const TabNode* node : tree_.All()) {
        named += node->group_id == group->id ? 1 : 0;
      }
      EXPECT_EQ(named, rows.size());
    }
  }

  CluTabTree tree_;
  std::string space_, other_, a_, b_, c_, d_, e_;
};

TEST_F(CluTabTreeGroupsTest, ASelectionGathersWhereItsFirstRowIs) {
  const std::string g = Group({b_, d_});
  EXPECT_EQ(Today(), (Ids{a_, b_, d_, c_, e_}));
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{b_, d_}));
  EXPECT_EQ(tree_.GetGroup(g)->name, "Group 1");
  EXPECT_EQ(tree_.GetGroup(g)->color, "blue");
  const std::string h = Group({e_});
  EXPECT_EQ(tree_.GetGroup(h)->name, "Group 2");
  EXPECT_EQ(tree_.GetGroup(h)->color, "red");
  ExpectGroupsValid();
}

TEST_F(CluTabTreeGroupsTest, AGroupMadeInsideAnotherStandsAfterIt) {
  const std::string g = Group({a_, b_, c_});
  const std::string h = Group({b_});
  EXPECT_EQ(Today(), (Ids{a_, c_, b_, d_, e_}));
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{a_, c_}));
  EXPECT_EQ(tree_.GroupTabs(h), (Ids{b_}));
}

TEST_F(CluTabTreeGroupsTest, FavoritesFoldersAndOtherSpacesStayOut) {
  const std::string favorite = Insert(DropTarget::Favorite(0));
  const std::string elsewhere = Insert(DropTarget::Today(other_, 0));
  const std::string folder =
      tree_.CreateFolder(space_, "", "F", std::nullopt, kNow).value();
  EXPECT_EQ(tree_.CreateGroup({favorite, folder}, "", "", kNow).error(),
            TreeError::kBadTarget);
  const std::string g = Group({a_, favorite, folder, elsewhere, b_});
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{a_, b_}));
}

TEST_F(CluTabTreeGroupsTest, ADropBetweenTwoMembersJoinsAndAtAnEdgeOnlyWhenAsked) {
  const std::string g = Group({b_, c_});
  // List without a: b c d e.
  ASSERT_TRUE(tree_.Move(a_, DropTarget::Today(space_, 1), kNow).has_value());
  EXPECT_EQ(GroupOf(a_), g);
  ASSERT_TRUE(tree_.Move(a_, DropTarget::Today(space_, 2), kNow).has_value());
  EXPECT_EQ(GroupOf(a_), "");
  DropTarget asked = DropTarget::Today(space_, 2);
  asked.group_id = g;
  ASSERT_TRUE(tree_.Move(a_, asked, kNow).has_value());
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{b_, c_, a_}));
  // A stale target far from the group changes nothing about it.
  asked.index = 4;
  ASSERT_TRUE(tree_.Move(e_, asked, kNow).has_value());
  EXPECT_EQ(GroupOf(e_), "");
  ExpectGroupsValid();
}

TEST_F(CluTabTreeGroupsTest, ANewTabBetweenMembersJoins) {
  const std::string g = Group({a_, b_});
  EXPECT_EQ(GroupOf(Insert(DropTarget::Today(space_, 1))), g);
  EXPECT_EQ(GroupOf(Insert(DropTarget::Today(space_, 0))), "");
}

TEST_F(CluTabTreeGroupsTest, AMultiDragIntoAndOutOfAGroupMovesTogether) {
  const std::string g = Group({a_, b_, c_});
  // Both members dropped at the very top leave it, though b is still beside c while a moves.
  ASSERT_TRUE(
      tree_.MoveMany({b_, a_}, DropTarget::Today(space_, 0), kNow).has_value());
  EXPECT_EQ(Today(), (Ids{b_, a_, c_, d_, e_}));
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{c_}));
  EXPECT_EQ(GroupOf(a_), "");
}

TEST_F(CluTabTreeGroupsTest, AFolderNeverSplitsAGroup) {
  const std::string p1 = Insert(DropTarget::Pinned(space_, "", 0));
  const std::string p2 = Insert(DropTarget::Pinned(space_, "", 1));
  const std::string g = Group({p1, p2});
  const std::string made = tree_.CreateFolder(space_, "", "F", 1, kNow).value();
  EXPECT_EQ(tree_.Pinned(space_), (Ids{p1, p2, made}));
  ASSERT_TRUE(
      tree_.Move(made, DropTarget::Pinned(space_, "", 1), kNow).has_value());
  EXPECT_EQ(tree_.Pinned(space_), (Ids{p1, p2, made}));
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{p1, p2}));
}

TEST_F(CluTabTreeGroupsTest, AddAndRemoveKeepTheOrder) {
  const std::string g = Group({b_, c_});
  ASSERT_TRUE(tree_.AddToGroup(g, {e_, a_, b_}, kNow).has_value());
  EXPECT_EQ(Today(), (Ids{b_, c_, e_, a_, d_}));
  tree_.RemoveFromGroups({e_, b_}, kNow);
  EXPECT_EQ(Today(), (Ids{c_, a_, b_, e_, d_}));
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{c_, a_}));
  tree_.RemoveFromGroups({c_, a_}, kNow);
  EXPECT_EQ(tree_.GetGroup(g), nullptr);
  EXPECT_EQ(tree_.AddToGroup(g, {a_}, kNow).error(), TreeError::kNotFound);
}

TEST_F(CluTabTreeGroupsTest, AGroupMovesWholeAndNeverIntoAnother) {
  const std::string g = Group({a_, b_});
  const std::string h = Group({d_, e_});
  // Without g's rows: c d e.
  ASSERT_TRUE(tree_.MoveGroup(g, DropTarget::Today(space_, 2), kNow).has_value());
  EXPECT_EQ(Today(), (Ids{c_, d_, e_, a_, b_}));
  EXPECT_EQ(tree_.GroupTabs(h), (Ids{d_, e_}));
  EXPECT_EQ(tree_.MoveGroup(g, DropTarget::Favorite(0), kNow).error(),
            TreeError::kBadTarget);
  ASSERT_TRUE(
      tree_.MoveGroup(g, DropTarget::Pinned(other_, "", 0), kNow).has_value());
  EXPECT_EQ(tree_.Pinned(other_), (Ids{a_, b_}));
  EXPECT_EQ(tree_.GetGroup(g)->space_id, other_);
  EXPECT_EQ(tree_.Get(a_)->pinned_url, "https://a.test/");
  ExpectGroupsValid();
}

TEST_F(CluTabTreeGroupsTest, ATabLeavesItsGroupWhenItGoesToAFavoriteOrAnotherList) {
  const std::string g = Group({a_, b_, c_});
  ASSERT_TRUE(tree_.Move(a_, DropTarget::Favorite(0), kNow).has_value());
  ASSERT_TRUE(
      tree_.Move(b_, DropTarget::Today(other_, 0), kNow).has_value());
  EXPECT_EQ(GroupOf(a_), "");
  EXPECT_EQ(GroupOf(b_), "");
  tree_.TakeChanges();
  ASSERT_TRUE(tree_.RemoveTab(c_).has_value());
  EXPECT_EQ(tree_.GetGroup(g), nullptr);
  EXPECT_TRUE(tree_.TakeChanges().group_deletes.contains(g));
}

TEST_F(CluTabTreeGroupsTest, ASplitGoesInAndOutWhole) {
  tree_.Mutable(b_)->split_id = "s";
  tree_.Mutable(c_)->split_id = "s";
  const std::string g = Group({a_, b_});
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{a_, b_, c_}));
  tree_.RemoveFromGroups({c_}, kNow);
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{a_}));
}

TEST_F(CluTabTreeGroupsTest, ACollapsedGroupHidesAllButTheActiveTab) {
  const std::string g = Group({b_, c_});
  tree_.MutableGroup(g)->collapsed = true;
  EXPECT_EQ(tree_.SidebarOrder(space_, ""), (Ids{a_, d_, e_}));
  EXPECT_EQ(tree_.SidebarOrder(space_, c_), (Ids{a_, c_, d_, e_}));
}

TEST_F(CluTabTreeGroupsTest, ASpaceTakesItsGroupsAlong) {
  const std::string g = Group({a_, b_});
  std::vector<TabGroup> groups;
  SpaceTabState state;
  std::vector<TabNode> nodes = tree_.TakeSpace(space_, &state, &groups);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(tree_.GetGroup(g), nullptr);
  CluTabTree other;
  other.SetSpaces({space_});
  other.AddNodes(std::move(nodes), std::move(groups));
  EXPECT_EQ(other.GroupTabs(g), (Ids{a_, b_}));
  EXPECT_TRUE(other.TakeChanges().group_upserts.contains(g));
}

TEST_F(CluTabTreeGroupsTest, ASingleTabLeavesItsGroupBehindButAFolderKeepsIts) {
  const std::string g = Group({a_, b_});
  EXPECT_EQ(tree_.TakeSubtree(a_)[0].group_id, "");
  EXPECT_EQ(tree_.GroupTabs(g), (Ids{b_}));
  const std::string folder =
      tree_.CreateFolder(space_, "", "F", std::nullopt, kNow).value();
  const std::string p = Insert(DropTarget::Pinned(space_, folder, 0));
  const std::string h = Group({p});
  std::vector<TabGroup> groups;
  EXPECT_EQ(tree_.TakeSubtree(folder, &groups)[1].group_id, h);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].id, h);
}

TEST_F(CluTabTreeGroupsTest, LoadMendsGroupsAndRecordsOnlyWhatItMended) {
  const std::string g = Group({a_, b_});
  std::vector<TabNode> nodes;
  for (const TabNode* node : tree_.All()) {
    nodes.push_back(*node);
  }
  const TabGroup group = *tree_.GetGroup(g);
  CluTabTree clean;
  clean.SetSpaces({space_, other_});
  clean.Load(nodes, {}, {group});
  EXPECT_TRUE(clean.TakeChanges().empty());
  EXPECT_EQ(clean.GroupTabs(g), (Ids{a_, b_}));

  // e claims the group from the end of the list, d names one that is gone, and a second group has no rows.
  for (TabNode& node : nodes) {
    if (node.id == e_) {
      node.group_id = g;
    } else if (node.id == d_) {
      node.group_id = Id();
    }
  }
  TabGroup empty = group;
  empty.id = Id();
  CluTabTree mended;
  mended.SetSpaces({space_, other_});
  mended.Load(nodes, {}, {group, empty});
  EXPECT_EQ(mended.Today(space_), (Ids{a_, b_, e_, c_, d_}));
  EXPECT_EQ(mended.Get(d_)->group_id, "");
  EXPECT_EQ(mended.GetGroup(empty.id), nullptr);
  const TreeChanges changes = mended.TakeChanges();
  EXPECT_TRUE(changes.upserts.contains(d_));
  EXPECT_TRUE(changes.group_deletes.contains(empty.id));
}

TEST_F(CluTabTreeGroupsTest, UngroupLeavesTheRowsWhereTheyAre) {
  const std::string g = Group({b_, c_});
  const Ids before = Today();
  EXPECT_TRUE(tree_.Ungroup(g));
  EXPECT_EQ(Today(), before);
  EXPECT_EQ(GroupOf(b_), "");
  EXPECT_FALSE(tree_.Ungroup(g));
}

}  // namespace
}  // namespace clu
