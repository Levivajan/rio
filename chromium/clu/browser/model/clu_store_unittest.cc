// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_store.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "clu/browser/model/clu_nav_state.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "sql/database.h"
#include "sql/meta_table.h"
#include "sql/statement.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

// CluStore on a temp file: rows survive a reopen, junk rows repair in one transaction, the archive pages, searches
// literally, prunes at 90 days and 5000 rows, and Cmd+Shift+T's fallback never brings back an auto row.
namespace clu {
namespace {

constexpr int64_t kNow = 1'800'000'000'000;
constexpr int64_t kDay = 24 * 60 * 60 * 1000;

std::string Id() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

ArchiveSnapshot Snapshot(const std::string& url,
                         const std::string& title = "T") {
  ArchiveSnapshot snap;
  snap.archive_id = Id();
  snap.url = url;
  snap.title = title;
  return snap;
}

class CluStoreTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(dir_.CreateUniqueTempDir());
    path_ = dir_.GetPath().AppendASCII("Clu").AppendASCII("clu.db");
  }

  base::ScopedTempDir dir_;
  base::FilePath path_;
};

TEST_F(CluStoreTest, AFreshFileGetsAProfileIdAndTheHomeSpace) {
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_TRUE(load.persistent);
  EXPECT_EQ(load.profile_id.size(), 36u);
  ASSERT_EQ(load.spaces.size(), 1u);
  EXPECT_EQ(load.spaces[0].name, kDefaultSpaceName);
  EXPECT_TRUE(load.tree.nodes.empty());
}

TEST_F(CluStoreTest, TheSpacesMirrorReplacesTheStoredSpaces) {
  const std::string work = base::Uuid::GenerateRandomV4().AsLowercaseString();
  {
    CluStore store(path_);
    StoreLoad load = store.Load(kNow);
    SpaceRow row;
    row.id = work;
    row.name = "Work";
    row.icon_kind = "emoji";
    row.icon_value = "\U0001F4BC";
    row.color = "teal";
    ASSERT_TRUE(store.ReplaceSpaces({row, load.spaces[0]}, kNow));
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.spaces.size(), 2u);
  EXPECT_EQ(load.spaces[0].id, work);
  EXPECT_EQ(load.spaces[0].icon_value, "\U0001F4BC");
  EXPECT_EQ(load.spaces[0].color, "teal");
  EXPECT_EQ(load.spaces[1].name, kDefaultSpaceName);
}

// Symbol icons use the existing free-text columns, so a file from before them keeps every emoji icon as it was.
TEST_F(CluStoreTest, SymbolIconsSurviveAReopenBesideOlderEmojiRows) {
  const std::string work = Id();
  const std::string planet = Id();
  const std::string junk = Id();
  {
    CluStore store(path_);
    store.Load(kNow);
    SpaceRow emoji;
    emoji.id = work;
    emoji.name = "Work";
    emoji.icon_kind = "emoji";
    emoji.icon_value = "\U0001F4BC";
    SpaceRow symbol;
    symbol.id = planet;
    symbol.name = "Planet";
    symbol.icon_kind = "symbol";
    symbol.icon_value = "planet";
    SpaceRow unknown;
    unknown.id = junk;
    unknown.name = "Junk";
    unknown.icon_kind = "symbol";
    unknown.icon_value = "not-a-glyph";
    ASSERT_TRUE(store.ReplaceSpaces({emoji, symbol, unknown}, kNow));
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.spaces.size(), 3u);
  EXPECT_EQ(load.spaces[0].icon_kind, "emoji");
  EXPECT_EQ(load.spaces[0].icon_value, "\U0001F4BC");
  EXPECT_EQ(load.spaces[1].icon_kind, "symbol");
  EXPECT_EQ(load.spaces[1].icon_value, "planet");
  EXPECT_EQ(load.spaces[2].icon_kind, "letter");
  EXPECT_EQ(load.spaces[2].icon_value, "");
}

TEST_F(CluStoreTest, RowsAndSpaceStateSurviveAReopen) {
  std::string profile_id;
  std::string space_id;
  std::string today_id;
  std::string pinned_id;
  {
    CluStore store(path_);
    StoreLoad load = store.Load(kNow);
    profile_id = load.profile_id;
    space_id = load.spaces[0].id;
    CluTabTree tree;
    tree.SetSpaces({space_id});
    NewTab today;
    today.url = "https://a.test/today";
    today.nav_state = R"({"index":0,"entries":[{"url":"https://a.test/today","title":"T"}]})";
    today_id = tree.InsertTab(today, DropTarget::Today(space_id, 0), kNow).value();
    NewTab pinned;
    pinned.url = "https://a.test/pinned";
    pinned_id =
        tree.InsertTab(pinned, DropTarget::Pinned(space_id, "", 0), kNow)
            .value();
    // The pinned tab wandered off its pinned URL before the quit.
    tree.Mutable(pinned_id)->url = "https://a.test/elsewhere";
    tree.MutableSpaceState(space_id).active_tab_id = today_id;
    tree.MutableSpaceState(space_id).pinned_collapsed = true;
    TreeChanges changes = tree.TakeChanges();
    StoreWrite write;
    for (const std::string& id : changes.upserts) {
      write.upserts.push_back(*tree.Get(id));
    }
    write.spaces.emplace_back(space_id, tree.SpaceState(space_id));
    ASSERT_TRUE(store.Write(std::move(write)));
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow + 1);
  EXPECT_EQ(load.profile_id, profile_id);
  EXPECT_TRUE(load.tree.kinds.empty());
  ASSERT_EQ(load.tree.nodes.size(), 2u);
  for (const TabNode& node : load.tree.nodes) {
    if (node.id == pinned_id) {
      // Back at its pinned URL after the restart.
      EXPECT_EQ(node.url, "https://a.test/pinned");
    } else {
      EXPECT_EQ(node.id, today_id);
      EXPECT_TRUE(node.nav_state);
    }
  }
  EXPECT_EQ(load.space_states.at(space_id).active_tab_id, today_id);
  EXPECT_TRUE(load.space_states.at(space_id).pinned_collapsed);
}

