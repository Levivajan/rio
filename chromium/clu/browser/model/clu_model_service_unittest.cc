// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_model_service.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "clu/browser/model/clu_store.h"
#include "sql/database.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

// The model service at its own layer: close and next-active,
// the closed stack and its archive fallback, Clear with Undo, the auto-archive sweep on an injected base::Clock, the
// archive restore that refuses a script URL, persistence across a reload. Windows are a fake WindowLink without
// pages; clu_browsertests runs the same paths with real pages.
namespace clu {
namespace {

constexpr base::TimeDelta kHour = base::Hours(1);

class FakeWindow : public CluModelService::WindowLink {
 public:
  explicit FakeWindow(std::string space_id) : space_id_(std::move(space_id)) {}

  // CluModelService::WindowLink:
  const std::string& LinkWindowId() override { return id_; }
  std::string LinkSpaceId() override { return space_id_; }
  std::string LinkActiveNodeId() override { return active_; }
  std::vector<std::string> LinkMru() override { return mru_; }
  content::WebContents* LinkContents(std::string_view node_id) override {
    return nullptr;
  }
  void LinkEachContents(
      base::FunctionRef<void(std::string_view, content::WebContents*)> each)
      override {}
  void LinkActivate(const std::optional<std::string>& node_id) override {
    active_ = node_id.value_or(std::string());
    activations_.push_back(active_);
  }
  void LinkDropPage(const std::string& node_id) override {
    dropped_.push_back(node_id);
  }
  void LinkReloadRow(const std::string& node_id) override {
    reloaded_.push_back(node_id);
  }
  void LinkContainerRemoved(const std::string& container_id) override {
    removed_containers_.push_back(container_id);
  }
  void LinkRowsRemoved(const std::vector<std::string>& ids) override {}
  void LinkToast(const std::string& text,
                 const std::optional<std::string>& undo_command) override {
    toasts_.push_back(text);
    undo_ = undo_command;
  }
  void LinkDataNotice(const std::string& text) override {
    LinkToast(text, std::nullopt);
  }
  bool LinkUserPresent() override { return present_; }
  void LinkNotice(const std::string& text) override {
    notices_.push_back(text);
  }
  void LinkDropToasts(const std::string& command) override {
    if (undo_ == command) {
      undo_.reset();
    }
  }

  void LinkShowSpace(const std::string& space_id) override {
    space_id_ = space_id;
  }

  std::string id_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
  std::string space_id_;
  std::string active_;
  std::vector<std::string> mru_;
  std::vector<std::string> activations_;
  std::vector<std::string> dropped_;
  std::vector<std::string> reloaded_;
  std::vector<std::string> removed_containers_;
  std::vector<std::string> toasts_;
  std::vector<std::string> notices_;
  bool present_ = false;
  std::optional<std::string> undo_;
};

class CluModelServiceTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(dir_.CreateUniqueTempDir());
    path_ = dir_.GetPath().AppendASCII("Clu").AppendASCII("clu.db");
    clock_.SetNow(base::Time::Now());
    Start();
  }

  void TearDown() override { Stop(); }

  void Start() {
    model_ = std::make_unique<CluModelService>(
        path_, &clock_, task_environment_.GetMockTickClock());
    base::RunLoop loop;
    model_->WhenLoaded(loop.QuitClosure());
    loop.Run();
    window_ = std::make_unique<FakeWindow>(model_->default_space_id());
    model_->AddWindow(window_.get());
  }

  void Stop() {
    if (!model_) {
      return;
    }
    model_->RemoveWindow(window_.get());
    model_->Shutdown();
    model_.reset();
    task_environment_.RunUntilIdle();
  }

  void Restart() {
    Stop();
    Start();
  }

  const std::string& space() { return model_->default_space_id(); }

  // Every write posted so far has landed, and its reply ran.
  void Flush() {
    base::RunLoop loop;
    model_->FlushForTesting(loop.QuitClosure());
    loop.Run();
  }

  std::string Today(const std::string& url) {
    NewTab tab;
    tab.url = url;
    auto id = model_->mutable_tree().InsertTab(tab, DropTarget::Today(space(), 0),
                                               model_->NowMs());
    EXPECT_TRUE(id.has_value());
    model_->Commit();
    return id.value_or("");
  }

  std::string Pinned(const std::string& url) {
    NewTab tab;
    tab.url = url;
    auto id = model_->mutable_tree().InsertTab(
        tab, DropTarget::Pinned(space(), "", 0), model_->NowMs());
    EXPECT_TRUE(id.has_value());
    model_->Commit();
    return id.value_or("");
  }

  ArchivePage List(const std::string& query = std::string()) {
    base::test::TestFuture<ArchivePage> page;
    model_->ListArchive(query, std::string(), 100, page.GetCallback());
    return page.Take();
  }

  bool Reopen() {
    base::test::TestFuture<bool> done;
    model_->ReopenClosed(window_.get(), done.GetCallback());
    return done.Get();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir dir_;
  base::FilePath path_;
  base::SimpleTestClock clock_;
  std::unique_ptr<CluModelService> model_;
  std::unique_ptr<FakeWindow> window_;
};

TEST_F(CluModelServiceTest, AFreshProfileHasItsHomeSpace) {
  EXPECT_TRUE(model_->loaded());
  EXPECT_TRUE(model_->persistent());
  ASSERT_EQ(model_->spaces().size(), 1u);
  EXPECT_EQ(model_->spaces()[0].name, kDefaultSpaceName);
  EXPECT_EQ(model_->profile_id().size(), 36u);
}

TEST_F(CluModelServiceTest, ClosingATodayRowArchivesItAndTheNextRowTakesItsPlace) {
  const std::string c = Today("https://c.test/");
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  window_->active_ = b;
  model_->CloseRow(b, std::nullopt);
  EXPECT_FALSE(model_->tree().Get(b));
  // The row that takes the closed row's place.
  EXPECT_EQ(window_->active_, c);
  EXPECT_EQ(window_->dropped_, std::vector<std::string>{b});
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].url, "https://b.test/");
  EXPECT_EQ(page.rows[0].reason, ArchiveReason::kClose);
  EXPECT_EQ(model_->tree().Today(space()), (std::vector<std::string>{a, c}));
}

TEST_F(CluModelServiceTest, ClosingThePinnedRowResetsItAndCmdShiftTBringsTheLastUrlBack) {
  const std::string pinned = Pinned("https://p.test/home");
  model_->mutable_tree().Mutable(pinned)->url = "https://p.test/away";
  window_->active_ = pinned;
  CluModelService::PageCapture page;
  page.url = "https://p.test/away";
  page.title = "Away";
  model_->CloseRow(pinned, page);
  ASSERT_TRUE(model_->tree().Get(pinned));
  EXPECT_EQ(model_->tree().Get(pinned)->url, "https://p.test/home");
  // No other row: the empty state.
  EXPECT_EQ(window_->active_, "");
  EXPECT_TRUE(List().rows.empty());

  ASSERT_TRUE(Reopen());
  EXPECT_EQ(window_->active_, pinned);
  const auto reopen = model_->TakeReopenOverride(pinned);
  ASSERT_TRUE(reopen);
  EXPECT_EQ(reopen->first, "https://p.test/away");
}

TEST_F(CluModelServiceTest, ReopenRestoresTheNewestCloseAtTheTopOfToday) {
  const std::string gone = Today("https://gone.test/");
  const std::string kept = Today("https://kept.test/");
  model_->CloseRow(gone, std::nullopt);
  model_->CloseRow(kept, std::nullopt);
  ASSERT_TRUE(Reopen());
  ASSERT_EQ(model_->tree().Today(space()).size(), 1u);
  EXPECT_EQ(model_->tree().Get(model_->tree().Today(space())[0])->url,
            "https://kept.test/");
  // The archive row of the reopened tab went with it.
  task_environment_.RunUntilIdle();
  ASSERT_EQ(List().rows.size(), 1u);
}

// Two quick Cmd+Shift+T presses with the closed stack empty (after a relaunch) bring back the two newest closes, not
// the newest one twice.
TEST_F(CluModelServiceTest, TwoQuickReopensAfterARestartRestoreTwoDifferentRows) {
  const std::string older = Today("https://older.test/");
  const std::string newer = Today("https://newer.test/");
  model_->CloseRow(older, std::nullopt);
  clock_.Advance(base::Seconds(1));
  model_->CloseRow(newer, std::nullopt);
  Restart();
  base::test::TestFuture<bool> first;
  base::test::TestFuture<bool> second;
  model_->ReopenClosed(window_.get(), first.GetCallback());
  model_->ReopenClosed(window_.get(), second.GetCallback());
  EXPECT_TRUE(first.Get());
  EXPECT_TRUE(second.Get());
  std::vector<std::string> urls;
  for (const std::string& id : model_->tree().Today(space())) {
    urls.push_back(model_->tree().Get(id)->url);
  }
  EXPECT_EQ(urls, (std::vector<std::string>{"https://older.test/",
                                            "https://newer.test/"}));
  EXPECT_TRUE(List().rows.empty());
}

TEST_F(CluModelServiceTest, TheSweepArchivesIdleTodayRowsAtThirteenHours) {
  const std::string idle = Today("https://idle.test/");
  const std::string active = Today("https://active.test/");
  const std::string pinned = Pinned("https://pinned.test/");
  model_->mutable_tree().Mutable(idle)->last_active_at = model_->NowMs();
  model_->mutable_tree().Mutable(active)->last_active_at = model_->NowMs();
  model_->mutable_tree().Mutable(pinned)->last_active_at = model_->NowMs();
  window_->active_ = active;
  clock_.Advance(11 * kHour);
  EXPECT_TRUE(model_->Sweep(false).empty());
  clock_.Advance(2 * kHour);
  EXPECT_EQ(model_->Sweep(false), std::vector<std::string>{idle});
  EXPECT_FALSE(model_->tree().Get(idle));
  EXPECT_TRUE(model_->tree().Get(active));
  EXPECT_TRUE(model_->tree().Get(pinned));
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].reason, ArchiveReason::kAuto);
  // Cmd+Shift+T never brings back what auto-archive took.
  EXPECT_FALSE(Reopen());
  // Released, the active row archives on the next sweep once idle.
  window_->active_.clear();
  EXPECT_EQ(model_->Sweep(false), std::vector<std::string>{active});
}

