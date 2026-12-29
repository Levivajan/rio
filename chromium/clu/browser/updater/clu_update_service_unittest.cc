// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_update_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/power_monitor_test.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// Stands in for Sparkle: records what the service asked for and lets the test send Sparkle's events.
class FakeDriver : public CluUpdateDriver {
 public:
  struct Log {
    int starts = 0;
    int checks = 0;
    int installs = 0;
    // Every SetAutomatic() value, in order.
    std::vector<bool> automatic;
    // Every SetDownloads() value, in order.
    std::vector<bool> downloads;
    // FetchFeed() calls and the one waiting for its answer.
    int fetches = 0;
    FeedCallback fetch;
    int replaces = 0;
    // What ReplaceReadyUpdate() answers.
    bool replace_ok = true;
    raw_ptr<Client> client = nullptr;
  };

  FakeDriver(Log* log, bool starts) : log_(log), starts_(starts) {}

  bool Start(Client* client) override {
    ++log_->starts;
    log_->client = starts_ ? client : nullptr;
    return starts_;
  }
  void CheckNow() override { ++log_->checks; }
  bool InstallNow() override {
    ++log_->installs;
    return true;
  }
  void SetAutomatic(bool automatic) override {
    log_->automatic.push_back(automatic);
  }
  void SetDownloads(bool downloads) override {
    log_->downloads.push_back(downloads);
  }
  void FetchFeed(FeedCallback callback) override {
    ++log_->fetches;
    log_->fetch = std::move(callback);
  }
  base::TimeDelta CheckInterval() const override { return base::Hours(1); }
  bool ReplaceReadyUpdate() override {
    ++log_->replaces;
    return log_->replace_ok;
  }

 private:
  raw_ptr<Log> log_;
  const bool starts_;
};

class CluUpdateServiceTest : public testing::Test {
 protected:
  void SetUp() override {
    clock_.SetNow(base::Time::FromMillisecondsSinceUnixEpoch(1'800'000'000'000));
    service().SetClockForTesting(&clock_);
    subscription_ = service().AddObserver(
        base::BindRepeating([](int* n) { ++*n; }, &changes_));
  }

  void TearDown() override {
    subscription_ = {};
    service().ResetForTesting();
    service().SetAutomatic(true);
    service().SetClockForTesting(nullptr);
  }

  CluUpdateService& service() { return CluUpdateService::Get(); }

  void UseDriver(bool starts) {
    service().SetDriverForTesting(std::make_unique<FakeDriver>(&log_, starts));
  }

  CluUpdateService::ToastCallback Toasts() {
    return base::BindRepeating(
        [](std::vector<std::string>* toasts, const std::string& text) {
          toasts->push_back(text);
        },
        &toasts_);
  }

  // Moves the test clock and the task time together.
  void Advance(base::TimeDelta delta) {
    clock_.Advance(delta);
    task_environment_.FastForwardBy(delta);
  }