// A corrupt clu.db moves aside and a new one is opened, so the profile keeps saving instead of running from memory on every
// launch (and a dcheck build no longer hits "already open" at the memory fallback).
TEST_F(CluStoreTest, ACorruptFileMovesAsideAndSavesAgain) {
  {
    CluStore store(path_);
    store.Load(kNow);
  }
  ASSERT_TRUE(sql::test::CorruptSizeInHeader(path_));
  std::string today_id;
  {
    CluStore store(path_);
    StoreLoad load = store.Load(kNow);
    EXPECT_TRUE(load.persistent);
    ASSERT_EQ(load.spaces.size(), 1u);
    CluTabTree tree;
    tree.SetSpaces({load.spaces[0].id});
    NewTab today;
    today.url = "https://a.test/after";
    today_id = tree.InsertTab(today, DropTarget::Today(load.spaces[0].id, 0),
                              kNow)
                   .value();
    StoreWrite write;
    write.upserts.push_back(*tree.Get(today_id));
    ASSERT_TRUE(store.Write(std::move(write)));
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_TRUE(load.persistent);
  ASSERT_EQ(load.tree.nodes.size(), 1u);
  EXPECT_EQ(load.tree.nodes[0].id, today_id);
}

// A closed tab's tab_nodes delete and its archive row are one transaction: a failed write keeps the row in the tree
// on disk and writes no archive row, and the retried write lands both.
TEST_F(CluStoreTest, ATabsDeleteAndItsArchiveRowLandTogetherOrNotAtAll) {
  CluStore store(path_);
  StoreLoad load = store.Load(kNow);
  const std::string space_id = load.spaces[0].id;
  CluTabTree tree;
  tree.SetSpaces({space_id});
  NewTab today;
  today.url = "https://a.test/closed";
  const std::string id =
      tree.InsertTab(today, DropTarget::Today(space_id, 0), kNow).value();
  {
    StoreWrite write;
    write.upserts.push_back(*tree.Get(id));
    ASSERT_TRUE(store.Write(std::move(write)));
  }
  auto close_write = [&] {
    StoreWrite write;
    write.deletes.push_back(id);
    write.archive.emplace_back(
        std::vector<ArchiveSnapshot>{Snapshot("https://a.test/closed")},
        ArchiveReason::kClose, kNow);
    return write;
  };
  store.SetFailWritesForTesting(true);
  EXPECT_FALSE(store.Write(close_write()));
  store.SetFailWritesForTesting(false);
  EXPECT_TRUE(store.ListArchive("", "", 10).rows.empty());
  {
    sql::Statement s(store.database_for_testing().GetUniqueStatement(
        "SELECT COUNT(*) FROM tab_nodes"));
    ASSERT_TRUE(s.Step());
    EXPECT_EQ(s.ColumnInt(0), 1);
  }
  EXPECT_TRUE(store.Write(close_write()));
  EXPECT_EQ(store.ListArchive("", "", 10).rows.size(), 1u);
  sql::Statement s(store.database_for_testing().GetUniqueStatement(
      "SELECT COUNT(*) FROM tab_nodes"));
  ASSERT_TRUE(s.Step());
  EXPECT_EQ(s.ColumnInt(0), 0);
}

TEST_F(CluStoreTest, JunkRowsRepairInOneTransactionAndStayRepaired) {
  std::string space_id;
  {
    CluStore store(path_);
    // The browser stores the spaces; a load alone does not.
    const std::vector<SpaceRow> spaces = store.Load(kNow).spaces;
    ASSERT_TRUE(store.ReplaceSpaces(spaces, kNow));
    space_id = spaces[0].id;
    sql::Database& db = store.database_for_testing();
    ASSERT_TRUE(db.Execute(
        "INSERT INTO tab_nodes (id, section, kind, url, position) VALUES "
        "('junk', 'today', 'tab', 'https://a.test/', 0)"));
    ASSERT_TRUE(db.Execute(
        "INSERT INTO tab_nodes (id, section, kind, url, position) VALUES "
        "('00000000-0000-4000-8000-000000000001', 'sideways', 'tab', "
        "'https://a.test/', 0)"));
    ASSERT_TRUE(db.Execute(
        "INSERT INTO tab_nodes (id, section, kind, url, position, space_id) "
        "VALUES ('00000000-0000-4000-8000-000000000002', 'today', 'tab', "
        "'javascript:x', 'zero', NULL)"));
  }
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_EQ(load.tree.kinds.at("bad-id"), 1);
    EXPECT_EQ(load.tree.kinds.at("bad-section-or-kind"), 1);
    EXPECT_EQ(load.tree.kinds.at("invalid-url"), 1);
    EXPECT_EQ(load.tree.kinds.at("missing-space"), 1);
    ASSERT_EQ(load.tree.nodes.size(), 1u);
    EXPECT_EQ(load.tree.nodes[0].url, "about:blank");
    EXPECT_EQ(load.tree.nodes[0].space_id, space_id);
  }
  // The repair was written: the next load finds nothing to fix.
  CluStore store(path_);
  EXPECT_TRUE(store.Load(kNow).tree.kinds.empty());
}

TEST_F(CluStoreTest, ArchiveListsNewestFirstAndPagesWithoutDuplicates) {
  CluStore store(path_);
  store.Load(kNow);
  for (int i = 0; i < 250; ++i) {
    store.AddArchive({Snapshot("https://a.test/" + base::NumberToString(i))},
                     ArchiveReason::kClose, kNow + i);
  }
  std::set<std::string> seen;
  std::string cursor;
  int pages = 0;
  int64_t last = kNow + 1000;
  do {
    ArchivePage page = store.ListArchive("", cursor, 100);
    ++pages;
    for (const ArchiveRow& row : page.rows) {
      EXPECT_TRUE(seen.insert(row.id).second);
      EXPECT_LE(row.archived_at, last);
      last = row.archived_at;
    }
    cursor = page.next_cursor.value_or("");
  } while (!cursor.empty());
  EXPECT_EQ(seen.size(), 250u);
  EXPECT_EQ(pages, 3);
}

TEST_F(CluStoreTest, ArchiveSearchMatchesPercentAndUnderscoreLiterally) {
  CluStore store(path_);
  store.Load(kNow);
  store.AddArchive({Snapshot("https://a.test/1", "50% off"),
                    Snapshot("https://a.test/2", "500 off"),
                    Snapshot("https://a.test/3", "a_b"),
                    Snapshot("https://a.test/4", "axb")},
                   ArchiveReason::kClose, kNow);
  EXPECT_EQ(store.ListArchive("50%", "", 100).rows.size(), 1u);
  EXPECT_EQ(store.ListArchive("a_b", "", 100).rows.size(), 1u);
  EXPECT_EQ(store.ListArchive("off", "", 100).rows.size(), 2u);
}

TEST_F(CluStoreTest, ArchiveSkipsUrlsThePolicyRefusesAndJunkRows) {
  CluStore store(path_);
  store.Load(kNow);
  EXPECT_TRUE(store.AddArchive({Snapshot("javascript:alert(1)")},
                               ArchiveReason::kClose, kNow)
                  .empty());
  ASSERT_TRUE(store.database_for_testing().Execute(
      "INSERT INTO archived_tabs (id, url, reason, archived_at) VALUES "
      "('a', 'https://a.test/', 'lost', 1), ('b', NULL, 'close', 1), "
      "('c', 'https://a.test/', 'close', 'when'), ('d', 'https://a.test/', "
      "'close', 2)"));
  const ArchivePage page = store.ListArchive("", "", 100);
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].id, "d");
}

TEST_F(CluStoreTest, PruneDropsRowsAtNinetyDaysAndBeyondFiveThousand) {
  CluStore store(path_);
  store.Load(kNow);
  store.AddArchive({Snapshot("https://a.test/old")}, ArchiveReason::kAuto,
                   kNow - 90 * kDay);
  store.AddArchive({Snapshot("https://a.test/kept")}, ArchiveReason::kAuto,
                   kNow - 89 * kDay);
  EXPECT_EQ(store.Prune(kNow), 1);
  std::vector<ArchiveSnapshot> many;
  for (int i = 0; i < kArchiveMaxRows + 4; ++i) {
    many.push_back(Snapshot("https://a.test/m"));
  }
  store.AddArchive(std::move(many), ArchiveReason::kClose, kNow);
  EXPECT_EQ(store.Prune(kNow), 5);
}

TEST_F(CluStoreTest, ReopenFallbackSkipsAutoRowsAndWidensToTheClearBatch) {
  CluStore store(path_);
  store.Load(kNow);
  store.AddArchive({Snapshot("https://a.test/c1"), Snapshot("https://a.test/c2"),
                    Snapshot("https://a.test/c3")},
                   ArchiveReason::kClear, kNow);
  store.AddArchive({Snapshot("https://a.test/auto")}, ArchiveReason::kAuto,
                   kNow + 10);
  const std::vector<ArchiveRow> rows = store.NewestReopenable();
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[0].url, "https://a.test/c1");
  EXPECT_EQ(rows[2].url, "https://a.test/c3");
}