TEST_F(CluModelServiceTest, TheArchiveAfterSettingDecidesTheThreshold) {
  EXPECT_FALSE(model_->SetArchiveAfterHours(13));
  EXPECT_EQ(model_->archive_after_hours(), 12);
  ASSERT_TRUE(model_->SetArchiveAfterHours(168));
  const std::string tab = Today("https://a.test/");
  model_->mutable_tree().Mutable(tab)->last_active_at = model_->NowMs();
  clock_.Advance(13 * kHour);
  EXPECT_TRUE(model_->Sweep(false).empty());
  clock_.Advance(155 * kHour);
  EXPECT_EQ(model_->Sweep(false), std::vector<std::string>{tab});
  Restart();
  EXPECT_EQ(model_->archive_after_hours(), 168);
}

TEST_F(CluModelServiceTest, ArchivedTabsAreToldOnceWhenSomeoneIsBack) {
  for (const char* url : {"https://a.test/", "https://b.test/"}) {
    model_->mutable_tree().Mutable(Today(url))->last_active_at = model_->NowMs();
  }
  clock_.Advance(13 * kHour);
  EXPECT_EQ(model_->Sweep(false).size(), 2u);
  const std::string late = Today("https://late.test/");
  model_->mutable_tree().Mutable(late)->last_active_at = model_->NowMs();
  clock_.Advance(13 * kHour);
  EXPECT_EQ(model_->Sweep(false).size(), 1u);
  task_environment_.FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(window_->notices_.empty());
  // One toast for the whole night.
  window_->present_ = true;
  task_environment_.FastForwardBy(kArchiveNoticePoll);
  EXPECT_EQ(window_->notices_,
            std::vector<std::string>{"Auto archived 3 tabs"});
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_EQ(window_->notices_.size(), 1u);
}

TEST_F(CluModelServiceTest, ARowNeverShownCountsFromWhenItWasMadeAcrossRelaunches) {
  const std::string tab = Today("https://a.test/");
  model_->mutable_tree().Mutable(tab)->last_active_at = 0;
  model_->Commit();
  clock_.Advance(7 * kHour);
  EXPECT_TRUE(model_->Sweep(false).empty());
  Restart();
  ASSERT_TRUE(model_->tree().Get(tab));
  clock_.Advance(6 * kHour);
  EXPECT_EQ(model_->Sweep(false), std::vector<std::string>{tab});
}

TEST_F(CluModelServiceTest, NeverArchivesNothingUntilATimeIsPickedAgain) {
  ASSERT_TRUE(model_->SetArchiveAfterHours(kArchiveNever));
  const std::string tab = Today("https://a.test/");
  model_->mutable_tree().Mutable(tab)->last_active_at = model_->NowMs();
  clock_.Advance(1000 * kHour);
  EXPECT_TRUE(model_->Sweep(false).empty());
  Restart();
  EXPECT_EQ(model_->archive_after_hours(), kArchiveNever);
  EXPECT_TRUE(model_->tree().Get(tab));
  // A time picked again sweeps at once.
  ASSERT_TRUE(model_->SetArchiveAfterHours(720));
  EXPECT_FALSE(model_->tree().Get(tab));
}

TEST_F(CluModelServiceTest, ClearOffersUndoThenArchivesAsOneBatch) {
  const std::string c = Today("https://c.test/");
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  window_->active_ = b;
  EXPECT_EQ(model_->ClearToday(space(), window_.get()), 3);
  EXPECT_EQ(window_->undo_, "archive.undoClear");
  EXPECT_EQ(model_->pending_clear().size(), 3u);
  EXPECT_EQ(window_->active_, "");
  ASSERT_TRUE(model_->UndoClear());
  EXPECT_TRUE(model_->pending_clear().empty());
  // The Undo toast goes; "Restored 3 tabs" shows without a button.
  EXPECT_FALSE(window_->undo_);
  EXPECT_EQ(window_->toasts_.back(), "Restored 3 tabs");
  EXPECT_EQ(window_->active_, b);
  EXPECT_EQ(model_->tree().Today(space()), (std::vector<std::string>{a, b, c}));

  window_->active_.clear();
  model_->ClearToday(space(), window_.get());
  // The toast ends after 5 s: the batch archives with reason clear.
  task_environment_.FastForwardBy(CluModelService::kClearUndo);
  EXPECT_TRUE(model_->tree().Today(space()).empty());
  EXPECT_EQ(List().rows.size(), 3u);
  // Cmd+Shift+T brings all three back, in order.
  ASSERT_TRUE(Reopen());
  std::vector<std::string> urls;
  for (const std::string& id : model_->tree().Today(space())) {
    urls.push_back(model_->tree().Get(id)->url);
  }
  EXPECT_EQ(urls, (std::vector<std::string>{"https://a.test/", "https://b.test/",
                                            "https://c.test/"}));
}

TEST_F(CluModelServiceTest, ArchivingAnAnchoredRowUsesReasonDelete) {
  const std::string pinned = Pinned("https://p.test/");
  model_->ArchiveRows({pinned}, ArchiveReason::kClose);
  EXPECT_FALSE(model_->tree().Get(pinned));
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].reason, ArchiveReason::kDelete);
}

TEST_F(CluModelServiceTest, ARestoredRowLandsAtTheTopOfTodayWithItsHistory) {
  const std::string old = Today("https://old.test/");
  const std::string tab = Today("https://a.test/");
  model_->mutable_tree().Mutable(tab)->nav_state =
      R"({"index":1,"entries":[{"url":"https://a.test/","title":"A"},)"
      R"({"url":"https://a.test/2","title":"A2"}]})";
  model_->ArchiveRows({tab}, ArchiveReason::kClose);
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 1u);
  base::test::TestFuture<std::optional<std::string>> done;
  model_->RestoreArchive(page.rows[0].id, window_.get(), done.GetCallback());
  EXPECT_EQ(done.Get(), std::nullopt);
  const std::vector<std::string>& today = model_->tree().Today(space());
  ASSERT_EQ(today.size(), 2u);
  EXPECT_EQ(today[1], old);
  EXPECT_EQ(window_->active_, today[0]);
  EXPECT_TRUE(model_->tree().Get(today[0])->nav_state);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(List().rows.empty());
}

TEST_F(CluModelServiceTest, AScriptUrlRowIsNotRestoredAndStays) {
  Stop();
  {
    CluStore store(path_);
    store.Load(clock_.Now().InMillisecondsSinceUnixEpoch());
    ASSERT_TRUE(store.database_for_testing().Execute(
        "INSERT INTO archived_tabs (id, url, title, reason, archived_at) "
        "VALUES ('00000000-0000-4000-8000-00000000000a', 'javascript:alert(1)', "
        "'Bad', 'close', 5)"));
  }
  Start();
  base::test::TestFuture<std::optional<std::string>> done;
  model_->RestoreArchive("00000000-0000-4000-8000-00000000000a", window_.get(),
                         done.GetCallback());
  EXPECT_EQ(done.Get(), "not-restorable");
  EXPECT_EQ(window_->toasts_,
            std::vector<std::string>{"This page can't be restored"});
  EXPECT_TRUE(model_->tree().Today(space()).empty());
  EXPECT_EQ(List().rows.size(), 1u);
}

TEST_F(CluModelServiceTest, RowsAndTheActiveRowSurviveARestart) {
  const std::string pinned = Pinned("https://p.test/");
  const std::string today = Today("https://t.test/");
  model_->mutable_tree().MutableSpaceState(space()).active_tab_id = today;
  model_->Commit();
  Restart();
  EXPECT_TRUE(model_->tree().Get(pinned));
  EXPECT_TRUE(model_->tree().Get(today));
  EXPECT_EQ(model_->TakeLaunchRow(space()), today);
  // Only the first window of the run gets it.
  EXPECT_EQ(model_->TakeLaunchRow(space()), "");
}

// A write the store rolls back (a full disk) is not lost: its rows and the closed tab's archive row go out with the
// retried write.
TEST_F(CluModelServiceTest, AFailedWriteIsWrittenAgain) {
  model_->SetStoreFailWritesForTesting(true);
  const std::string kept = Today("https://kept.test/");
  const std::string closed = Today("https://closed.test/");
  model_->CloseRow(closed, std::nullopt);
  {
    base::RunLoop loop;
    model_->FlushForTesting(loop.QuitClosure());
    loop.Run();
  }
  model_->SetStoreFailWritesForTesting(false);
  task_environment_.FastForwardBy(base::Minutes(2));
  {
    base::RunLoop loop;
    model_->FlushForTesting(loop.QuitClosure());
    loop.Run();
  }
  ASSERT_EQ(List().rows.size(), 1u);
  Restart();
  EXPECT_TRUE(model_->tree().Get(kept));
  EXPECT_FALSE(model_->tree().Get(closed));
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].url, "https://closed.test/");
}

// The disk is full for a while: the user hears of it once, dataHealth says so, and both end with the first write that
// lands.
TEST_F(CluModelServiceTest, WritesThatKeepFailingAreSaidOnce) {
  model_->SetStoreFailWritesForTesting(true);
  Today("https://a.test/");
  task_environment_.FastForwardBy(base::Minutes(5));
  Flush();
  EXPECT_FALSE(model_->persistent());
  EXPECT_EQ(window_->toasts_.size(), 1u);
  model_->SetStoreFailWritesForTesting(false);
  task_environment_.FastForwardBy(base::Minutes(5));
  Flush();
  EXPECT_TRUE(model_->persistent());
  EXPECT_EQ(window_->toasts_.size(), 1u);
}