  // Answers the waiting FetchFeed() with these builds (no minimum macOS).
  void AnswerFeed(std::optional<std::vector<std::string>> builds) {
    ASSERT_TRUE(log_.fetch);
    std::optional<std::vector<FeedItem>> items;
    if (builds) {
      items.emplace();
      for (const std::string& build : *builds) {
        items->push_back({build, "159.0.8154.55", ""});
      }
    }
    std::move(log_.fetch).Run(std::move(items));
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::SimpleTestClock clock_;
  FakeDriver::Log log_;
  std::vector<std::string> toasts_;
  int changes_ = 0;
  base::CallbackListSubscription subscription_;
};

// General, "Automatically update Rio" (general.autoUpdate): a value set before the updater starts reaches it at the
// start, later changes reach it at once, and a build that cannot update is never asked.
TEST_F(CluUpdateServiceTest, AutomaticUpdatesFollowTheSettingBeforeAndAfterStart) {
  EXPECT_TRUE(service().automatic());
  service().SetAutomatic(false);
  UseDriver(/*starts=*/false);
  EXPECT_TRUE(log_.automatic.empty());

  UseDriver(/*starts=*/true);
  EXPECT_EQ(std::vector<bool>({false}), log_.automatic);
  service().SetAutomatic(true);
  service().SetAutomatic(false);
  EXPECT_EQ(std::vector<bool>({false, true, false}), log_.automatic);
  EXPECT_FALSE(service().automatic());
  // A check the user asks for still runs with automatic updates off.
  EXPECT_EQ(UpdateCheckOutcome::kChecking, service().Check(Toasts()));
  EXPECT_EQ(1, log_.checks);
}

// With automatic updates off, "Check for Updates…" still downloads what it finds, so the cycle ends with Rio's
// Relaunch card instead of the updater's own alert; the next cycle follows the setting again. About starts no check
// then, since its check would download and install on quit.
TEST_F(CluUpdateServiceTest, AUserCheckWithAutomaticOffDownloadsForThatCycle) {
  service().SetAutomatic(false);
  UseDriver(/*starts=*/true);
  EXPECT_EQ(UpdateCheckOutcome::kChecking, service().Check(Toasts()));
  EXPECT_EQ(1, log_.checks);
  EXPECT_EQ(std::vector<bool>({true}), log_.downloads);

  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  EXPECT_EQ(std::vector<bool>({true, false}), log_.downloads);
  EXPECT_EQ(UpdateStatus::kReady, service().Snapshot().status);
  EXPECT_NE(std::ranges::find(toasts_, "Downloading Rio 158.0.8127.18 (build 1350)…"),
            toasts_.end());
  EXPECT_TRUE(service().Install());
  EXPECT_EQ(std::vector<bool>({false}), log_.automatic);

  // About with automatic updates off: no check, no download, and the state known so far.
  service().ResetForTesting();
  log_ = {};
  UseDriver(/*starts=*/true);
  std::vector<std::string> states;
  auto report = base::BindRepeating(
      [](std::vector<std::string>* out, const std::string& state,
         const std::string&) { out->push_back(state); },
      &states);
  ASSERT_TRUE(service().CheckFromAbout(report));
  EXPECT_EQ(0, log_.checks);
  EXPECT_TRUE(log_.downloads.empty());
  EXPECT_EQ(UpdateStatus::kIdle, service().Snapshot().status);
  EXPECT_EQ(states, (std::vector<std::string>{"disabled"}));

  // With automatic updates on, About checks and downloads through the setting itself.
  service().SetAutomatic(true);
  states.clear();
  ASSERT_TRUE(service().CheckFromAbout(report));
  EXPECT_EQ(1, log_.checks);
  EXPECT_TRUE(log_.downloads.empty());
  log_.client->OnUpdateNotFound();
  log_.client->OnCycleFinished();
  EXPECT_EQ(states.back(), "updated");
  EXPECT_EQ(UpdateCheckOutcome::kChecking, service().Check(Toasts()));
  log_.client->OnUpdateNotFound();
  log_.client->OnCycleFinished();
  EXPECT_TRUE(log_.downloads.empty());
}

TEST_F(CluUpdateServiceTest, ABuildThatCannotUpdateStaysUnavailable) {
  UseDriver(/*starts=*/false);
  EXPECT_EQ(1, log_.starts);
  EXPECT_FALSE(service().available());
  EXPECT_EQ(UpdateStatus::kUnavailable, service().Snapshot().status);

  EXPECT_EQ(UpdateCheckOutcome::kUnavailable, service().Check(Toasts()));
  EXPECT_EQ(0, log_.checks);
  EXPECT_EQ(std::vector<std::string>{"Updates are off in this copy of Rio"},
            toasts_);
  EXPECT_FALSE(service().Install());
  EXPECT_EQ(0, log_.installs);
}

TEST_F(CluUpdateServiceTest, AUserCheckRunsOnceAndToastsItsResult) {
  UseDriver(/*starts=*/true);
  ASSERT_TRUE(service().available());
  changes_ = 0;

  EXPECT_EQ(UpdateCheckOutcome::kChecking, service().Check(Toasts()));
  EXPECT_EQ(1, log_.checks);
  EXPECT_EQ(UpdateStatus::kChecking, service().Snapshot().status);
  EXPECT_GE(changes_, 1);
  // Sparkle reports the check it was asked for, and a second click joins it.
  log_.client->OnCheckStarted();
  EXPECT_EQ(UpdateCheckOutcome::kBusy, service().Check(Toasts()));
  EXPECT_EQ(1, log_.checks);

  clock_.Advance(base::Seconds(2));
  log_.client->OnUpdateNotFound();
  log_.client->OnCycleFinished();
  EXPECT_EQ((std::vector<std::string>{"Rio is already checking for updates",
                                      "Rio is up to date"}),
            toasts_);
  EXPECT_EQ(UpdateStatus::kUpToDate, service().Snapshot().status);
  EXPECT_EQ(1'800'000'002'000.0, service().Snapshot().checked_at);
}

TEST_F(CluUpdateServiceTest, AScheduledCheckFindsAnUpdateQuietlyAndRelaunchInstallsIt) {
  UseDriver(/*starts=*/true);
  EXPECT_FALSE(service().Install());
  EXPECT_EQ(0, log_.installs);

  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  EXPECT_EQ(UpdateStatus::kDownloading, service().Snapshot().status);
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  EXPECT_TRUE(toasts_.empty());
  EXPECT_EQ(UpdateStatus::kReady, service().Snapshot().status);
  EXPECT_EQ("158.0.8127.18 (build 1350)", service().Snapshot().version);

  // A check while one is ready starts nothing and says why.
  EXPECT_EQ(UpdateCheckOutcome::kReady, service().Check(Toasts()));
  EXPECT_EQ(0, log_.checks);
  EXPECT_EQ(std::vector<std::string>{
                "Relaunch Rio to install the update"},
            toasts_);

  EXPECT_TRUE(service().Install());
  EXPECT_EQ(1, log_.installs);
}

// Settings' Relaunch installs a ready update through the driver; with none ready it hands back false, and the caller
// relaunches through Chromium.
TEST_F(CluUpdateServiceTest, SettingsRelaunchInstallsOnlyAReadyUpdate) {
  EXPECT_FALSE(RelaunchForUpdate());
  UseDriver(/*starts=*/true);
  EXPECT_FALSE(RelaunchForUpdate());
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  EXPECT_FALSE(RelaunchForUpdate());
  EXPECT_EQ(0, log_.installs);
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_TRUE(RelaunchForUpdate());
  EXPECT_EQ(1, log_.installs);
}

// The browser's before-install step (keeping the session as chrome::AttemptRestart()
// does) runs right before the driver installs, and only when an update is ready.
TEST_F(CluUpdateServiceTest, InstallRunsTheBeforeInstallStepFirst) {
  std::vector<int> installs_seen;
  service().SetBeforeInstall(base::BindRepeating(
      [](std::vector<int>* seen, const FakeDriver::Log* log) {
        seen->push_back(log->installs);
      },
      &installs_seen, &log_));
  UseDriver(/*starts=*/true);
  EXPECT_FALSE(service().Install());
  EXPECT_FALSE(RelaunchForUpdate());
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  EXPECT_FALSE(RelaunchForUpdate());
  EXPECT_TRUE(installs_seen.empty());

  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_TRUE(RelaunchForUpdate());
  EXPECT_EQ(std::vector<int>({0}), installs_seen);
  EXPECT_EQ(1, log_.installs);
  service().SetBeforeInstall(base::RepeatingClosure());
}

// Install() publishes app.update.installing, which keeps Restart to update disabled while
// Rio quits; a cancelled quit (a page's "Stay") clears it, and Install() runs again (Sparkle allows a second call).
TEST_F(CluUpdateServiceTest, ACancelledQuitClearsInstalling) {
  UseDriver(/*starts=*/true);
  changes_ = 0;
  service().OnQuitCancelled();
  EXPECT_EQ(0, changes_);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_FALSE(service().Snapshot().installing);

  changes_ = 0;
  EXPECT_TRUE(service().Install());
  EXPECT_TRUE(service().Snapshot().installing);
  EXPECT_EQ(1, changes_);
  service().OnQuitCancelled();
  EXPECT_FALSE(service().Snapshot().installing);
  EXPECT_EQ(2, changes_);
  EXPECT_EQ("ready", UpdateStatusName(service().Snapshot().status));

  EXPECT_TRUE(service().Install());
  EXPECT_EQ(2, log_.installs);
  EXPECT_TRUE(service().Snapshot().installing);
}

// The Mac quit can stop before closing any window (the downloads in progress
// prompt answered "wait", the hold-to-quit panel let go) and sends no chrome::OnClosingAllBrowsers(false). With no
// quit started kInstallQuitGrace after Install(), installing clears and Restart to update works again.
TEST_F(CluUpdateServiceTest, AQuitThatNeverStartsClearsInstalling) {
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");

  changes_ = 0;
  EXPECT_TRUE(service().Install());
  task_environment_.FastForwardBy(CluUpdateService::kInstallQuitGrace -
                                  base::Milliseconds(1));
  EXPECT_TRUE(service().Snapshot().installing);
  EXPECT_EQ(1, changes_);
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(service().Snapshot().installing);
  EXPECT_EQ(2, changes_);
  EXPECT_EQ("ready", UpdateStatusName(service().Snapshot().status));

  // The grace counts from the latest click: an earlier click's check does nothing.
  EXPECT_TRUE(service().Install());
  task_environment_.FastForwardBy(CluUpdateService::kInstallQuitGrace / 2);
  service().OnQuitCancelled();
  EXPECT_TRUE(service().Install());
  task_environment_.FastForwardBy(CluUpdateService::kInstallQuitGrace / 2);
  EXPECT_TRUE(service().Snapshot().installing);
  task_environment_.FastForwardBy(CluUpdateService::kInstallQuitGrace / 2);
  EXPECT_FALSE(service().Snapshot().installing);
  EXPECT_EQ(3, log_.installs);
}

// A quit that started (every window closing) keeps installing set past the grace; a page's "Stay" still clears it.
TEST_F(CluUpdateServiceTest, AStartedQuitKeepsInstallingUntilCancelled) {
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");

  EXPECT_TRUE(service().Install());
  service().OnQuitStarted();
  task_environment_.FastForwardBy(CluUpdateService::kInstallQuitGrace * 3);
  EXPECT_TRUE(service().Snapshot().installing);
  service().OnQuitCancelled();
  EXPECT_FALSE(service().Snapshot().installing);

  // A started quit from before the next click does not count for it.
  EXPECT_TRUE(service().Install());
  task_environment_.FastForwardBy(CluUpdateService::kInstallQuitGrace);
  EXPECT_FALSE(service().Snapshot().installing);
}

// Closing the update card publishes app.update.dismissed and leaves the update to install.
TEST_F(CluUpdateServiceTest, DismissPublishesAndTheUpdateStillInstalls) {
  UseDriver(/*starts=*/true);
  EXPECT_FALSE(service().Dismiss());
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  const int before = changes_;
  EXPECT_TRUE(service().Dismiss());
  EXPECT_EQ(before + 1, changes_);
  EXPECT_TRUE(service().Snapshot().dismissed);
  EXPECT_EQ("build 8127.18.1350", service().dismissed_version());
  EXPECT_TRUE(service().Install());
  EXPECT_EQ(1, log_.installs);

  log_.client->OnUpdateReady("8127.18.1360", "158.0.8127.18");
  EXPECT_FALSE(service().Snapshot().dismissed);
}

TEST_F(CluUpdateServiceTest, AStoredDismissalLoadsAndPublishesOnce) {
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  const int before = changes_;
  service().LoadDismissedVersion("build 8127.18.1350", clock_.Now());
  EXPECT_TRUE(service().Snapshot().dismissed);
  EXPECT_EQ(before + 1, changes_);
  service().LoadDismissedVersion("build 8127.18.1350", clock_.Now());
  EXPECT_EQ(before + 1, changes_);
}

// Sparkle checks nothing while its update waits, so the service reads the feed every interval itself. Nothing
// newer, or a feed it cannot read, waits for the next interval; a newer build replaces the waiting one, which downloads
// it in a new cycle and ends ready with the newer build. The Relaunch button works for whichever build is ready.
TEST_F(CluUpdateServiceTest, WhileAnUpdateWaitsANewerBuildReplacesIt) {
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8154.55.1981", "159.0.8154.55");
  log_.client->OnUpdateReady("8154.55.1981", "159.0.8154.55");
  log_.client->OnCycleFinished();
  EXPECT_EQ(UpdateStatus::kReady, service().Snapshot().status);

  Advance(base::Minutes(59));
  EXPECT_EQ(0, log_.fetches);
  Advance(base::Minutes(1));
  EXPECT_EQ(1, log_.fetches);
  AnswerFeed(std::vector<std::string>{"8154.55.1981", "8127.41.1972"});
  EXPECT_EQ(0, log_.replaces);
  EXPECT_EQ(UpdateStatus::kReady, service().Snapshot().status);

  // The feed cannot be read: tried again an interval later.
  Advance(base::Hours(1));
  EXPECT_EQ(2, log_.fetches);
  AnswerFeed(std::nullopt);
  EXPECT_EQ(0, log_.replaces);
  Advance(base::Hours(1));
  EXPECT_EQ(3, log_.fetches);

  const int before = changes_;
  AnswerFeed(std::vector<std::string>{"8154.55.1993", "8154.55.1981", "junk"});
  EXPECT_EQ(1, log_.replaces);
  EXPECT_GT(changes_, before);
  UpdateSnapshot now = service().Snapshot();
  EXPECT_EQ(UpdateStatus::kDownloading, now.status);
  EXPECT_EQ("159.0.8154.55 (build 1993)", now.version);
  // Nothing waits to install now: Relaunch falls back to a plain relaunch.
  EXPECT_FALSE(service().Install());
  Advance(base::Hours(3));
  EXPECT_EQ(3, log_.fetches);

  // The dropped cycle ends with an error that says nothing; the driver's new check downloads 1993.
  log_.client->OnUpdateError("the installer went away");
  log_.client->OnCycleFinished();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8154.55.1993", "159.0.8154.55");
  log_.client->OnUpdateReady("8154.55.1993", "159.0.8154.55");
  log_.client->OnCycleFinished();
  EXPECT_TRUE(toasts_.empty());
  now = service().Snapshot();
  EXPECT_EQ(UpdateStatus::kReady, now.status);
  EXPECT_EQ("159.0.8154.55 (build 1993)", now.version);
  EXPECT_TRUE(service().Install());
  EXPECT_EQ(1, log_.installs);
  service().OnQuitCancelled();

  // And the feed is read again while 1993 waits.
  Advance(base::Hours(1));
  EXPECT_EQ(4, log_.fetches);
}

// The feed is read only while an update waits with automatic updates on, and not while Rio quits into it; a replace
// the driver refuses keeps the waiting update.
TEST_F(CluUpdateServiceTest, TheFeedIsReadOnlyWhileAnUpdateWaitsWithAutomaticOn) {
  UseDriver(/*starts=*/true);
  Advance(base::Hours(3));
  EXPECT_EQ(0, log_.fetches);

  service().SetAutomatic(false);
  service().Check(Toasts());
  log_.client->OnUpdateFound("8154.55.1981", "159.0.8154.55");
  log_.client->OnUpdateReady("8154.55.1981", "159.0.8154.55");
  log_.client->OnCycleFinished();
  Advance(base::Hours(3));
  EXPECT_EQ(0, log_.fetches);

  service().SetAutomatic(true);
  Advance(base::Hours(1));
  EXPECT_EQ(1, log_.fetches);
  log_.replace_ok = false;
  AnswerFeed(std::vector<std::string>{"8154.55.1993"});
  EXPECT_EQ(1, log_.replaces);
  EXPECT_EQ(UpdateStatus::kReady, service().Snapshot().status);
  EXPECT_EQ("159.0.8154.55 (build 1981)", service().Snapshot().version);

  // Quitting into the update: no read until the quit is cancelled.
  EXPECT_TRUE(service().Install());
  service().OnQuitStarted();
  Advance(base::Hours(2));
  EXPECT_EQ(1, log_.fetches);
  service().OnQuitCancelled();
  Advance(base::Hours(1));
  EXPECT_EQ(2, log_.fetches);

  // A feed answer that arrives after automatic updates went off does nothing.
  service().SetAutomatic(false);
  log_.replace_ok = true;
  AnswerFeed(std::vector<std::string>{"8154.55.1993"});
  EXPECT_EQ(1, log_.replaces);
  EXPECT_EQ(UpdateStatus::kReady, service().Snapshot().status);
}

// A closed card comes back after a day in a Rio that keeps running: the service publishes the change then.
TEST_F(CluUpdateServiceTest, AClosedCardComesBackAfterADay) {
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_TRUE(service().Dismiss());
  EXPECT_EQ(clock_.Now(), service().dismissed_at());
  const int before = changes_;
  Advance(kUpdateDismissalLifetime - base::Minutes(1));
  EXPECT_TRUE(service().Snapshot().dismissed);
  EXPECT_EQ(before, changes_);
  Advance(base::Minutes(1));
  EXPECT_FALSE(service().Snapshot().dismissed);
  EXPECT_EQ(before + 1, changes_);

  // A stored dismissal with its time: hidden for the rest of its day. Without a time: not hidden.
  service().ResetForTesting();
  UseDriver(/*starts=*/true);
  service().LoadDismissedVersion("build 8127.18.1350",
                                 clock_.Now() - base::Hours(20));
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_TRUE(service().Snapshot().dismissed);
  const int loaded = changes_;
  Advance(base::Hours(4));
  EXPECT_FALSE(service().Snapshot().dismissed);
  EXPECT_EQ(loaded + 1, changes_);

  service().ResetForTesting();
  UseDriver(/*starts=*/true);
  service().LoadDismissedVersion("build 8127.18.1350", base::Time());
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_FALSE(service().Snapshot().dismissed);
}

// A Mac that sleeps stops TimeTicks, not the wall clock. A night asleep still counts toward the closed
// card's day and the feed's interval, so a Rio that keeps running shows the card and reads the feed on waking.
TEST_F(CluUpdateServiceTest, AClosedCardAndTheFeedReadCountTheTimeTheMacSleeps) {
  base::test::ScopedPowerMonitorTestSource power;
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  EXPECT_TRUE(service().Dismiss());
  const int before = changes_;
  Advance(base::Minutes(30));
  EXPECT_EQ(0, log_.fetches);

  // Asleep for the rest of the day: the wall clock moves, task time does not, and nothing is published yet.
  power.GenerateSuspendEvent();
  clock_.Advance(kUpdateDismissalLifetime);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(before, changes_);
  EXPECT_EQ(0, log_.fetches);
  power.GenerateResumeEvent();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(service().Snapshot().dismissed);
  EXPECT_EQ(before + 1, changes_);
  EXPECT_EQ(1, log_.fetches);

  // The next read is an interval after this one, on the wall clock too.
  AnswerFeed(std::vector<std::string>{"8127.18.1350"});
  Advance(base::Hours(1) - base::Minutes(1));
  EXPECT_EQ(1, log_.fetches);
  Advance(base::Minutes(1));
  EXPECT_EQ(2, log_.fetches);
}

TEST_F(CluUpdateServiceTest, ErrorsReachOnlyTheUserWhoAsked) {
  UseDriver(/*starts=*/true);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateError("feed unreachable");
  EXPECT_TRUE(toasts_.empty());
  EXPECT_EQ(UpdateStatus::kIdle, service().Snapshot().status);

  service().Check(Toasts());
  log_.client->OnUpdateError("feed unreachable");
  log_.client->OnUpdateError("the same failure, reported again");
  EXPECT_EQ(std::vector<std::string>{
                "Couldn't check for updates"},
            toasts_);
  EXPECT_EQ(UpdateStatus::kError, service().Snapshot().status);
}

// About Rio checks quietly and shows what the check found; a feed it cannot reach (not published yet) shows
// nothing rather than an error.
TEST_F(CluUpdateServiceTest, AboutChecksQuietlyAndShowsNoErrorForAnUnreachableFeed) {
  std::vector<std::string> states;
  auto report = base::BindRepeating(
      [](std::vector<std::string>* out, const std::string& state,
         const std::string& version) {
        out->push_back(version.empty() ? state : state + " " + version);
      },
      &states);
  UseDriver(/*starts=*/false);
  EXPECT_FALSE(service().CheckFromAbout(report));

  UseDriver(/*starts=*/true);
  ASSERT_TRUE(CheckForUpdatesFromAbout(report));
  EXPECT_EQ(log_.checks, 1);
  log_.client->OnCheckStarted();
  log_.client->OnUpdateError("the feed answered 404");
  log_.client->OnCycleFinished();
  EXPECT_EQ(states, (std::vector<std::string>{"checking", "checking", "disabled"}));
  EXPECT_TRUE(toasts_.empty());

  // Settled: later events reach About no more. A new visit checks again and finds nothing new.
  states.clear();
  ASSERT_TRUE(service().CheckFromAbout(report));
  EXPECT_EQ(log_.checks, 2);
  log_.client->OnUpdateNotFound();
  log_.client->OnCycleFinished();
  EXPECT_EQ(states.back(), "updated");
  const size_t seen = states.size();
  log_.client->OnCheckStarted();
  EXPECT_EQ(states.size(), seen);

  // An update that is ready shows Relaunch, and a visit while it is ready starts no check.
  states.clear();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  ASSERT_TRUE(service().CheckFromAbout(report));
  EXPECT_EQ(log_.checks, 2);
  EXPECT_EQ(states, (std::vector<std::string>{"nearly-updated 158.0.8127.18 (build 1350)"}));
  EXPECT_TRUE(toasts_.empty());
}

TEST_F(CluUpdateServiceTest, StartsOnceAndResetsForTheNextTest) {
  UseDriver(/*starts=*/true);
  service().EnsureStarted();
  EXPECT_EQ(1, log_.starts);
  service().ResetForTesting();
  EXPECT_FALSE(service().available());
}

}  // namespace
}  // namespace clu