// A close of Today and pinned tabs together is one step back after a restart too, and rows another restore holds are
// looked past.
TEST_F(CluStoreTest, ReopenFallbackTakesAMixedCloseWholeAndSkipsClaimedRows) {
  CluStore store(path_);
  store.Load(kNow);
  const std::vector<std::string> older = store.AddArchive(
      {Snapshot("https://a.test/older")}, ArchiveReason::kClose, kNow - 1);
  const std::vector<std::string> today = store.AddArchive(
      {Snapshot("https://a.test/today")}, ArchiveReason::kClose, kNow);
  const std::vector<std::string> pinned = store.AddArchive(
      {Snapshot("https://a.test/pinned")}, ArchiveReason::kDelete, kNow);
  std::vector<ArchiveRow> rows = store.NewestReopenable();
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].id, today[0]);
  EXPECT_EQ(rows[1].id, pinned[0]);
  rows = store.NewestReopenable({pinned[0]});
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].id, today[0]);
  rows = store.NewestReopenable({pinned[0], today[0]});
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].id, older[0]);
}

// The archive row and the tab it became change places in one transaction.
TEST_F(CluStoreTest, ARestoreThatIsNotWrittenKeepsItsArchiveRow) {
  CluStore store(path_);
  store.Load(kNow);
  const std::vector<std::string> ids = store.AddArchive(
      {Snapshot("https://a.test/")}, ArchiveReason::kClose, kNow);
  store.SetFailWritesForTesting(true);
  StoreWrite failed;
  failed.archive_deletes = ids;
  EXPECT_FALSE(store.Write(std::move(failed)));
  EXPECT_EQ(store.GetArchive(ids).size(), 1u);
  store.SetFailWritesForTesting(false);
  StoreWrite write;
  write.archive_deletes = ids;
  EXPECT_TRUE(store.Write(std::move(write)));
  EXPECT_TRUE(store.GetArchive(ids).empty());
}

TEST_F(CluStoreTest, AnArchivedPinnedTabRemembersItsPlace) {
  CluStore store(path_);
  store.Load(kNow);
  ArchiveSnapshot snap = Snapshot("https://a.test/away");
  snap.section = Section::kPinned;
  snap.parent_id = Id();
  snap.position = 3;
  snap.pinned_url = "https://a.test/pin";
  snap.title_override = "Mine";
  const std::vector<std::string> ids =
      store.AddArchive({snap, Snapshot("https://b.test/")},
                       ArchiveReason::kDelete, kNow);
  const std::vector<ArchiveRow> rows = store.GetArchive(ids);
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].section, Section::kPinned);
  EXPECT_EQ(rows[0].parent_id, snap.parent_id);
  EXPECT_EQ(rows[0].position, 3);
  EXPECT_EQ(rows[0].pinned_url, "https://a.test/pin");
  EXPECT_EQ(rows[0].title_override, "Mine");
  EXPECT_EQ(rows[1].section, Section::kToday);
  // Junk in the columns reads as a Today row.
  ASSERT_TRUE(store.database_for_testing().Execute(
      "UPDATE archived_tabs SET section = 'nowhere', position = 'x'"));
  EXPECT_EQ(store.GetArchive(ids)[0].section, Section::kToday);
}

TEST_F(CluStoreTest, ArchivedSplitMembersShareAGroup) {
  CluStore store(path_);
  store.Load(kNow);
  ArchiveSnapshot a = Snapshot("https://a.test/a");
  ArchiveSnapshot b = Snapshot("https://a.test/b");
  a.split_id = b.split_id = Id();
  const std::vector<std::string> ids =
      store.AddArchive({a, b}, ArchiveReason::kAuto, kNow);
  const std::vector<ArchiveRow> rows = store.GetArchive(ids);
  ASSERT_EQ(rows.size(), 2u);
  ASSERT_TRUE(rows[0].group_id);
  // RecentState keeps how the split stood under the split's id.
  EXPECT_EQ(rows[0].group_id, a.split_id);
  EXPECT_EQ(rows[1].group_id, a.split_id);
}

// Two panes of a split of four close, later the other two: the last close is what comes back first, alone.
TEST_F(CluStoreTest, PanesOfOneSplitClosedAtTwoTimesAreTwoStepsBack) {
  CluStore store(path_);
  store.Load(kNow);
  const std::string split = Id();
  auto close = [&](const std::string& first, const std::string& second,
                   int64_t at) {
    ArchiveSnapshot a = Snapshot(first);
    ArchiveSnapshot b = Snapshot(second);
    a.split_id = b.split_id = split;
    return store.AddArchive({a, b}, ArchiveReason::kClose, at);
  };
  const std::vector<std::string> older =
      close("https://a.test/1", "https://a.test/2", kNow);
  const std::vector<std::string> newer =
      close("https://a.test/3", "https://a.test/4", kNow + 5);
  std::vector<ArchiveRow> rows = store.NewestReopenable();
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].id, newer[0]);
  EXPECT_EQ(rows[1].id, newer[1]);
  rows = store.NewestReopenable({newer[0], newer[1]});
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].id, older[0]);
}

// Two Today tabs of the first space that carry `split_id`; returns their ids in
// sidebar order.
std::vector<std::string> WriteSplitTabs(
    CluStore& store,
    const std::string& space_id,
    const std::optional<std::string>& split_id,
    SplitRow* split = nullptr) {
  CluTabTree tree;
  tree.SetSpaces({space_id});
  NewTab a;
  a.url = "https://a.test/a";
  NewTab b;
  b.url = "https://a.test/b";
  const std::string b_id =
      tree.InsertTab(b, DropTarget::Today(space_id, 0), kNow).value();
  const std::string a_id =
      tree.InsertTab(a, DropTarget::Today(space_id, 0), kNow).value();
  tree.Mutable(a_id)->split_id = split_id;
  tree.Mutable(b_id)->split_id = split_id;
  StoreWrite write;
  for (const std::string& id : tree.TakeChanges().upserts) {
    write.upserts.push_back(*tree.Get(id));
  }
  if (split) {
    split->tab_ids = {a_id, b_id};
    split->space_id = space_id;
    write.split_upserts.push_back(*split);
  }
  EXPECT_TRUE(store.Write(std::move(write)));
  return {a_id, b_id};
}

TEST_F(CluStoreTest, ASplitRoundTripsWithItsDirectionAndShare) {
  SplitRow split;
  split.id = Id();
  split.dir = SplitDir::kCol;
  split.ratio = 0.3;
  std::vector<std::string> ids;
  {
    CluStore store(path_);
    const std::string space_id = store.Load(kNow).spaces[0].id;
    ids = WriteSplitTabs(store, space_id, split.id, &split);
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.splits.size(), 1u);
  EXPECT_EQ(load.splits[0].id, split.id);
  EXPECT_EQ(load.splits[0].tab_ids, ids);
  EXPECT_EQ(load.splits[0].dir, SplitDir::kCol);
  EXPECT_NEAR(load.splits[0].ratio, 0.3, 1e-9);
}