// clu.db goes bad while Rio runs: the tabs open now are all saved, those from before and those from after.
TEST_F(CluModelServiceTest, AStoreThatGoesBadIsRepairedFromWhatIsOpen) {
  const std::string before = Today("https://before.test/");
  const std::string pinned = Pinned("https://pinned.test/");
  Flush();
  model_->PoisonStoreForTesting();
  const std::string after = Today("https://after.test/");
  Flush();
  Flush();
  EXPECT_TRUE(model_->persistent());
  EXPECT_EQ(window_->toasts_.size(), 1u);
  Restart();
  EXPECT_TRUE(model_->tree().Get(before));
  EXPECT_TRUE(model_->tree().Get(pinned));
  EXPECT_TRUE(model_->tree().Get(after));
}

// Write N closes a tab and fails; write N + 1 brings it back under its id and lands. Trying N again must not delete the
// tab, nor leave it in the archive too.
TEST_F(CluModelServiceTest, AFailedWriteTriedAgainLeavesARowThatCameBack) {
  const std::string row = Today("https://back.test/");
  Flush();
  model_->SetStoreFailWritesForTesting(true);
  model_->CloseRow(row, std::nullopt);
  model_->SetStoreFailWritesForTesting(false);
  NewTab tab;
  tab.id = row;
  tab.url = "https://back.test/";
  ASSERT_TRUE(model_->mutable_tree()
                  .InsertTab(tab, DropTarget::Today(space(), 0), model_->NowMs())
                  .has_value());
  model_->Commit();
  Flush();
  task_environment_.FastForwardBy(base::Minutes(2));
  Flush();
  EXPECT_TRUE(List().rows.empty());
  Restart();
  EXPECT_TRUE(model_->tree().Get(row));
}

// The profile goes away while a restore reads its archive row: the row is still there at the next launch.
TEST_F(CluModelServiceTest, ARestoreCutShortKeepsTheArchiveRow) {
  const std::string row = Today("https://kept.test/");
  model_->CloseRow(row, std::nullopt);
  Flush();
  model_->RestoreArchive(row, window_.get(), base::DoNothing());
  Restart();
  EXPECT_FALSE(model_->tree().Get(row));
  ASSERT_EQ(List().rows.size(), 1u);
  EXPECT_EQ(List().rows[0].id, row);
}

// A deleted pinned tab and a removed favorite come back where they were, in this run and after a restart.
TEST_F(CluModelServiceTest, AReopenedAnchoredTabGoesBackToItsPlace) {
  const std::string folder =
      model_->mutable_tree()
          .CreateFolder(space(), "", "Docs", std::nullopt, model_->NowMs())
          .value();
  auto insert = [&](const std::string& url, const DropTarget& target) {
    NewTab tab;
    tab.url = url;
    return model_->mutable_tree()
        .InsertTab(tab, target, model_->NowMs())
        .value();
  };
  const std::string a =
      insert("https://a.test/", DropTarget::Pinned(space(), folder, 0));
  const std::string b =
      insert("https://b.test/", DropTarget::Pinned(space(), folder, 1));
  const std::string c =
      insert("https://c.test/", DropTarget::Pinned(space(), folder, 2));
  const std::string f1 = insert("https://f1.test/", DropTarget::Favorite(0));
  const std::string f2 = insert("https://f2.test/", DropTarget::Favorite(1));
  model_->mutable_tree().Mutable(b)->title_override = "Bee";
  model_->mutable_tree().Mutable(b)->url = "https://b.test/away";
  model_->Commit();

  model_->ArchiveRows({b}, ArchiveReason::kClose);
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Children(folder),
            (std::vector<std::string>{a, b, c}));
  EXPECT_EQ(model_->tree().Get(b)->pinned_url, "https://b.test/");
  EXPECT_EQ(model_->tree().Get(b)->title_override, "Bee");
  // It opens at the page it was on.
  const auto reopened = model_->TakeReopenOverride(b);
  ASSERT_TRUE(reopened);
  EXPECT_EQ(reopened->first, "https://b.test/away");

  model_->ArchiveRows({f1}, ArchiveReason::kDelete);
  clock_.Advance(base::Seconds(1));
  model_->ArchiveRows({a, c}, ArchiveReason::kDelete);
  Restart();
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Children(folder),
            (std::vector<std::string>{a, b, c}));
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Favorites(), (std::vector<std::string>{f1, f2}));

  // Its folder is gone: it is still a pinned tab.
  model_->ArchiveRows({b}, ArchiveReason::kDelete);
  ASSERT_TRUE(model_->mutable_tree()
                  .DeleteFolder(folder, model_->NowMs())
                  .has_value());
  model_->Commit();
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Get(b)->section, Section::kPinned);
}

TEST_F(CluModelServiceTest, TheLaunchSweepProtectsEachSpacesRestoredRow) {
  const std::string restored = Today("https://restored.test/");
  const std::string idle = Today("https://idle.test/");
  model_->mutable_tree().Mutable(restored)->last_active_at = model_->NowMs();
  model_->mutable_tree().Mutable(idle)->last_active_at = model_->NowMs();
  model_->mutable_tree().MutableSpaceState(space()).active_tab_id = restored;
  model_->Commit();
  Stop();
  clock_.Advance(13 * kHour);
  Start();
  EXPECT_TRUE(model_->tree().Get(restored));
  EXPECT_FALSE(model_->tree().Get(idle));
}

// A store that came back from a backup or fresh has lost rows Chromium may still have the page of; one the launch's own
// sweep archived isn't among them.
TEST_F(CluModelServiceTest, ARowMayBeLostOnlyAfterARecovery) {
  const std::string idle = Today("https://idle.test/");
  model_->mutable_tree().Mutable(idle)->last_active_at = model_->NowMs();
  model_->Commit();
  Flush();
  const std::string unknown =
      base::Uuid::GenerateRandomV4().AsLowercaseString();
  EXPECT_FALSE(model_->MayHaveLostRow(unknown));
  Stop();
  ASSERT_TRUE(base::CopyFile(path_, base::FilePath(path_.value() + ".bak")));
  ASSERT_TRUE(base::WriteFile(path_, "junk written over clu.db"));
  clock_.Advance(13 * kHour);
  Start();
  ASSERT_EQ(model_->recovered(), "backup");
  EXPECT_FALSE(model_->tree().Get(idle));
  EXPECT_FALSE(model_->MayHaveLostRow(idle));
  EXPECT_TRUE(model_->MayHaveLostRow(unknown));

  Stop();
  for (const char* end : {".bak", ".bak.2", ".bak.3", ".bak.quit"}) {
    ASSERT_TRUE(base::DeleteFile(base::FilePath(path_.value() + end)));
  }
  ASSERT_TRUE(base::WriteFile(path_, "junk written over clu.db"));
  Start();
  ASSERT_EQ(model_->recovered(), "fresh");
  EXPECT_TRUE(model_->MayHaveLostRow(idle));
}

// Spaces --------------------------------------------------------------------------------

constexpr char kWorkSpace[] = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa2";

SpaceRow SpaceOf(const std::string& id, const std::string& name) {
  SpaceRow row;
  row.id = id;
  row.name = name;
  return row;
}

TEST_F(CluModelServiceTest, ASpacesOwnArchiveTimeDecidesItsTodayTabs) {
  // Privacy per space: the home space waits 24 hours, a second space keeps the profile's 12.
  SpaceRow home = model_->spaces()[0];
  home.archive_after_hours = 24;
  model_->SetSpaces({home, SpaceOf(kWorkSpace, "Work")});
  const std::string slow = Today("https://slow.test/");
  model_->mutable_tree().Mutable(slow)->last_active_at = model_->NowMs();
  clock_.Advance(13 * kHour);
  EXPECT_TRUE(model_->Sweep(false).empty());
  clock_.Advance(12 * kHour);
  EXPECT_EQ(model_->Sweep(false), std::vector<std::string>{slow});
  // Back to 0: the profile's time applies again.
  home.archive_after_hours = 0;
  model_->SetSpaces({home, SpaceOf(kWorkSpace, "Work")});
  const std::string quick = Today("https://quick.test/");
  model_->mutable_tree().Mutable(quick)->last_active_at = model_->NowMs();
  clock_.Advance(13 * kHour);
  EXPECT_EQ(model_->Sweep(false), std::vector<std::string>{quick});
  // Never: this space keeps its tabs whatever the profile says.
  home.archive_after_hours = kArchiveNever;
  model_->SetSpaces({home, SpaceOf(kWorkSpace, "Work")});
  const std::string kept = Today("https://kept.test/");
  model_->mutable_tree().Mutable(kept)->last_active_at = model_->NowMs();
  clock_.Advance(1000 * kHour);
  EXPECT_TRUE(model_->Sweep(false).empty());
}

TEST_F(CluModelServiceTest, SetSpacesKeepsRowsOfARemovedSpaceInTheFirstSpace) {
  const std::string home = space();
  model_->SetSpaces({model_->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://w.test/";
  const std::string row =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Pinned(kWorkSpace, "", 0), model_->NowMs())
          .value();
  const std::string folder =
      model_->mutable_tree()
          .CreateFolder(kWorkSpace, "", "F", std::nullopt, model_->NowMs())
          .value();
  tab.url = "https://f.test/";
  const std::string inner =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Pinned(kWorkSpace, folder, 0),
                     model_->NowMs())
          .value();
  model_->Commit();
  // Work leaves this profile without its rows being taken first (a repair): they move to the end of Home's Today.
  model_->SetSpaces({model_->spaces()[0]});
  EXPECT_EQ(model_->tree().Today(home), (std::vector<std::string>{row, inner}));
  EXPECT_EQ(model_->tree().Get(row)->section, Section::kToday);
  EXPECT_FALSE(model_->tree().Get(folder));
  // The mirror holds the spaces the service set, so a restart keeps them.
  Restart();
  ASSERT_EQ(model_->spaces().size(), 1u);
  EXPECT_EQ(model_->spaces()[0].id, home);
  EXPECT_EQ(model_->tree().Today(home).size(), 2u);
}