TEST_F(CluStoreTest, AJunkSplitRowRebuildsFromItsTabs) {
  const std::string split_id = Id();
  std::vector<std::string> ids;
  {
    CluStore store(path_);
    const std::string space_id = store.Load(kNow).spaces[0].id;
    ids = WriteSplitTabs(store, space_id, split_id);
    sql::Statement junk(store.database_for_testing().GetUniqueStatement(
        "INSERT INTO tab_splits (id, space_id, layout) VALUES (?, ?, "
        "'{not json')"));
    junk.BindString(0, split_id);
    junk.BindString(1, space_id);
    ASSERT_TRUE(junk.Run());
  }
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    ASSERT_EQ(load.splits.size(), 1u);
    EXPECT_EQ(load.splits[0].tab_ids, ids);
  }
  // The rebuilt layout was written back: a second load reads it as it is.
  CluStore again(path_);
  EXPECT_EQ(again.Load(kNow).splits.size(), 1u);
}

TEST_F(CluStoreTest, ASplitWithOneValidTabDissolves) {
  SplitRow split;
  split.id = Id();
  {
    CluStore store(path_);
    const std::string space_id = store.Load(kNow).spaces[0].id;
    WriteSplitTabs(store, space_id, split.id, &split);
    // One pane's row goes; its split row still names it.
    sql::Statement drop(store.database_for_testing().GetUniqueStatement(
        "DELETE FROM tab_nodes WHERE id = ?"));
    drop.BindString(0, split.tab_ids[1]);
    ASSERT_TRUE(drop.Run());
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_TRUE(load.splits.empty());
  ASSERT_EQ(load.tree.nodes.size(), 1u);
  EXPECT_FALSE(load.tree.nodes[0].split_id);
  sql::Statement count(store.database_for_testing().GetUniqueStatement(
      "SELECT COUNT(*) FROM tab_splits"));
  ASSERT_TRUE(count.Step());
  EXPECT_EQ(count.ColumnInt(0), 0);
}

TEST_F(CluStoreTest, ArchiveAfterHoursIsReadBack) {
  {
    CluStore store(path_);
    store.Load(kNow);
    ASSERT_TRUE(store.SetSetting("tabs.archiveAfterHours", "168", kNow));
  }
  CluStore store(path_);
  EXPECT_EQ(store.Load(kNow).archive_after_hours, 168);
}

// The favorites whose unread badge is off come back; junk entries are skipped.
TEST_F(CluStoreTest, UnreadBadgeOffIsReadBackWithoutJunk) {
  {
    CluStore store(path_);
    store.Load(kNow);
    ASSERT_TRUE(store.SetSetting(
        kUnreadBadgeOffKey,
        base::StrCat({"[\"fav-1\", 7, null, \"\", \"", std::string(65, 'x'),
                      "\", \"fav-2\"]"}),
        kNow));
  }
  {
    CluStore store(path_);
    EXPECT_EQ(store.Load(kNow).unread_badge_off,
              (std::vector<std::string>{"fav-1", "fav-2"}));
    ASSERT_TRUE(store.SetSetting(kUnreadBadgeOffKey, "{\"not\": \"a list\"}",
                                 kNow));
  }
  CluStore store(path_);
  EXPECT_TRUE(store.Load(kNow).unread_badge_off.empty());
}

TEST_F(CluStoreTest, AnUnopenableFileKeepsRowsInMemory) {
  // A directory where the file should be.
  ASSERT_TRUE(base::CreateDirectory(path_));
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_FALSE(load.persistent);
  EXPECT_EQ(load.spaces.size(), 1u);
}

}  // namespace
}  // namespace clu

namespace clu {
namespace {

// Clear browsing data's "Archived tabs" box clears by range; the import map survives a reopen.
TEST_F(CluStoreTest, ArchiveClearsOnlyRowsInsideTheRange) {
  CluStore store(path_);
  store.Load(kNow);
  store.AddArchive({Snapshot("https://old.test/")}, ArchiveReason::kClose,
                   kNow - 10 * kDay);
  store.AddArchive({Snapshot("https://recent.test/")}, ArchiveReason::kClose,
                   kNow - 2 * 60 * 60 * 1000);
  store.AddArchive({Snapshot("https://now.test/")}, ArchiveReason::kAuto,
                   kNow - 1000);
  // The last hour: only the newest row.
  EXPECT_EQ(store.RemoveArchiveBetween(kNow - 60 * 60 * 1000, kNow + 1), 1);
  // An empty or reversed range removes nothing.
  EXPECT_EQ(store.RemoveArchiveBetween(kNow, kNow), 0);
  EXPECT_EQ(store.RemoveArchiveBetween(kNow, kNow - kDay), 0);
  ArchivePage page = store.ListArchive("", "", 100);
  ASSERT_EQ(page.rows.size(), 2u);
  // All time.
  EXPECT_EQ(store.RemoveArchiveBetween(0, kNow + 1), 2);
  EXPECT_TRUE(store.ListArchive("", "", 100).rows.empty());
}

TEST_F(CluStoreTest, TheImportMapSurvivesAReopen) {
  {
    CluStore store(path_);
    store.Load(kNow);
    EXPECT_TRUE(store.PutImportMap("chrome", {{"Default/guid:a", "id-a"},
                                              {"Default/guid:b", "id-b"}}));
    EXPECT_FALSE(store.PutImportMap("chrome", {}));
    // A key maps to its latest id.
    EXPECT_TRUE(store.PutImportMap("chrome", {{"Default/guid:b", "id-b2"}}));
  }
  CluStore store(path_);
  store.Load(kNow);
  const std::map<std::string, std::string> got = store.GetImportMap(
      "chrome", {"Default/guid:a", "Default/guid:b", "Default/guid:c"});
  EXPECT_EQ(got, (std::map<std::string, std::string>{{"Default/guid:a", "id-a"},
                                                     {"Default/guid:b", "id-b2"}}));
  // Sources are kept apart.
  EXPECT_TRUE(store.GetImportMap("sidebar", {"Default/guid:a"}).empty());
}

}  // namespace
}  // namespace clu

namespace clu {
namespace {

// A damaged clu.db moves aside and the backup comes back, or Clu starts fresh; a good file is backed up at most once
// a day.
TEST_F(CluStoreTest, ADamagedFileMovesAsideAndStartsFresh) {
  ASSERT_TRUE(base::CreateDirectory(path_.DirName()));
  ASSERT_TRUE(base::WriteFile(path_, "these bytes are not a database at all"));
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_TRUE(load.persistent);
  EXPECT_EQ(load.recovered, "fresh");
  ASSERT_EQ(load.spaces.size(), 1u);
  EXPECT_TRUE(base::PathExists(base::FilePath(
      path_.value() + ".corrupt-" + base::NumberToString(kNow))));
  // The fresh file is the one now in place. It is no backup of anything yet.
  EXPECT_TRUE(base::PathExists(path_));
  EXPECT_FALSE(base::PathExists(base::FilePath(path_.value() + ".bak")));
}

TEST_F(CluStoreTest, ADamagedFileComesBackFromTheBackup) {
  std::string kept_id;
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_EQ(load.recovered, std::nullopt);
    StoreWrite write;
    TabNode node;
    node.id = Id();
    kept_id = node.id;
    node.space_id = load.spaces[0].id;
    node.section = Section::kToday;
    node.url = "https://kept.test/";
    node.title = "Kept";
    node.last_active_at = kNow;
    write.upserts.push_back(node);
    ASSERT_TRUE(store.Write(std::move(write)));
  }
  // A backup of the file with the row (the one Load made held no row yet).
  ASSERT_TRUE(base::CopyFile(path_, base::FilePath(path_.value() + ".bak")));
  ASSERT_TRUE(base::WriteFile(path_, std::string(4096, '\x7f')));
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow + kDay);
  EXPECT_EQ(load.recovered, "backup");
  ASSERT_EQ(load.tree.nodes.size(), 1u);
  EXPECT_EQ(load.tree.nodes[0].id, kept_id);
}

TEST_F(CluStoreTest, AGoodFileIsBackedUpAtMostOnceADay) {
  {
    CluStore store(path_);
    EXPECT_EQ(store.Load(kNow).recovered, std::nullopt);
  }
  const base::FilePath backup(path_.value() + ".bak");
  ASSERT_TRUE(base::PathExists(backup));
  // An hour old: the next launch copies nothing.
  const base::Time recent = base::Time::Now() - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(backup, recent, recent));
  base::File::Info touched;
  ASSERT_TRUE(base::GetFileInfo(backup, &touched));
  {
    CluStore store(path_);
    store.Load(base::Time::Now().InMillisecondsSinceUnixEpoch());
  }
  base::File::Info after;
  ASSERT_TRUE(base::GetFileInfo(backup, &after));
  EXPECT_EQ(after.last_modified, touched.last_modified);
  // Two days old: it is copied again.
  const base::Time old = base::Time::Now() - base::Days(2);
  ASSERT_TRUE(base::TouchFile(backup, old, old));
  {
    CluStore store(path_);
    store.Load(base::Time::Now().InMillisecondsSinceUnixEpoch());
  }
  ASSERT_TRUE(base::GetFileInfo(backup, &after));
  EXPECT_GT(after.last_modified, old + base::Days(1));
}

// A clu.db written before tab groups and containers (the version 1 tables as they shipped) keeps its rows, gets the new
// columns, and holds a group, a container and an archived container tab from then on.
TEST_F(CluStoreTest, AnOlderFileGetsTheGroupAndContainerColumnsAndKeepsItsRows) {
  const std::string space_id = Id();
  const std::string tab_id = Id();
  const std::string archived_id = Id();
  ASSERT_TRUE(base::CreateDirectory(path_.DirName()));
  {
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(path_));
    sql::MetaTable meta;
    ASSERT_TRUE(meta.Init(&db, 1, 1));
    ASSERT_TRUE(db.Execute(
        "CREATE TABLE spaces (id TEXT PRIMARY KEY, name TEXT, icon_kind TEXT, "
        "icon_value TEXT, color TEXT, position INTEGER, created_at INTEGER, "
        "updated_at INTEGER)"));
    ASSERT_TRUE(db.Execute(
        "CREATE TABLE tab_nodes (id TEXT PRIMARY KEY, space_id TEXT, section "
        "TEXT, kind TEXT, parent_id TEXT, position INTEGER, url TEXT, "
        "pinned_url TEXT, title TEXT, title_override TEXT, muted INTEGER, "
        "collapsed INTEGER, split_id TEXT, nav_state TEXT, last_active_at "
        "INTEGER, created_at INTEGER, custom_icon TEXT)"));
    ASSERT_TRUE(db.Execute(
        "CREATE TABLE archived_tabs (id TEXT PRIMARY KEY, space_id TEXT, title "
        "TEXT, url TEXT, nav_state TEXT, reason TEXT, group_id TEXT, "
        "archived_at INTEGER)"));
    sql::Statement space(db.GetUniqueStatement(
        "INSERT INTO spaces VALUES (?, 'Home', 'letter', NULL, 'blue', 0, 1, "
        "1)"));
    space.BindString(0, space_id);
    ASSERT_TRUE(space.Run());
    sql::Statement tab(db.GetUniqueStatement(
        "INSERT INTO tab_nodes VALUES (?, ?, 'today', 'tab', NULL, 0, "
        "'https://a.test/', NULL, 'A', NULL, 0, 0, NULL, NULL, 1, 1, NULL)"));
    tab.BindString(0, tab_id);
    tab.BindString(1, space_id);
    ASSERT_TRUE(tab.Run());
    sql::Statement archived(db.GetUniqueStatement(
        "INSERT INTO archived_tabs VALUES (?, ?, 'B', 'https://b.test/', NULL, "
        "'close', NULL, 1)"));
    archived.BindString(0, archived_id);
    archived.BindString(1, space_id);
    ASSERT_TRUE(archived.Run());
  }
  const std::string container = Id();
  TabGroup group;
  group.id = Id();
  group.space_id = space_id;
  group.name = "Trip";
  group.color = "purple";
  group.collapsed = true;
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_EQ(load.recovered, std::nullopt);
    ASSERT_EQ(load.tree.nodes.size(), 1u);
    EXPECT_EQ(load.tree.nodes[0].id, tab_id);
    EXPECT_EQ(load.tree.nodes[0].group_id, "");
    EXPECT_EQ(load.tree.nodes[0].container_id, "");
    const std::vector<ArchiveRow> old = store.GetArchive({archived_id});
    ASSERT_EQ(old.size(), 1u);
    EXPECT_EQ(old[0].container_id, "");

    StoreWrite write;
    TabNode node = load.tree.nodes[0];
    node.group_id = group.id;
    node.container_id = container;
    write.upserts.push_back(node);
    write.group_upserts.push_back(group);
    ASSERT_TRUE(store.Write(std::move(write)));
    ArchiveSnapshot snap = Snapshot("https://c.test/", "C");
    snap.container_id = container;
    ASSERT_EQ(store.AddArchive({snap}, ArchiveReason::kClose, kNow).size(), 1u);
    EXPECT_EQ(store.GetArchive({snap.archive_id})[0].container_id, container);
    ASSERT_TRUE(store.SetSetting(kContainersKey, "{\"list\":[]}", kNow));
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.tree.nodes.size(), 1u);
  EXPECT_TRUE(load.tree.kinds.empty());
  EXPECT_EQ(load.tree.nodes[0].group_id, group.id);
  EXPECT_EQ(load.tree.nodes[0].container_id, container);
  ASSERT_EQ(load.groups.size(), 1u);
  EXPECT_EQ(load.groups[0].name, "Trip");
  EXPECT_EQ(load.groups[0].color, "purple");
  EXPECT_TRUE(load.groups[0].collapsed);
  EXPECT_EQ(load.containers_json, "{\"list\":[]}");
}

// A file that came back empty while Rio ran gets every row again, its groups included, and none it no longer has.
TEST_F(CluStoreTest, AWriteOfEverythingReplacesTheGroupsToo) {
  CluStore store(path_);
  // The browser stores the spaces; a load alone does not.
  const std::vector<SpaceRow> spaces = store.Load(kNow).spaces;
  ASSERT_TRUE(store.ReplaceSpaces(spaces, kNow));
  const std::string space_id = spaces[0].id;
  TabGroup old_group;
  old_group.id = Id();
  old_group.space_id = space_id;
  old_group.name = "Old";
  old_group.color = "red";
  TabGroup group = old_group;
  group.id = Id();
  group.name = "New";
  StoreWrite first;
  first.group_upserts.push_back(old_group);
  EXPECT_FALSE(first.empty());
  ASSERT_TRUE(store.Write(std::move(first)));
  StoreWrite all;
  all.replace_tabs = true;
  all.group_upserts.push_back(group);
  ASSERT_TRUE(store.Write(std::move(all)));
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.groups.size(), 1u);
  EXPECT_EQ(load.groups[0].name, "New");
}