TEST_F(CluModelServiceTest, DeletingASpaceArchivesEveryRowOfIt) {
  model_->SetSpaces({model_->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://pinned.test/";
  ASSERT_TRUE(model_->mutable_tree()
                  .InsertTab(tab, DropTarget::Pinned(kWorkSpace, "", 0),
                             model_->NowMs())
                  .has_value());
  tab.url = "https://today.test/";
  ASSERT_TRUE(model_->mutable_tree()
                  .InsertTab(tab, DropTarget::Today(kWorkSpace, 0),
                             model_->NowMs())
                  .has_value());
  ASSERT_TRUE(model_->mutable_tree()
                  .CreateFolder(kWorkSpace, "", "F", std::nullopt,
                                model_->NowMs())
                  .has_value());
  model_->Commit();
  model_->DeleteSpaceRows(kWorkSpace);
  EXPECT_TRUE(model_->tree().Pinned(kWorkSpace).empty());
  EXPECT_TRUE(model_->tree().Today(kWorkSpace).empty());
  task_environment_.RunUntilIdle();
  // Nothing is lost silently: the pinned URL is in the archive too (reason delete).
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 2u);
  for (const ArchiveRow& row : page.rows) {
    EXPECT_EQ(row.reason, ArchiveReason::kDelete);
  }
}

// Undo of a deleted space: its folder tree, its order and its tabs, without one the user deleted from the archive since.
TEST_F(CluModelServiceTest, CmdShiftTBringsADeletedSpaceBackWhole) {
  const SpaceRow home = model_->spaces()[0];
  const std::vector<SpaceRow> both = {home, SpaceOf(kWorkSpace, "Work")};
  model_->SetSpaces(both);
  CluTabTree& tree = model_->mutable_tree();
  const std::string folder =
      tree.CreateFolder(kWorkSpace, "", "Docs", std::nullopt, model_->NowMs())
          .value();
  auto insert = [&](const std::string& url, const DropTarget& target) {
    NewTab tab;
    tab.url = url;
    return tree.InsertTab(tab, target, model_->NowMs()).value();
  };
  const std::string a =
      insert("https://a.test/", DropTarget::Pinned(kWorkSpace, folder, 0));
  const std::string b =
      insert("https://b.test/", DropTarget::Pinned(kWorkSpace, folder, 1));
  const std::string today =
      insert("https://t.test/", DropTarget::Today(kWorkSpace, 0));
  const std::string gone =
      insert("https://gone.test/", DropTarget::Today(kWorkSpace, 1));
  model_->Commit();
  model_->SetSpaceRestorer(base::BindLambdaForTesting(
      [&](const std::string& space_id, base::OnceCallback<void(bool)> done) {
        model_->SetSpaces(both);
        model_->RestoreSpaceRows(space_id, std::move(done));
      }));

  model_->DeleteSpaceRows(kWorkSpace, /*keep=*/true);
  model_->SetSpaces({home});
  model_->NoteSpaceDeleted(kWorkSpace);
  base::test::TestFuture<bool> removed;
  model_->DeleteArchive(gone, removed.GetCallback());
  ASSERT_TRUE(removed.Get());

  window_->LinkToast("Deleted Work", "archive.reopenClosed");
  ASSERT_TRUE(Reopen());
  // Its Undo goes with it: a second press would bring back something older.
  EXPECT_FALSE(window_->undo_);
  EXPECT_EQ(window_->space_id_, kWorkSpace);
  EXPECT_EQ(model_->tree().Pinned(kWorkSpace),
            std::vector<std::string>{folder});
  EXPECT_EQ(model_->tree().Children(folder), (std::vector<std::string>{a, b}));
  EXPECT_EQ(model_->tree().Today(kWorkSpace), std::vector<std::string>{today});
  EXPECT_TRUE(List().rows.empty());
  // One step: nothing is left to reopen.
  EXPECT_FALSE(Reopen());
}

// The same after a restart, when the closed stack is empty: the folder, the order, a split as it stood and the tab
// group, and the sweep leaves the tabs alone.
TEST_F(CluModelServiceTest, ADeletedSpaceComesBackWholeAfterARestart) {
  const SpaceRow home = model_->spaces()[0];
  const std::vector<SpaceRow> both = {home, SpaceOf(kWorkSpace, "Work")};
  model_->SetSpaces(both);
  CluTabTree& tree = model_->mutable_tree();
  const std::string folder =
      tree.CreateFolder(kWorkSpace, "", "Docs", std::nullopt, model_->NowMs())
          .value();
  auto insert = [&](const std::string& url, const DropTarget& target) {
    NewTab tab;
    tab.url = url;
    tab.title = "Title";
    return tree.InsertTab(tab, target, model_->NowMs()).value();
  };
  const std::string a =
      insert("https://a.test/", DropTarget::Pinned(kWorkSpace, folder, 0));
  const std::string b =
      insert("https://b.test/", DropTarget::Pinned(kWorkSpace, folder, 1));
  const std::string group =
      tree.CreateGroup({a, b}, "Trip", "green", model_->NowMs()).value();
  const std::string left =
      insert("https://left.test/", DropTarget::Today(kWorkSpace, 0));
  const std::string right =
      insert("https://right.test/", DropTarget::Today(kWorkSpace, 1));
  model_->Commit();
  const std::string split =
      model_->CreateSplit({left, right}, SplitDir::kCol, right).value();
  ASSERT_TRUE(model_->SetSplitRatio(split, 0.3));
  // Closed before the space: it comes back second.
  const std::string older = Today("https://older.test/");
  model_->CloseRow(older, std::nullopt);
  clock_.Advance(base::Seconds(1));
  model_->DeleteSpaceRows(kWorkSpace, /*keep=*/true);
  model_->SetSpaces({home});
  model_->NoteSpaceDeleted(kWorkSpace);
  clock_.Advance(20 * kHour);

  Restart();
  model_->SetSpaceRestorer(base::BindLambdaForTesting(
      [&](const std::string& space_id, base::OnceCallback<void(bool)> done) {
        model_->SetSpaces(both);
        model_->RestoreSpaceRows(space_id, std::move(done));
      }));
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(window_->space_id_, kWorkSpace);
  EXPECT_EQ(model_->tree().Pinned(kWorkSpace),
            std::vector<std::string>{folder});
  EXPECT_EQ(model_->tree().Get(folder)->title_override, "Docs");
  EXPECT_EQ(model_->tree().Children(folder), (std::vector<std::string>{a, b}));
  EXPECT_EQ(model_->tree().Get(a)->url, "https://a.test/");
  EXPECT_EQ(model_->tree().Get(a)->pinned_url, "https://a.test/");
  EXPECT_EQ(model_->tree().Get(a)->title, "Title");
  ASSERT_TRUE(model_->tree().GetGroup(group));
  EXPECT_EQ(model_->tree().GetGroup(group)->name, "Trip");
  EXPECT_EQ(model_->tree().Today(kWorkSpace),
            (std::vector<std::string>{left, right}));
  const SplitRow* back = model_->SplitOf(left);
  ASSERT_TRUE(back);
  EXPECT_EQ(back->dir, SplitDir::kCol);
  EXPECT_DOUBLE_EQ(back->ratio, 0.3);
  EXPECT_EQ(back->focused_tab_id, right);
  EXPECT_TRUE(model_->Sweep(false).empty());

  ASSERT_TRUE(Reopen());
  EXPECT_TRUE(model_->tree().Get(older));
  EXPECT_FALSE(Reopen());
}

// The space cannot come back (there are 50 by now): its tabs still do.
TEST_F(CluModelServiceTest, ADeletedSpaceThatCannotReturnGivesItsTabsBack) {
  const SpaceRow home = model_->spaces()[0];
  model_->SetSpaces({home, SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://t.test/";
  const std::string row =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Today(kWorkSpace, 0), model_->NowMs())
          .value();
  model_->Commit();
  model_->SetSpaceRestorer(base::BindRepeating(
      [](const std::string&, base::OnceCallback<void(bool)> done) {
        std::move(done).Run(false);
      }));
  model_->DeleteSpaceRows(kWorkSpace, /*keep=*/true);
  model_->SetSpaces({home});
  model_->NoteSpaceDeleted(kWorkSpace);
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Today(home.id), std::vector<std::string>{row});
}

TEST_F(CluModelServiceTest, UndoPutsADeletedFolderBackAroundItsTabs) {
  const std::string first = Pinned("https://last.test/");
  CluTabTree& tree = model_->mutable_tree();
  const std::string folder =
      tree.CreateFolder(space(), "", "Docs", 0, model_->NowMs()).value();
  const std::string inner =
      tree.CreateFolder(space(), folder, "Inner", 0, model_->NowMs()).value();
  NewTab tab;
  tab.url = "https://a.test/";
  const std::string a =
      tree.InsertTab(tab, DropTarget::Pinned(space(), inner, 0),
                     model_->NowMs())
          .value();
  tab.url = "https://b.test/";
  const std::string b =
      tree.InsertTab(tab, DropTarget::Pinned(space(), folder, 1),
                     model_->NowMs())
          .value();
  tree.Mutable(b)->url = "https://b.test/away";
  model_->Commit();

  ASSERT_TRUE(model_->DeleteFolder(folder, window_.get()).has_value());
  EXPECT_EQ(window_->undo_, "archive.undoClear");
  EXPECT_EQ(model_->tree().Today(space()).size(), 2u);
  EXPECT_TRUE(model_->UndoClear());
  EXPECT_EQ(model_->tree().Pinned(space()),
            (std::vector<std::string>{folder, first}));
  EXPECT_EQ(model_->tree().Children(folder),
            (std::vector<std::string>{inner, b}));
  EXPECT_EQ(model_->tree().Children(inner), std::vector<std::string>{a});
  EXPECT_EQ(model_->tree().Get(b)->pinned_url, "https://b.test/");
  EXPECT_TRUE(model_->tree().Today(space()).empty());
  EXPECT_FALSE(window_->undo_);
  EXPECT_FALSE(model_->UndoClear());
}

TEST_F(CluModelServiceTest, UndoOfATidyPutsTodayBack) {
  const std::string d = Today("https://d.test/");
  const std::string c = Today("https://c.test/");
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  CluTabTree& tree = model_->mutable_tree();
  const std::string group =
      tree.CreateGroup({b, c}, "Trip", "green", model_->NowMs()).value();
  model_->Commit();
  auto tidy = [&] {
    CluModelService::MovedRows before = model_->CopyLayout(space());
    ASSERT_TRUE(tree.MoveMany({d, c, a, b}, DropTarget::Today(space(), 0),
                              model_->NowMs())
                    .has_value());
    model_->Commit();
    model_->OfferLayoutUndo(std::move(before), "", "Tidied Today",
                            window_.get());
  };
  tidy();
  EXPECT_EQ(window_->undo_, "archive.undoClear");
  // Opened and closed since: the first stays on top, the other stays closed.
  const std::string late = Today("https://late.test/");
  model_->CloseRow(a, std::nullopt);
  EXPECT_TRUE(model_->UndoClear());
  EXPECT_EQ(model_->tree().Today(space()),
            (std::vector<std::string>{late, b, c, d}));
  EXPECT_EQ(model_->tree().GroupTabs(group), (std::vector<std::string>{b, c}));
  EXPECT_EQ(model_->tree().GetGroup(group)->name, "Trip");
  EXPECT_FALSE(model_->UndoClear());
}

TEST_F(CluModelServiceTest, ALayoutUndoEndsAfterAMinute) {
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  CluModelService::MovedRows before = model_->CopyLayout(space());
  ASSERT_TRUE(model_->mutable_tree()
                  .Move(b, DropTarget::Today(space(), 0), model_->NowMs())
                  .has_value());
  model_->OfferLayoutUndo(std::move(before), "", "Tidied Today", window_.get());
  clock_.Advance(CluModelService::kLayoutUndo + base::Seconds(1));
  EXPECT_FALSE(model_->UndoClear());
  EXPECT_EQ(model_->tree().Today(space()), (std::vector<std::string>{b, a}));
}

// A pinned tab the new group took to Today goes back to its folder, with its own address and name.
TEST_F(CluModelServiceTest, UndoOfANewGroupPutsItsTabsBack) {
  CluTabTree& tree = model_->mutable_tree();
  const std::string folder =
      tree.CreateFolder(space(), "", "Docs", 0, model_->NowMs()).value();
  NewTab tab;
  tab.url = "https://p.test/home";
  const std::string pinned =
      tree.InsertTab(tab, DropTarget::Pinned(space(), folder, 0),
                     model_->NowMs())
          .value();
  tree.Mutable(pinned)->title_override = "Mine";
  tree.Mutable(pinned)->url = "https://p.test/away";
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  CluModelService::MovedRows before = model_->CopyLayout(space());
  const std::string group =
      tree.CreateGroup({pinned, b}, "", "", model_->NowMs()).value();
  model_->Commit();
  model_->OfferLayoutUndo(std::move(before), group, "Grouped 2 tabs",
                          window_.get());
  EXPECT_EQ(model_->tree().Get(pinned)->section, Section::kToday);
  EXPECT_TRUE(model_->UndoClear());
  EXPECT_FALSE(model_->tree().GetGroup(group));
  EXPECT_EQ(model_->tree().Children(folder), std::vector<std::string>{pinned});
  EXPECT_EQ(model_->tree().Get(pinned)->pinned_url, "https://p.test/home");
  EXPECT_EQ(model_->tree().Get(pinned)->title_override, "Mine");
  EXPECT_EQ(model_->tree().Today(space()), (std::vector<std::string>{a, b}));
}

TEST_F(CluModelServiceTest, UndoPutsARemovedFavoriteBackInItsPlace) {
  CluTabTree& tree = model_->mutable_tree();
  NewTab tab;
  tab.url = "https://one.test/";
  const std::string one =
      tree.InsertTab(tab, DropTarget::Favorite(0), model_->NowMs()).value();
  tab.url = "https://two.test/";
  const std::string two =
      tree.InsertTab(tab, DropTarget::Favorite(1), model_->NowMs()).value();
  model_->Commit();
  const TabNode before = *model_->tree().Get(one);
  ASSERT_TRUE(
      tree.Move(one, DropTarget::Pinned(space(), "", 0), model_->NowMs())
          .has_value());
  model_->Commit();
  model_->OfferFavoriteUndo(before, window_.get());
  EXPECT_TRUE(model_->UndoClear());
  EXPECT_EQ(model_->tree().Favorites(), (std::vector<std::string>{one, two}));

  // Closed for good instead: its toast is Cmd+Shift+T, and goes once a newer close is what that would bring back.
  model_->ArchiveRows({one}, ArchiveReason::kClose, window_.get());
  EXPECT_EQ(window_->undo_, "archive.reopenClosed");
  model_->CloseRow(Today("https://t.test/"), std::nullopt);
  EXPECT_FALSE(window_->undo_);
}

TEST_F(CluModelServiceTest, ASpaceMovesToAnotherProfilesModelWithoutHistory) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());
  auto other = std::make_unique<CluModelService>(
      other_dir.GetPath().AppendASCII("clu.db"), &clock_,
      task_environment_.GetMockTickClock());
  base::RunLoop loop;
  other->WhenLoaded(loop.QuitClosure());
  loop.Run();

  model_->SetSpaces({model_->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://today.test/";
  tab.nav_state = R"({"entries":[],"index":0})";
  const std::string today =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Today(kWorkSpace, 0), model_->NowMs())
          .value();
  tab.url = "https://pinned.test/";
  const std::string pinned =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Pinned(kWorkSpace, "", 0),
                     model_->NowMs())
          .value();
  model_->mutable_tree().MutableSpaceState(kWorkSpace).active_tab_id = today;
  model_->Commit();
  window_->active_ = today;

  CluModelService::MovedRows rows = model_->TakeSpaceRows(kWorkSpace);
  EXPECT_EQ(rows.nodes.size(), 2u);
  EXPECT_FALSE(model_->tree().Get(today));
  // The pages close in this profile's windows.
  EXPECT_TRUE(std::ranges::contains(window_->dropped_, today));
  model_->SetSpaces({model_->spaces()[0]});

  other->SetSpaces({other->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  other->AddSpaceRows(kWorkSpace, std::move(rows));
  ASSERT_TRUE(other->tree().Get(today));
  EXPECT_EQ(other->tree().Get(today)->nav_state, std::nullopt);
  EXPECT_EQ(other->tree().Pinned(kWorkSpace), std::vector<std::string>{pinned});
  EXPECT_EQ(other->tree().SpaceState(kWorkSpace).active_tab_id, today);
  other->Shutdown();
  other.reset();
  task_environment_.RunUntilIdle();
}

// Each profile has its own file: the rows leave the old one only once the new one holds them, so a crash or a full disk
// between the two never loses a space.
TEST_F(CluModelServiceTest, AMovedSpaceLeavesItsFileOnceTheOtherHoldsIt) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());
  auto other = std::make_unique<CluModelService>(
      other_dir.GetPath().AppendASCII("clu.db"), &clock_,
      task_environment_.GetMockTickClock());
  base::RunLoop loop;
  other->WhenLoaded(loop.QuitClosure());
  loop.Run();
  const SpaceRow home = model_->spaces()[0];
  model_->SetSpaces({home, SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://today.test/";
  const std::string row =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Today(kWorkSpace, 0), model_->NowMs())
          .value();
  model_->Commit();

  // The other profile's disk is full: the move shows, and the old file keeps the row.
  other->SetStoreFailWritesForTesting(true);
  CluModelService::MovedRows rows = model_->TakeSpaceRows(kWorkSpace);
  const int move_id = rows.move_id;
  model_->SetSpaces({home}, {kWorkSpace});
  other->SetSpaces({other->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  other->AddSpaceRows(kWorkSpace, std::move(rows));
  CluModelService::SettleMove(model_->GetWeakPtr(), move_id, *other);
  Flush();
  EXPECT_FALSE(model_->HasSpaceRows(kWorkSpace));
  EXPECT_TRUE(other->HasSpaceRows(kWorkSpace));
  Restart();
  // It waits for its profile instead of falling into this one's Today.
  EXPECT_TRUE(model_->HasSpaceRows(kWorkSpace));
  model_->SetSpaces({home}, {kWorkSpace});
  EXPECT_TRUE(model_->tree().Today(home.id).empty());
  EXPECT_TRUE(model_->tree().Get(row));

  // Moved again with room on the disk, it leaves for good; the row the other one already has stays single.
  other->SetStoreFailWritesForTesting(false);
  rows = model_->TakeSpaceRows(kWorkSpace);
  const int again = rows.move_id;
  other->AddSpaceRows(kWorkSpace, std::move(rows));
  CluModelService::SettleMove(model_->GetWeakPtr(), again, *other);
  task_environment_.FastForwardBy(base::Minutes(3));
  Flush();
  EXPECT_EQ(other->tree().Today(kWorkSpace), std::vector<std::string>{row});
  Restart();
  EXPECT_FALSE(model_->HasSpaceRows(kWorkSpace));
  other->Shutdown();
  other.reset();
  task_environment_.RunUntilIdle();
}

// The write with the moved rows failed and a later one landed: the old file keeps them until the retry is in.
TEST_F(CluModelServiceTest, AMovedSpaceWaitsForTheRetryAndNotForALaterWrite) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());
  auto other = std::make_unique<CluModelService>(
      other_dir.GetPath().AppendASCII("clu.db"), &clock_,
      task_environment_.GetMockTickClock());
  base::RunLoop loop;
  other->WhenLoaded(loop.QuitClosure());
  loop.Run();
  const SpaceRow home = model_->spaces()[0];
  model_->SetSpaces({home, SpaceOf(kWorkSpace, "Work")});
  other->SetSpaces({other->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://today.test/";
  ASSERT_TRUE(model_->mutable_tree()
                  .InsertTab(tab, DropTarget::Today(kWorkSpace, 0),
                             model_->NowMs())
                  .has_value());
  model_->Commit();
  task_environment_.RunUntilIdle();

  CluModelService::MovedRows rows = model_->TakeSpaceRows(kWorkSpace);
  const int move_id = rows.move_id;
  other->SetStoreFailWritesForTesting(true);
  other->AddSpaceRows(kWorkSpace, std::move(rows));
  other->SetStoreFailWritesForTesting(false);
  tab.url = "https://later.test/";
  ASSERT_TRUE(other->mutable_tree()
                  .InsertTab(tab, DropTarget::Today(kWorkSpace, 0),
                             other->NowMs())
                  .has_value());
  other->Commit();
  // Both replies are in, and the retry waits for its timer.
  task_environment_.RunUntilIdle();
  CluModelService::SettleMove(model_->GetWeakPtr(), move_id, *other);
  Flush();
  Restart();
  EXPECT_TRUE(model_->HasSpaceRows(kWorkSpace));
  other->Shutdown();
  other.reset();
  task_environment_.RunUntilIdle();
}

// spaces.setProfile failed after the rows left: they come back to their own model as they were, history included.
TEST_F(CluModelServiceTest, AFailedProfileMoveReturnsTheRowsWithTheirHistory) {
  model_->SetSpaces({model_->spaces()[0], SpaceOf(kWorkSpace, "Work")});
  NewTab tab;
  tab.url = "https://today.test/";
  tab.nav_state = R"({"entries":[],"index":0})";
  const std::string today =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Today(kWorkSpace, 0), model_->NowMs())
          .value();
  model_->Commit();
  CluModelService::MovedRows rows = model_->TakeSpaceRows(kWorkSpace);
  model_->ReturnSpaceRows(kWorkSpace, std::move(rows));
  ASSERT_TRUE(model_->tree().Get(today));
  EXPECT_EQ(model_->tree().Get(today)->nav_state, tab.nav_state);
}

TEST_F(CluModelServiceTest, ASubtreeChecksTheTargetBeforeItMoves) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());
  auto other = std::make_unique<CluModelService>(
      other_dir.GetPath().AppendASCII("clu.db"), &clock_,
      task_environment_.GetMockTickClock());
  base::RunLoop loop;
  other->WhenLoaded(loop.QuitClosure());
  loop.Run();
  const std::string target_space = other->default_space_id();

  const std::string folder =
      model_->mutable_tree()
          .CreateFolder(space(), "", "Docs", std::nullopt, model_->NowMs())
          .value();
  NewTab tab;
  tab.url = "https://doc.test/";
  const std::string inner =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Pinned(space(), folder, 0),
                     model_->NowMs())
          .value();
  model_->Commit();

  const CluModelService::MovedRows preview = model_->CopySubtree(folder);
  ASSERT_EQ(preview.nodes.size(), 2u);
  // A folder never lands in Today, and an unknown space refuses.
  EXPECT_EQ(other->CanAddSubtree(preview, DropTarget::Today(target_space, 0))
                .error(),
            TreeError::kFolderNotAllowed);
  EXPECT_EQ(other->CanAddSubtree(preview, DropTarget::Pinned(kWorkSpace, "", 0))
                .error(),
            TreeError::kBadTarget);
  ASSERT_TRUE(
      other->CanAddSubtree(preview, DropTarget::Pinned(target_space, "", 0))
          .has_value());
  ASSERT_TRUE(other
                  ->AddSubtree(model_->TakeSubtree(folder),
                               DropTarget::Pinned(target_space, "", 0))
                  .has_value());
  EXPECT_FALSE(model_->tree().Get(folder));
  EXPECT_FALSE(model_->tree().Get(inner));
  EXPECT_EQ(other->tree().Children(folder), std::vector<std::string>{inner});
  EXPECT_EQ(other->tree().Get(inner)->pinned_url, "https://doc.test/");

  // A pinned row that wandered off its pin keeps the pin; a row with a URL no row may hold is refused before it moves.
  tab.url = "https://pin.test/";
  const std::string wandered =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Pinned(space(), "", 0), model_->NowMs())
          .value();
  model_->mutable_tree().Mutable(wandered)->url = "https://pin.test/away";
  model_->Commit();
  ASSERT_TRUE(other
                  ->AddSubtree(model_->TakeSubtree(wandered),
                               DropTarget::Pinned(target_space, "", 0))
                  .has_value());
  EXPECT_EQ(other->tree().Get(wandered)->pinned_url, "https://pin.test/");
  CluModelService::MovedRows junk = model_->CopySubtree(folder);
  junk.nodes.push_back(TabNode());
  junk.nodes.back().id = "junk-row";
  junk.nodes.back().url = "javascript:alert(1)";
  EXPECT_EQ(other->CanAddSubtree(junk, DropTarget::Today(target_space, 0))
                .error(),
            TreeError::kBadUrl);
  other->Shutdown();
  other.reset();
  task_environment_.RunUntilIdle();
}

// Split view: the model rules that hold for two panes.
TEST_F(CluModelServiceTest, ASplitJoinsTheSecondRowRightAfterTheFirst) {
  const std::string c = Today("https://a.test/c");
  const std::string b = Today("https://a.test/b");
  const std::string a = Today("https://a.test/a");
  // Today is a, b, c: c joins a's slot.
  base::expected<std::string, std::string> id =
      model_->CreateSplit({a, c}, SplitDir::kRow, c);
  ASSERT_TRUE(id.has_value());
  EXPECT_EQ(model_->tree().Today(space()), (std::vector<std::string>{a, c, b}));
  const SplitRow* split = model_->FindSplit(id.value());
  ASSERT_TRUE(split);
  EXPECT_EQ(split->tab_ids, (std::vector<std::string>{a, c}));
  EXPECT_EQ(split->focused_tab_id, c);
  EXPECT_EQ(model_->SplitOf(a), split);
  EXPECT_EQ(model_->tree().Get(c)->split_id, id.value());
}

TEST_F(CluModelServiceTest, ATodayTabJoiningAPinnedTabBecomesPinned) {
  const std::string pinned = Pinned("https://a.test/p");
  const std::string today = Today("https://a.test/t");
  ASSERT_TRUE(
      model_->CreateSplit({pinned, today}, SplitDir::kRow, pinned).has_value());
  EXPECT_EQ(model_->tree().Get(today)->section, Section::kPinned);
  EXPECT_EQ(model_->tree().Pinned(space()),
            (std::vector<std::string>{pinned, today}));
}