TEST_F(CluStoreTest, JunkGroupRowsAreMendedOrSkipped) {
  CluStore store(path_);
  // The browser stores the spaces; a load alone does not.
  const std::vector<SpaceRow> spaces = store.Load(kNow).spaces;
  ASSERT_TRUE(store.ReplaceSpaces(spaces, kNow));
  const std::string space_id = spaces[0].id;
  sql::Statement junk(store.database_for_testing().GetUniqueStatement(
      "INSERT INTO tab_groups VALUES (?, ?, NULL, 'chartreuse', 'x'), ('junk', "
      "?, 'A', 'red', 0), (?, 'nowhere', 'B', 'red', 0)"));
  junk.BindString(0, Id());
  junk.BindString(1, space_id);
  junk.BindString(2, space_id);
  junk.BindString(3, Id());
  ASSERT_TRUE(junk.Run());
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.groups.size(), 1u);
  EXPECT_EQ(load.groups[0].name, "Group");
  EXPECT_EQ(load.groups[0].color, "grey");
  EXPECT_FALSE(load.groups[0].collapsed);
}

}  // namespace
}  // namespace clu

namespace clu {
namespace {

// Versions, migrations and backups: a file is never erased for its version, a migration is copied first and rolls back
// whole, a newer Rio's file is left byte for byte, and an empty file never replaces a backup with rows.
class CluStoreVersionTest : public CluStoreTest {
 protected:
  // A file as version 1 Rio left it: its schema, one space with a pinned folder and a tab in it, an archived tab.
  void WriteVersionOne() {
    ASSERT_TRUE(base::CreateDirectory(path_.DirName()));
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(path_));
    sql::MetaTable meta;
    ASSERT_TRUE(meta.Init(&db, 1, 1));
    for (base::cstring_view sql : {
             base::cstring_view(
                 "CREATE TABLE spaces (id TEXT PRIMARY KEY, name TEXT, "
                 "icon_kind TEXT, icon_value TEXT, color TEXT, position "
                 "INTEGER, created_at INTEGER, updated_at INTEGER)"),
             base::cstring_view(
                 "CREATE TABLE tab_nodes (id TEXT PRIMARY KEY, space_id TEXT, "
                 "section TEXT, kind TEXT, parent_id TEXT, position INTEGER, "
                 "url TEXT, pinned_url TEXT, title TEXT, title_override TEXT, "
                 "muted INTEGER, collapsed INTEGER, split_id TEXT, nav_state "
                 "TEXT, last_active_at INTEGER, created_at INTEGER, "
                 "custom_icon TEXT)"),
             base::cstring_view(
                 "CREATE TABLE space_tab_state (space_id TEXT PRIMARY KEY, "
                 "active_tab_id TEXT, pinned_collapsed INTEGER)"),
             base::cstring_view(
                 "CREATE TABLE tab_splits (id TEXT PRIMARY KEY, space_id "
                 "TEXT, layout TEXT, focused_tab_id TEXT, created_at INTEGER, "
                 "updated_at INTEGER)"),
             base::cstring_view(
                 "CREATE TABLE archived_tabs (id TEXT PRIMARY KEY, space_id "
                 "TEXT, title TEXT, url TEXT, nav_state TEXT, reason TEXT, "
                 "group_id TEXT, archived_at INTEGER)"),
             base::cstring_view(
                 "CREATE TABLE settings (key TEXT PRIMARY KEY, value_json "
                 "TEXT, updated_at INTEGER)"),
             base::cstring_view(
                 "INSERT INTO spaces VALUES ("
                 "'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1', 'Work', 'letter', "
                 "NULL, 'teal', 0, 5, 5)"),
             base::cstring_view(
                 "INSERT INTO tab_nodes (id, space_id, section, kind, "
                 "position, title_override) VALUES ("
                 "'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa2', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1', 'pinned', 'folder', "
                 "0, 'Plans')"),
             base::cstring_view(
                 "INSERT INTO tab_nodes (id, space_id, section, kind, "
                 "parent_id, position, url, pinned_url, title) VALUES ("
                 "'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa3', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1', 'pinned', 'tab', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa2', 0, "
                 "'https://kept.test/', 'https://kept.test/', 'Kept')"),
             base::cstring_view(
                 "INSERT INTO archived_tabs (id, url, reason, archived_at) "
                 "VALUES ('aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa4', "
                 "'https://old.test/', 'close', 7)"),
         }) {
      ASSERT_TRUE(db.Execute(sql));
    }
  }

  // The file says a newer Rio made it, one whose rows Rio `compatible` can still read.
  void MakeNewer(int compatible) {
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(path_));
    sql::MetaTable meta;
    ASSERT_TRUE(meta.Init(&db, 1, 1));
    ASSERT_TRUE(meta.SetVersionNumber(kCluStoreVersion + 1));
    ASSERT_TRUE(meta.SetCompatibleVersionNumber(compatible));
  }

  static void ExpectVersionOneRows(const StoreLoad& load) {
    ASSERT_EQ(load.spaces.size(), 1u);
    EXPECT_EQ(load.spaces[0].name, "Work");
    ASSERT_EQ(load.tree.nodes.size(), 2u);
    int in_folder = 0;
    for (const TabNode& node : load.tree.nodes) {
      EXPECT_EQ(node.section, Section::kPinned);
      in_folder += node.parent_id.empty() ? 0 : 1;
    }
    EXPECT_EQ(in_folder, 1);
  }

  std::string Bytes(const base::FilePath& file) {
    std::string bytes;
    EXPECT_TRUE(base::ReadFileToString(file, &bytes));
    return bytes;
  }

  base::FilePath Beside(const std::string& ext) {
    return base::FilePath(path_.value() + ext);
  }

  // One Today row in the store, so its file has something to lose.
  void AddRow(CluStore& store, const std::string& space_id) {
    TabNode node;
    node.id = Id();
    node.space_id = space_id;
    node.url = "https://row.test/";
    node.title = "Row";
    StoreWrite write;
    write.upserts.push_back(node);
    ASSERT_TRUE(store.Write(std::move(write)));
  }
};

TEST_F(CluStoreVersionTest, AVersionOneFileMigratesWithEveryRowAndACopyFirst) {
  WriteVersionOne();
  const std::string before = Bytes(path_);
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_TRUE(load.persistent);
    EXPECT_EQ(load.recovered, std::nullopt);
    ExpectVersionOneRows(load);
    EXPECT_EQ(store.ListArchive("", "", 10).rows.size(), 1u);
    EXPECT_TRUE(store.database_for_testing().DoesColumnExist("archived_tabs",
                                                             "parent_id"));
  }
  EXPECT_EQ(Bytes(Beside(".v1")), before);
  // The next launch has nothing to migrate, and a version 1 Rio may still use the file.
  CluStore store(path_);
  ExpectVersionOneRows(store.Load(kNow + 1));
  EXPECT_FALSE(base::PathExists(
      Beside(".v1-" + base::NumberToString(kNow + 1))));
  sql::Statement s(store.database_for_testing().GetUniqueStatement(
      "SELECT value FROM meta WHERE key = 'last_compatible_version'"));
  ASSERT_TRUE(s.Step());
  EXPECT_EQ(s.ColumnInt(0), 1);
}

TEST_F(CluStoreVersionTest, AMigrationThatFailsLeavesTheFileAndSavesNothing) {
  WriteVersionOne();
  {
    CluStore store(path_);
    store.SetFailMigrationForTesting(true);
    const StoreLoad load = store.Load(kNow);
    EXPECT_FALSE(load.persistent);
    EXPECT_EQ(load.recovered, "unsaved");
    ExpectVersionOneRows(load);
    AddRow(store, load.spaces[0].id);
    EXPECT_FALSE(store.ReplaceSpaces({}, kNow));
    EXPECT_FALSE(store.database_for_testing().DoesColumnExist("archived_tabs",
                                                              "parent_id"));
  }
  // The next launch migrates what was left, without the row of the session that saved nothing.
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow + 1);
  EXPECT_TRUE(load.persistent);
  ExpectVersionOneRows(load);
}

TEST_F(CluStoreVersionTest, WithoutACopyThereIsNoMigration) {
  WriteVersionOne();
  // Something in the way of the copy, as a full disk would be.
  ASSERT_TRUE(base::CreateDirectory(Beside(".v1.tmp")));
  const std::string before = Bytes(path_);
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_FALSE(load.persistent);
    EXPECT_EQ(load.recovered, "unsaved");
    ExpectVersionOneRows(load);
  }
  EXPECT_EQ(Bytes(path_), before);
}

TEST_F(CluStoreVersionTest, ANewerRiosFileShowsItsRowsAndIsNeverWritten) {
  WriteVersionOne();
  {
    // A newer Rio took the steps this one knows, too: the columns are there.
    CluStore store(path_);
    ASSERT_TRUE(store.Load(kNow).persistent);
  }
  ASSERT_TRUE(base::DeleteFile(Beside(".bak")));
  MakeNewer(/*compatible=*/1);
  const std::string before = Bytes(path_);
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_FALSE(load.persistent);
    EXPECT_EQ(load.recovered, "newer");
    ExpectVersionOneRows(load);
    AddRow(store, load.spaces[0].id);
    EXPECT_FALSE(store.ReplaceSpaces({load.spaces[0]}, kNow));
    EXPECT_FALSE(store.SetSetting("a", "1", kNow));
    EXPECT_FALSE(store.PutImportMap("chrome", {{"a", "b"}}));
    EXPECT_EQ(store.Prune(kNow), 0);
    EXPECT_FALSE(store.BackUpIfDue(kNow));
    // SQLite refuses too.
    EXPECT_FALSE(
        store.database_for_testing().Execute("DELETE FROM tab_nodes"));
  }
  EXPECT_EQ(Bytes(path_), before);
  EXPECT_FALSE(base::PathExists(Beside(".bak")));
}

TEST_F(CluStoreVersionTest, ANewerRiosFileThisOneCannotReadStaysWhereItIs) {
  WriteVersionOne();
  MakeNewer(/*compatible=*/kCluStoreVersion + 1);
  const std::string before = Bytes(path_);
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    EXPECT_FALSE(load.persistent);
    EXPECT_EQ(load.recovered, "newer");
    ASSERT_EQ(load.spaces.size(), 1u);
    EXPECT_EQ(load.spaces[0].name, kDefaultSpaceName);
    EXPECT_TRUE(load.tree.nodes.empty());
    AddRow(store, load.spaces[0].id);
  }
  EXPECT_EQ(Bytes(path_), before);
}

TEST_F(CluStoreVersionTest, AnEmptyFileNeverTakesTheBackupsPlace) {
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    AddRow(store, load.spaces[0].id);
  }
  ASSERT_TRUE(base::CopyFile(path_, Beside(".bak")));
  const std::string good = Bytes(Beside(".bak"));
  const base::Time old = base::Time::Now() - base::Days(3);
  ASSERT_TRUE(base::TouchFile(Beside(".bak"), old, old));
  const int64_t now = base::Time::Now().InMillisecondsSinceUnixEpoch();
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  // Load() backed the file up, rows and all; now it is emptied and the backup is old again.
  ASSERT_TRUE(base::TouchFile(Beside(".bak"), old, old));
  ASSERT_TRUE(
      store.database_for_testing().Execute("DELETE FROM tab_nodes"));
  EXPECT_FALSE(store.BackUpIfDue(now));
  EXPECT_EQ(Bytes(Beside(".bak.2")), good);
  // With a row in it, it is worth a backup again.
  AddRow(store, load.spaces[0].id);
  EXPECT_TRUE(store.BackUpIfDue(now));
  EXPECT_FALSE(store.BackUpIfDue(now));
}

TEST_F(CluStoreVersionTest, TheLastThreeBackupsAreKept) {
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  const base::Time old = base::Time::Now() - base::Days(2);
  const int64_t now = base::Time::Now().InMillisecondsSinceUnixEpoch();
  for (int i = 0; i < 4; ++i) {
    AddRow(store, load.spaces[0].id);
    ASSERT_TRUE(base::TouchFile(Beside(".bak"), old, old));
    ASSERT_TRUE(store.BackUpIfDue(now));
  }
  // Each has one row fewer than the one after it.
  int64_t rows = 4;
  for (const char* ext : {".bak", ".bak.2", ".bak.3"}) {
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(Beside(ext)));
    sql::Statement s(db.GetUniqueStatement("SELECT COUNT(*) FROM tab_nodes"));
    ASSERT_TRUE(s.Step());
    EXPECT_EQ(s.ColumnInt64(0), rows--);
  }
}

// The copy a quit leaves is newer than the daily one, so a file damaged before the next launch comes back whole.
TEST_F(CluStoreVersionTest, TheCopyFromTheLastQuitComesBackFirst) {
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    // The launch's daily copy has no row yet.
    AddRow(store, load.spaces[0].id);
    EXPECT_FALSE(base::PathExists(Beside(".bak.quit")));
    EXPECT_TRUE(store.BackUpAtQuit());
    // Nothing changed since.
    EXPECT_FALSE(store.BackUpAtQuit());
  }
  const base::Time old = base::Time::Now() - base::Hours(3);
  if (base::PathExists(Beside(".bak"))) {
    ASSERT_TRUE(base::TouchFile(Beside(".bak"), old, old));
  }
  ASSERT_TRUE(base::WriteFile(path_, std::string(4096, '\x7f')));
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_EQ(load.recovered, "backup");
  EXPECT_EQ(load.tree.nodes.size(), 1u);
}

// The newest backup is damaged too: the one before it comes back.
TEST_F(CluStoreVersionTest, ADamagedBackupFallsBackToTheOneBeforeIt) {
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    AddRow(store, load.spaces[0].id);
  }
  ASSERT_TRUE(base::CopyFile(path_, Beside(".bak.2")));
  ASSERT_TRUE(base::WriteFile(Beside(".bak"), std::string(4096, '\x7f')));
  ASSERT_TRUE(base::WriteFile(path_, std::string(4096, '\x7f')));
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_EQ(load.recovered, "backup");
  EXPECT_EQ(load.tree.nodes.size(), 1u);
}

// SQLite finds the file damaged while Rio runs: the next write opens it again as a launch would, and says that nothing
// of it is there, so the model writes everything it has.
TEST_F(CluStoreVersionTest, AFileThatGoesBadIsOpenedAgainAtTheNextWrite) {
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  AddRow(store, load.spaces[0].id);
  ASSERT_TRUE(base::CopyFile(path_, Beside(".bak")));
  store.PoisonForTesting();
  ASSERT_TRUE(base::WriteFile(path_, std::string(4096, '\x7f')));

  TabNode node;
  node.id = Id();
  node.space_id = load.spaces[0].id;
  node.url = "https://now.test/";
  StoreWrite change;
  change.upserts.push_back(node);
  EXPECT_EQ(store.WriteOrReopen(std::move(change), kNow),
            StoreWriteResult::kReopened);
  EXPECT_TRUE(base::PathExists(
      Beside(".corrupt-" + base::NumberToString(kNow))));
  StoreWrite all;
  all.replace_tabs = true;
  all.upserts.push_back(node);
  EXPECT_EQ(store.WriteOrReopen(std::move(all), kNow),
            StoreWriteResult::kWritten);
  // Only what is open now, not the backup's row as well.
  sql::Statement s(store.database_for_testing().GetUniqueStatement(
      "SELECT url FROM tab_nodes"));
  ASSERT_TRUE(s.Step());
  EXPECT_EQ(s.ColumnString(0), "https://now.test/");
  EXPECT_FALSE(s.Step());
}