TEST_F(CluModelServiceTest, SplitsRefuseFavoritesUnknownTabsAndAFifthPane) {
  const std::string a = Today("https://a.test/a");
  const std::string b = Today("https://a.test/b");
  const std::string c = Today("https://a.test/c");
  const std::string d = Today("https://a.test/d");
  const std::string e = Today("https://a.test/e");
  NewTab fav;
  fav.url = "https://a.test/f";
  const std::string f =
      model_->mutable_tree()
          .InsertTab(fav, DropTarget::Favorite(0), model_->NowMs())
          .value();
  EXPECT_EQ(model_->CreateSplit({a, f}, SplitDir::kRow, a).error(), "favorite");
  EXPECT_EQ(model_->CreateSplit({a, "bogus"}, SplitDir::kRow, a).error(),
            "not-found");
  EXPECT_EQ(model_->CreateSplit({a, a}, SplitDir::kRow, a).error(),
            "not-found");
  EXPECT_EQ(model_->CreateSplit({a, b, c, d, e}, SplitDir::kRow, a).error(),
            "split-full");
  EXPECT_TRUE(model_->splits().empty());
}

TEST_F(CluModelServiceTest, ATabInAnotherSplitLeavesItFirst) {
  const std::string a = Today("https://a.test/a");
  const std::string b = Today("https://a.test/b");
  const std::string c = Today("https://a.test/c");
  const std::string first =
      model_->CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  const std::string second =
      model_->CreateSplit({c, b}, SplitDir::kCol, c).value_or("");
  EXPECT_FALSE(model_->FindSplit(first));
  EXPECT_FALSE(model_->tree().Get(a)->split_id);
  EXPECT_EQ(model_->SplitOf(b)->id, second);
}

TEST_F(CluModelServiceTest, ArchivingAPaneDissolvesTheSplit) {
  const std::string a = Today("https://a.test/a");
  const std::string b = Today("https://a.test/b");
  const std::string id =
      model_->CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  model_->ArchiveRows({b}, ArchiveReason::kClose);
  EXPECT_FALSE(model_->FindSplit(id));
  EXPECT_FALSE(model_->tree().Get(a)->split_id);
}

TEST_F(CluModelServiceTest, ASwapKeepsTheShareWithItsPaneAndPersists) {
  const std::string a = Today("https://a.test/a");
  const std::string b = Today("https://a.test/b");
  const std::string id =
      model_->CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  ASSERT_TRUE(model_->SetSplitRatio(id, 0.3));
  ASSERT_TRUE(model_->ArrangeSplit(id, {b, a}, SplitDir::kRow));
  EXPECT_NEAR(model_->FindSplit(id)->ratio, 0.7, 1e-9);
  EXPECT_FALSE(model_->ArrangeSplit(id, {a, "bogus"}, SplitDir::kRow));
  Restart();
  const SplitRow* split = model_->FindSplit(id);
  ASSERT_TRUE(split);
  EXPECT_EQ(split->tab_ids, (std::vector<std::string>{b, a}));
  EXPECT_NEAR(split->ratio, 0.7, 1e-9);
}