// A statement this file cannot run is not a damaged file: the next write lands in the same file.
TEST_F(CluStoreVersionTest, AStatementThatFailsCostsNoOtherWrite) {
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_FALSE(
      store.database_for_testing().Execute("DELETE FROM no_such_table"));
  TabNode node;
  node.id = Id();
  node.space_id = load.spaces[0].id;
  node.url = "https://now.test/";
  StoreWrite change;
  change.upserts.push_back(node);
  EXPECT_EQ(store.WriteOrReopen(std::move(change), kNow),
            StoreWriteResult::kWritten);
  EXPECT_FALSE(base::PathExists(
      Beside(".corrupt-" + base::NumberToString(kNow))));
}

// The same error from a file that is damaged: the quick check finds it, and the file is opened again.
TEST_F(CluStoreVersionTest, AStatementThatFailsInADamagedFileOpensItAgain) {
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  sql::Database& db = store.database_for_testing();
  ASSERT_TRUE(db.Execute("CREATE TABLE odd (x INTEGER CHECK (x > 0))"));
  ASSERT_TRUE(db.Execute("PRAGMA ignore_check_constraints = 1"));
  ASSERT_TRUE(db.Execute("INSERT INTO odd VALUES (-1)"));
  ASSERT_TRUE(db.Execute("PRAGMA ignore_check_constraints = 0"));
  EXPECT_FALSE(db.Execute("DELETE FROM no_such_table"));
  TabNode node;
  node.id = Id();
  node.space_id = load.spaces[0].id;
  node.url = "https://now.test/";
  StoreWrite change;
  change.upserts.push_back(node);
  EXPECT_EQ(store.WriteOrReopen(std::move(change), kNow),
            StoreWriteResult::kReopened);
  EXPECT_TRUE(base::PathExists(
      Beside(".corrupt-" + base::NumberToString(kNow))));
}

// No backup could be read: each keeps its bytes under another name, so the fresh file's backups never replace one.
TEST_F(CluStoreVersionTest, AFreshStartKeepsTheBackupsItCouldNotRead) {
  ASSERT_TRUE(base::CreateDirectory(path_.DirName()));
  ASSERT_TRUE(base::WriteFile(path_, std::string(4096, '\x7f')));
  ASSERT_TRUE(base::WriteFile(Beside(".bak"), std::string(4096, '\x7e')));
  CluStore store(path_);
  EXPECT_EQ(store.Load(kNow).recovered, "fresh");
  EXPECT_FALSE(base::PathExists(Beside(".bak")));
  EXPECT_EQ(Bytes(Beside(".bak-" + base::NumberToString(kNow))),
            std::string(4096, '\x7e'));
}

// A crash between moving the damaged file aside and copying the backup back leaves no file at all.
TEST_F(CluStoreVersionTest, AMissingFileComesBackFromTheBackup) {
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    AddRow(store, load.spaces[0].id);
  }
  ASSERT_TRUE(base::Move(path_, Beside(".bak")));
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  EXPECT_EQ(load.recovered, "backup");
  EXPECT_EQ(load.tree.nodes.size(), 1u);
}

// The spaces table cannot be read, or lost a space: its rows stay in their folder in their space, on disk too.
TEST_F(CluStoreVersionTest, RowsOfASpaceTheTableLacksKeepTheirSpace) {
  WriteVersionOne();
  const std::string work = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1";
  const std::string other = Id();
  {
    CluStore store(path_);
    store.Load(kNow);
    // The mirror names another space only, as after a write of it that failed.
    ASSERT_TRUE(store.database_for_testing().Execute("DELETE FROM spaces"));
    SpaceRow row;
    row.id = other;
    row.name = "Home";
    ASSERT_TRUE(store.ReplaceSpaces({row}, kNow));
  }
  {
    CluStore store(path_);
    const StoreLoad load = store.Load(kNow);
    ASSERT_EQ(load.spaces.size(), 2u);
    EXPECT_EQ(load.spaces[0].id, other);
    EXPECT_EQ(load.spaces[1].id, work);
    EXPECT_FALSE(load.tree.kinds.contains("unknown-space"));
    for (const TabNode& node : load.tree.nodes) {
      EXPECT_EQ(node.space_id, work);
    }
    // A spaces table with no `position` fails to prepare: a read that failed.
    ASSERT_TRUE(store.database_for_testing().Execute("DROP TABLE spaces"));
    ASSERT_TRUE(store.database_for_testing().Execute(
        "CREATE TABLE spaces (id TEXT PRIMARY KEY)"));
  }
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  ASSERT_EQ(load.spaces.size(), 1u);
  EXPECT_EQ(load.spaces[0].id, work);
  ASSERT_EQ(load.tree.nodes.size(), 2u);
  // The read that failed costs only itself: the store goes on with the file.
  sql::Statement s(store.database_for_testing().GetUniqueStatement(
      "SELECT COUNT(*) FROM tab_nodes WHERE parent_id IS NOT NULL"));
  ASSERT_TRUE(s.Step());
  EXPECT_EQ(s.ColumnInt(0), 1);
}

// A new profile's "Home" is not in the file until Clu makes it a space, so nothing adopts it by mistake.
TEST_F(CluStoreVersionTest, TheDefaultSpaceIsNotStoredByTheLoad) {
  CluStore store(path_);
  ASSERT_EQ(store.Load(kNow).spaces.size(), 1u);
  sql::Statement s(store.database_for_testing().GetUniqueStatement(
      "SELECT COUNT(*) FROM spaces"));
  ASSERT_TRUE(s.Step());
  EXPECT_EQ(s.ColumnInt(0), 0);
}

TEST_F(CluStoreVersionTest, AMirrorWriteKeepsWhenASpaceWasMadeAndWhatStillHasRows) {
  WriteVersionOne();
  CluStore store(path_);
  const StoreLoad load = store.Load(kNow);
  SpaceRow work = load.spaces[0];
  work.name = "Renamed";
  SpaceRow second;
  second.id = Id();
  second.name = "Second";
  ASSERT_TRUE(store.ReplaceSpaces({second, work}, kNow));
  auto stored = [&](const std::string& id) -> std::pair<std::string, int64_t> {
    sql::Statement s(store.database_for_testing().GetUniqueStatement(
        "SELECT name, created_at FROM spaces WHERE id = ?"));
    s.BindString(0, id);
    return s.Step() ? std::make_pair(s.ColumnString(0), s.ColumnInt64(1))
                    : std::make_pair(std::string(), int64_t{-1});
  };
  EXPECT_EQ(stored(work.id), std::make_pair(std::string("Renamed"), int64_t{5}));
  // Work leaves with its rows still here, the second one with none.
  SpaceRow third;
  third.id = Id();
  third.name = "Third";
  ASSERT_TRUE(store.ReplaceSpaces({third}, kNow));
  EXPECT_EQ(stored(work.id).first, "Renamed");
  EXPECT_EQ(stored(second.id).first, "");
  EXPECT_EQ(stored(third.id).first, "Third");
}

}  // namespace
}  // namespace clu