TEST_F(CluModelServiceTest, AResizeWritesHalfASecondAfterTheLastChange) {
  const std::string a = Today("https://a.test/a");
  const std::string b = Today("https://a.test/b");
  const std::string id =
      model_->CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  // Junk keeps the share; the margin keeps a pane from collapsing.
  ASSERT_TRUE(model_->SetSplitRatio(id, std::nan("")));
  EXPECT_EQ(model_->FindSplit(id)->ratio, 0.5);
  ASSERT_TRUE(model_->SetSplitRatio(id, 0.999));
  EXPECT_NEAR(model_->FindSplit(id)->ratio, 1 - kMinSplitRatio, 1e-9);
  ASSERT_TRUE(model_->SetSplitRatio(id, 0.4));
  task_environment_.FastForwardBy(CluModelService::kSplitResizeWrite);
  base::test::TestFuture<void> flushed;
  model_->FlushForTesting(flushed.GetCallback());
  ASSERT_TRUE(flushed.Wait());
  Restart();
  EXPECT_NEAR(model_->FindSplit(id)->ratio, 0.4, 1e-9);
}

TEST_F(CluModelServiceTest, AClosedSplitReopensAsASplit) {
  const std::string a = Today("https://a.test/a");
  const std::string b = Today("https://a.test/b");
  ASSERT_TRUE(model_->CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  model_->ArchiveRows({a, b}, ArchiveReason::kClose);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(model_->splits().empty());
  // Cmd+Shift+T brings the batch back as the split it was.
  EXPECT_TRUE(Reopen());
  ASSERT_EQ(model_->splits().size(), 1u);
  EXPECT_EQ(model_->splits().begin()->second.tab_ids.size(), 2u);
}

TEST_F(CluModelServiceTest, AClosedSplitKeepsItsPanesDirectionAndSharesAcrossARestart) {
  // The browser stores the spaces; without that a restart makes a new default space.
  model_->SetSpaces(model_->spaces());
  const std::string c = Today("https://a.test/c");
  const std::string b = Today("https://a.test/b");
  const std::string a = Today("https://a.test/a");
  const std::string split =
      model_->CreateSplit({b, a, c}, SplitDir::kCol, c).value();
  ASSERT_TRUE(model_->SetSplitSizes(split, {0.5, 0.25, 0.25}));
  model_->ArchiveRows({a, b, c}, ArchiveReason::kClear);
  Restart();
  ASSERT_TRUE(Reopen());
  ASSERT_EQ(model_->splits().size(), 1u);
  const SplitRow& back = model_->splits().begin()->second;
  EXPECT_EQ(back.tab_ids, (std::vector<std::string>{b, a, c}));
  EXPECT_EQ(back.dir, SplitDir::kCol);
  EXPECT_EQ(back.sizes, (std::vector<double>{0.5, 0.25, 0.25}));
  EXPECT_EQ(back.focused_tab_id, c);
}

// Restore -----------------------------------------------------------------------------------

constexpr char kOtherSpace[] = "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb3";

TEST_F(CluModelServiceTest, AClosedTodayRowIsArchivedAndReopenedUnderItsOwnId) {
  const std::string row = Today("https://closed.test/");
  model_->CloseRow(row, std::nullopt);
  ASSERT_FALSE(model_->tree().Get(row));
  // The archive row keeps the row id, which the page's restore files carry.
  const ArchivePage page = List();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].id, row);
  // Cmd+Shift+T brings the row back under that id, so a copy Chromium restores later finds it.
  ASSERT_TRUE(Reopen());
  ASSERT_TRUE(model_->tree().Get(row));
  EXPECT_EQ(model_->tree().Today(space()).front(), row);
  EXPECT_TRUE(List().rows.empty());
}

TEST_F(CluModelServiceTest, ARestoredPageTakesItsArchivedRowBackToItsSpace) {
  model_->SetSpaces({model_->spaces()[0], SpaceOf(kOtherSpace, "Other")});
  NewTab tab;
  tab.url = "https://other.test/";
  const std::string row =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Today(kOtherSpace, 0), model_->NowMs())
          .value();
  model_->Commit();
  model_->CloseRow(row, std::nullopt);
  ASSERT_EQ(List().rows.size(), 1u);

  // The page comes back in a window on the first space and becomes a Today row there, under its old id.
  tab.id = row;
  ASSERT_TRUE(model_->mutable_tree()
                  .InsertTab(tab, DropTarget::Today(space(), 0), model_->NowMs())
                  .has_value());
  model_->Commit();
  base::test::TestFuture<bool> reclaimed;
  model_->ReclaimArchived(row, reclaimed.GetCallback());
  ASSERT_TRUE(reclaimed.Get());
  // One row, in its own space; the archive row is gone, so Cmd+Shift+T has nothing to bring back twice.
  EXPECT_EQ(model_->tree().Get(row)->space_id, kOtherSpace);
  EXPECT_EQ(model_->tree().Today(kOtherSpace), std::vector<std::string>{row});
  EXPECT_TRUE(model_->tree().Today(space()).empty());
  EXPECT_TRUE(List().rows.empty());
  EXPECT_FALSE(Reopen());

  // A page with no archive row, or junk for an id, takes nothing.
  base::test::TestFuture<bool> none;
  model_->ReclaimArchived(base::Uuid::GenerateRandomV4().AsLowercaseString(),
                          none.GetCallback());
  EXPECT_FALSE(none.Get());
  base::test::TestFuture<bool> junk;
  model_->ReclaimArchived("not-a-row", junk.GetCallback());
  EXPECT_FALSE(junk.Get());
}

// Tab groups and containers ---------------------------------------------------------

TEST_F(CluModelServiceTest, AClosedGroupReopensWhole) {
  const std::string other = Today("https://other.test/");
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  const std::string group =
      model_->mutable_tree()
          .CreateGroup({a, b}, "Trip", "purple", model_->NowMs())
          .value();
  model_->Commit();
  EXPECT_FALSE(model_->CloseGroup("no-such-group"));
  ASSERT_TRUE(model_->CloseGroup(group));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(model_->tree().GetGroup(group));
  EXPECT_EQ(model_->tree().Today(space()), std::vector<std::string>{other});

  // One Cmd+Shift+T for the whole group: its tabs, name and color.
  ASSERT_TRUE(Reopen());
  const TabGroup* back = model_->tree().GetGroup(group);
  ASSERT_TRUE(back);
  EXPECT_EQ(back->name, "Trip");
  EXPECT_EQ(back->color, "purple");
  EXPECT_EQ(model_->tree().GroupTabs(group), (std::vector<std::string>{a, b}));
  EXPECT_FALSE(Reopen());
}

// Undo of a deleted folder and of a deleted space keeps the tab groups in them, and the space its default container.
TEST_F(CluModelServiceTest, UndoOfAFolderAndOfASpaceKeepsTheirGroups) {
  const SpaceRow home = model_->spaces()[0];
  const std::vector<SpaceRow> both = {home, SpaceOf(kWorkSpace, "Work")};
  model_->SetSpaces(both);
  CluTabTree& tree = model_->mutable_tree();
  const std::string folder =
      tree.CreateFolder(kWorkSpace, "", "Docs", std::nullopt, model_->NowMs())
          .value();
  auto insert = [&](const std::string& url, int index) {
    NewTab tab;
    tab.url = url;
    return tree
        .InsertTab(tab, DropTarget::Pinned(kWorkSpace, folder, index),
                   model_->NowMs())
        .value();
  };
  const std::string a = insert("https://a.test/", 0);
  const std::string b = insert("https://b.test/", 1);
  const std::string group =
      tree.CreateGroup({a, b}, "Trip", "green", model_->NowMs()).value();
  tree.MutableGroup(group)->collapsed = true;
  model_->Commit();
  const std::string work = model_->CreateContainer("Work", "");
  ASSERT_TRUE(model_->SetSpaceContainer(kWorkSpace, work));

  auto expect_whole = [&] {
    EXPECT_EQ(tree.Children(folder), (std::vector<std::string>{a, b}));
    EXPECT_EQ(tree.GroupTabs(group), (std::vector<std::string>{a, b}));
    const TabGroup* back = tree.GetGroup(group);
    ASSERT_TRUE(back);
    EXPECT_EQ(back->name, "Trip");
    EXPECT_EQ(back->color, "green");
    EXPECT_TRUE(back->collapsed);
  };
  ASSERT_TRUE(model_->DeleteFolder(folder, window_.get()).has_value());
  ASSERT_TRUE(model_->UndoClear());
  expect_whole();

  model_->SetSpaceRestorer(base::BindLambdaForTesting(
      [&](const std::string& space_id, base::OnceCallback<void(bool)> done) {
        model_->SetSpaces(both);
        model_->RestoreSpaceRows(space_id, std::move(done));
      }));
  model_->DeleteSpaceRows(kWorkSpace, /*keep=*/true);
  model_->SetSpaces({home});
  model_->NoteSpaceDeleted(kWorkSpace);
  EXPECT_EQ(model_->containers().SpaceDefault(kWorkSpace), "");
  ASSERT_TRUE(Reopen());
  expect_whole();
  EXPECT_EQ(model_->containers().SpaceDefault(kWorkSpace), work);
}

// A group the archive holds comes back as one: after a restart, and of the tabs the sweep took.
TEST_F(CluModelServiceTest, AnArchivedGroupIsAGroupAgainAfterARestart) {
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  const std::string group =
      model_->mutable_tree()
          .CreateGroup({a, b}, "Trip", "purple", model_->NowMs())
          .value();
  model_->Commit();
  model_->ArchiveRows({a, b}, ArchiveReason::kAuto);
  Restart();
  ASSERT_FALSE(model_->tree().GetGroup(group));
  for (const std::string& id : {a, b}) {
    base::test::TestFuture<std::optional<std::string>> restored;
    model_->RestoreArchive(id, window_.get(), restored.GetCallback());
    ASSERT_FALSE(restored.Get());
  }
  const TabGroup* back = model_->tree().GetGroup(group);
  ASSERT_TRUE(back);
  EXPECT_EQ(back->name, "Trip");
  EXPECT_EQ(back->color, "purple");
  EXPECT_EQ(model_->tree().GroupTabs(group).size(), 2u);
}

// Cleared browsing data takes the names of closed groups and deleted spaces with it.
TEST_F(CluModelServiceTest, ClearingTheArchiveForgetsTheGroupsOfIt) {
  const std::string a = Today("https://a.test/");
  const std::string group = model_->mutable_tree()
                                .CreateGroup({a}, "Trip", "", model_->NowMs())
                                .value();
  model_->Commit();
  model_->ArchiveRows({a}, ArchiveReason::kAuto);
  base::test::TestFuture<int> cleared;
  // A range that leaves the row itself.
  model_->ClearArchiveBetween(0, 1, cleared.GetCallback());
  EXPECT_EQ(cleared.Get(), 0);
  base::test::TestFuture<std::optional<std::string>> restored;
  model_->RestoreArchive(a, window_.get(), restored.GetCallback());
  ASSERT_FALSE(restored.Get());
  EXPECT_FALSE(model_->tree().GetGroup(group));
}

// A crash after the other profile's file had the moved tab and before this one let go of it: the next launch does.
TEST_F(CluModelServiceTest, ATabLeftInBothProfilesByACrashStaysInTheNewOne) {
  const std::string moved = Today("https://moved.test/");
  const std::string kept = Today("https://kept.test/");
  auto other = std::make_unique<CluModelService>(
      dir_.GetPath().AppendASCII("Other").AppendASCII("clu.db"), &clock_,
      task_environment_.GetMockTickClock());
  {
    base::RunLoop loop;
    other->WhenLoaded(loop.QuitClosure());
    loop.Run();
  }
  ASSERT_TRUE(other
                  ->AddSubtree(model_->TakeSubtree(moved),
                               DropTarget::Today(other->default_space_id(), 0))
                  .has_value());
  // SettleMove() never ran.
  Restart();
  ASSERT_TRUE(model_->tree().Get(moved));
  model_->EndMovesTo(*other);
  EXPECT_FALSE(model_->tree().Get(moved));
  EXPECT_TRUE(model_->tree().Get(kept));
  EXPECT_TRUE(other->tree().Get(moved));
  Restart();
  EXPECT_FALSE(model_->tree().Get(moved));
  other->Shutdown();
  other.reset();
  task_environment_.RunUntilIdle();
}

TEST_F(CluModelServiceTest, AClosedTabGoesBackIntoItsGroupWhileThatIsThere) {
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  const std::string group = model_->mutable_tree()
                                .CreateGroup({a, b}, "", "", model_->NowMs())
                                .value();
  model_->Commit();
  model_->CloseRow(b, std::nullopt);
  EXPECT_EQ(model_->tree().GroupTabs(group), std::vector<std::string>{a});
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Get(b)->group_id, group);

  // The group is gone by the time the tab comes back: one tab does not make it again.
  model_->CloseRow(b, std::nullopt);
  ASSERT_TRUE(model_->mutable_tree().Ungroup(group));
  model_->Commit();
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Get(b)->group_id, "");
}

TEST_F(CluModelServiceTest, GroupsAndContainersSurviveARestart) {
  const std::string b = Today("https://b.test/");
  const std::string a = Today("https://a.test/");
  const std::string group =
      model_->mutable_tree()
          .CreateGroup({a, b}, "Trip", "green", model_->NowMs())
          .value();
  model_->mutable_tree().MutableGroup(group)->collapsed = true;
  model_->Commit();
  const std::string work = model_->CreateContainer("Work", "orange");
  ASSERT_FALSE(work.empty());
  ASSERT_TRUE(model_->SetContainerSite("https://www.shop.test/cart", work));
  ASSERT_TRUE(model_->SetSpaceContainer(space(), work));
  ASSERT_TRUE(model_->SetRowContainers({a}, work));

  Restart();
  const TabGroup* back = model_->tree().GetGroup(group);
  ASSERT_TRUE(back);
  EXPECT_EQ(back->name, "Trip");
  EXPECT_EQ(back->color, "green");
  EXPECT_TRUE(back->collapsed);
  EXPECT_EQ(model_->tree().GroupTabs(group), (std::vector<std::string>{a, b}));
  EXPECT_EQ(model_->tree().Get(a)->container_id, work);
  EXPECT_EQ(model_->tree().Get(b)->container_id, "");
  const CluContainers& containers = model_->containers();
  ASSERT_TRUE(containers.Find(work));
  EXPECT_EQ(containers.Find(work)->name, "Work");
  EXPECT_EQ(containers.SpaceDefault(space()), work);
  ASSERT_TRUE(containers.RuleFor(GURL("https://shop.test/")));
  EXPECT_EQ(containers.RuleFor(GURL("https://shop.test/"))->container_id, work);
}

TEST_F(CluModelServiceTest, ATabThatChangesContainerReloadsWithoutItsHistory) {
  NewTab tab;
  tab.url = "https://a.test/";
  tab.nav_state = R"({"entries":[],"index":0})";
  const std::string a =
      model_->mutable_tree()
          .InsertTab(tab, DropTarget::Today(space(), 0), model_->NowMs())
          .value();
  const std::string work = model_->CreateContainer("Work", "");
  // An unknown container moves nothing.
  EXPECT_FALSE(model_->SetRowContainers({a}, "no-such-container"));
  EXPECT_TRUE(model_->tree().Get(a)->nav_state);
  EXPECT_TRUE(window_->reloaded_.empty());

  ASSERT_TRUE(model_->SetRowContainers({a}, work));
  EXPECT_EQ(model_->tree().Get(a)->container_id, work);
  EXPECT_EQ(model_->tree().Get(a)->nav_state, std::nullopt);
  EXPECT_EQ(window_->reloaded_, std::vector<std::string>{a});
  // Already there: nothing reloads.
  ASSERT_TRUE(model_->SetRowContainers({a}, work));
  EXPECT_EQ(window_->reloaded_.size(), 1u);
}

TEST_F(CluModelServiceTest, ARemovedContainerFreesItsTabsAndItsDataGoes) {
  std::vector<std::string> erased;
  bool gone = false;
  const auto eraser = [&](const std::string& id,
                          base::OnceCallback<void(bool)> done) {
    erased.push_back(id);
    std::move(done).Run(gone);
  };
  model_->SetContainerEraser(base::BindLambdaForTesting(eraser));
  const std::string a = Today("https://a.test/");
  const std::string work = model_->CreateContainer("Work", "");
  ASSERT_TRUE(model_->SetContainerSite("shop.test", work));
  ASSERT_TRUE(model_->SetSpaceContainer(space(), work));
  ASSERT_TRUE(model_->SetRowContainers({a}, work));
  EXPECT_FALSE(model_->RemoveContainer("no-such-container"));
  ASSERT_TRUE(model_->RemoveContainer(work));

  EXPECT_EQ(model_->tree().Get(a)->container_id, "");
  EXPECT_EQ(window_->reloaded_, (std::vector<std::string>{a, a}));
  EXPECT_EQ(window_->removed_containers_, std::vector<std::string>{work});
  EXPECT_FALSE(model_->containers().Find(work));
  EXPECT_FALSE(model_->containers().RuleFor(GURL("https://shop.test/")));
  EXPECT_EQ(model_->containers().SpaceDefault(space()), "");
  EXPECT_EQ(erased, std::vector<std::string>{work});

  // Its storage was in use, so the next launch deletes it, and only once.
  Restart();
  gone = true;
  model_->SetContainerEraser(base::BindLambdaForTesting(eraser));
  EXPECT_EQ(erased, (std::vector<std::string>{work, work}));
  Restart();
  model_->SetContainerEraser(base::BindLambdaForTesting(eraser));
  EXPECT_EQ(erased.size(), 2u);
}

// A closed tab keeps its container's id. When that container is gone, the tab comes back without one: never in another.
TEST_F(CluModelServiceTest, AClosedTabComesBackInItsContainer) {
  const std::string a = Today("https://a.test/");
  const std::string work = model_->CreateContainer("Work", "");
  ASSERT_TRUE(model_->SetRowContainers({a}, work));
  model_->CloseRow(a, std::nullopt);
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Get(a)->container_id, work);

  model_->CloseRow(a, std::nullopt);
  ASSERT_TRUE(model_->RemoveContainer(work));
  ASSERT_TRUE(Reopen());
  EXPECT_EQ(model_->tree().Get(a)->container_id, "");
}

TEST_F(CluModelServiceTest, RowsLeaveTheirContainerForAnotherProfile) {
  const std::string a = Today("https://a.test/");
  const std::string work = model_->CreateContainer("Work", "");
  ASSERT_TRUE(model_->SetRowContainers({a}, work));
  model_->SetSpaces({model_->spaces()[0], SpaceOf(kOtherSpace, "Other")});
  CluModelService::MovedRows rows = model_->TakeSubtree(a);
  ASSERT_EQ(rows.nodes.size(), 1u);
  ASSERT_TRUE(
      model_->AddSubtree(std::move(rows), DropTarget::Today(kOtherSpace, 0))
          .has_value());
  EXPECT_EQ(model_->tree().Get(a)->container_id, "");
}

}  // namespace
}  // namespace clu
