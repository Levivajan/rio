// Copyright 2026 The Rio Authors. All rights reserved.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/apple/bundle_locations.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "base/version_info/version_info.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/common/pref_names.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_prefs.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_crash_notice.h"
#include "clu/browser/ui/webui/clu_platform_handler.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/browser/updater/clu_update_service.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"

// What Clu
// does with Sparkle's events, in the real frame WebUI and command path. Sparkle itself is not in a test build (the
// package adds it), so these drive CluUpdateService through a fake driver; scripts/chromium/update-smoke.sh proves
// the real Sparkle update from one package to a newer one through a feed on 127.0.0.1.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kWaitForSelector[] = R"(
  new Promise(resolve => {
    const check = () => document.querySelector($1) ? resolve(true)
                                                     : setTimeout(check, 20);
    check();
  }))";

constexpr char kRelaunch[] = "[data-update-relaunch]";

// Settings' About page: waits until its Relaunch button shows, then clicks it. The page sits in nested shadow roots.
constexpr char kClickAboutRelaunch[] = R"(
  new Promise(resolve => {
    const find = (node) => {
      if (node.localName === 'settings-about-page') return node;
      for (const child of [...(node.shadowRoot ? node.shadowRoot.children : []),
                           ...(node.children || [])]) {
        const found = find(child);
        if (found) return found;
      }
      return null;
    };
    const tick = () => {
      const about = find(document.documentElement);
      const button = about && about.shadowRoot &&
                     about.shadowRoot.querySelector('#relaunch');
      if (!button || button.hidden) return setTimeout(tick, 50);
      button.click();
      resolve(true);
    };
    tick();
  }))";
constexpr char kDismiss[] = "[data-update-dismiss]";

// Settings' About page: waits until its text names the version $1, then hands back that text.
constexpr char kAboutTextWith[] = R"(
  new Promise(resolve => {
    const find = (node) => {
      if (node.localName === 'settings-about-page') return node;
      for (const child of [...(node.shadowRoot ? node.shadowRoot.children : []),
                           ...(node.children || [])]) {
        const found = find(child);
        if (found) return found;
      }
      return null;
    };
    const tick = () => {
      const about = find(document.documentElement);
      const text = about && about.shadowRoot ? about.shadowRoot.textContent : '';
      if (!text.includes($1)) return setTimeout(tick, 50);
      resolve(text);
    };
    tick();
  }))";

class FakeUpdateDriver : public CluUpdateDriver {
 public:
  struct Log {
    int checks = 0;
    int installs = 0;
    // Local State's kWasRestarted when the last install ran: the session was kept first.
    bool was_restarted_at_install = false;
    // Every SetAutomatic() value, in order.
    std::vector<bool> automatic;
    // How often the feed is read while an update waits, what it holds, and the replaces asked for.
    base::TimeDelta interval = base::Hours(1);
    std::optional<std::vector<FeedItem>> feed;
    int fetches = 0;
    int replaces = 0;
    raw_ptr<Client> client = nullptr;
  };

  explicit FakeUpdateDriver(Log* log) : log_(log) {}

  bool Start(Client* client) override {
    log_->client = client;
    return true;
  }
  void CheckNow() override { ++log_->checks; }
  bool InstallNow() override {
    ++log_->installs;
    log_->was_restarted_at_install =
        g_browser_process->local_state()->GetBoolean(prefs::kWasRestarted);
    return true;
  }
  void SetAutomatic(bool automatic) override {
    log_->automatic.push_back(automatic);
  }
  void FetchFeed(FeedCallback callback) override {
    ++log_->fetches;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), log_->feed));
  }
  base::TimeDelta CheckInterval() const override { return log_->interval; }
  bool ReplaceReadyUpdate() override {
    ++log_->replaces;
    return true;
  }

 private:
  raw_ptr<Log> log_;
};

class CluUpdateBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(content::WaitForLoadStop(shell().frame_contents()));
    // The window posts the updater's start; let it run with the test build's (absent) Sparkle first.
    base::RunLoop().RunUntilIdle();
  }

  void TearDownOnMainThread() override {
    CluAppSettings::Get()->SetGlobal(kAutoUpdateKey, base::Value(true));
    CluUpdateService::Get().ResetForTesting();
    g_browser_process->local_state()->ClearPref(kCluUpdateDismissedVersionPref);
    g_browser_process->local_state()->ClearPref(kCluUpdateDismissedAtPref);
    g_browser_process->local_state()->ClearPref(prefs::kWasRestarted);
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluShell& shell() { return *CluShell::From(browser()); }
  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  content::WebContents* frame() { return shell().frame_contents(); }

  void UseFakeDriver() {
    CluUpdateService::Get().SetDriverForTesting(
        std::make_unique<FakeUpdateDriver>(&log_));
    ASSERT_TRUE(log_.client);
  }

  base::DictValue Update(CluWindowState& state) {
    const base::DictValue current = state.CurrentState();
    const base::DictValue* update = current.FindDict("app")->FindDict("update");
    return update ? update->Clone() : base::DictValue();
  }

  std::string Status() {
    const base::DictValue update = Update(window());
    const std::string* status = update.FindString("status");
    return status ? *status : std::string();
  }

  // The newest toast's text, or empty. Toasts expire, so tests look at the newest right after each event.
  std::string LastToast() {
    const std::vector<std::string> toasts = Toasts();
    return toasts.empty() ? std::string() : toasts.back();
  }

  std::vector<std::string> Toasts() {
    std::vector<std::string> texts;
    const base::DictValue state = window().CurrentState();
    const base::ListValue* toasts = state.FindDict("windows")
                                        ->FindDict(window().window_id())
                                        ->FindList("toasts");
    for (const base::Value& toast : *toasts) {
      texts.push_back(*toast.GetDict().FindString("text"));
    }
    return texts;
  }

  bool FrameShowsRelaunch() {
    return content::EvalJs(frame(), content::JsReplace(
                                        "!!document.querySelector($1)",
                                        kRelaunch))
        .ExtractBool();
  }

  FakeUpdateDriver::Log log_;
};

// A test build has no Sparkle and no feed: no updater, no menu item or palette row, no button, and the bridge says so.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateABuildWithoutAFeedHasNoUpdater) {
  EXPECT_EQ("unavailable", Status());
  EXPECT_FALSE(CluUpdateService::Get().available());
  EXPECT_FALSE(window().CanRunCommand("platform.checkForUpdates"));
  EXPECT_FALSE(window().RunCommand("platform.checkForUpdates"));

  CluPlatformHandler handler(window().GetWeakPtr());
  CallFuture checked;
  handler.CheckForUpdates(checked.GetCallback());
  ASSERT_TRUE(checked.Get()->is_value_json());
  EXPECT_EQ(R"({"status":"unavailable"})", checked.Get()->get_value_json());
  CallFuture installed;
  handler.InstallUpdate(installed.GetCallback());
  EXPECT_EQ(R"({"status":"not-ready"})", installed.Get()->get_value_json());
  EXPECT_FALSE(FrameShowsRelaunch());
}

// A scheduled check finds an update, downloads it quietly (no toast) and every window offers Relaunch; clicking it in
// the sidebar installs through the updater.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAReadyUpdateShowsRelaunchAndInstalls) {
  UseFakeDriver();
  EXPECT_EQ("idle", Status());
  EXPECT_TRUE(window().CanRunCommand("platform.checkForUpdates"));
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(CluWindowState::GetOrCreate(second));

  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  EXPECT_EQ("downloading", Status());
  EXPECT_FALSE(FrameShowsRelaunch());
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  window().Flush();

  EXPECT_EQ("ready", Status());
  EXPECT_EQ("158.0.8127.18 (build 1350)",
            *Update(window()).FindString("version"));
  EXPECT_EQ(Update(window()), Update(*CluWindowState::GetOrCreate(second)));
  EXPECT_TRUE(Toasts().empty());
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
  EXPECT_EQ("Restart to update",
            content::EvalJs(frame(), content::JsReplace(
                                         "document.querySelector($1)"
                                         ".textContent.trim()",
                                         kRelaunch)));
  // Every build shares the short version, so the card names the build.
  EXPECT_EQ("Rio 158.0.8127.18 (build 1350) installs when you quit.",
            content::EvalJs(frame(),
                            "document.querySelector('.clu-update-detail')"
                            ".textContent.trim()"));

  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kRelaunch)));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
  // A check now starts nothing: the update is ready.
  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  EXPECT_EQ(0, log_.checks);
}

// The sidebar card's close button hides it for this version, stores the version in Local State, and the
// update still installs (on quit, or through the updater's install). A newer ready version shows the card again.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateClosingTheCardHidesItForThisVersionOnly) {
  UseFakeDriver();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  window().Flush();
  EXPECT_EQ(false, *Update(window()).FindBool("dismissed"));
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kDismiss)));

  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kDismiss)));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return CluUpdateService::Get().Snapshot().dismissed;
  }));
  window().Flush();
  EXPECT_EQ(true, *Update(window()).FindBool("dismissed"));
  EXPECT_EQ("ready", Status());
  EXPECT_EQ("build 8127.18.1350", g_browser_process->local_state()->GetString(
                                      kCluUpdateDismissedVersionPref));
  // And when, so the card comes back a day later.
  EXPECT_LT(base::Time::Now() -
                g_browser_process->local_state()->GetTime(
                    kCluUpdateDismissedAtPref),
            base::Minutes(1));
  EXPECT_TRUE(base::test::RunUntil([&] { return !FrameShowsRelaunch(); }));
  // Still installs: Sparkle keeps its quit install, and the updater's install still runs.
  EXPECT_TRUE(CluUpdateService::Get().Install());
  EXPECT_EQ(1, log_.installs);

  log_.client->OnUpdateReady("8127.18.1360", "158.0.8127.18");
  window().Flush();
  EXPECT_EQ(false, *Update(window()).FindBool("dismissed"));
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
}

// A dismissal stored by an earlier run hides the card for the same version; the bridge answers not-ready when
// nothing is ready.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAStoredDismissalHidesTheSameVersion) {
  UseFakeDriver();
  CluPlatformHandler handler(window().GetWeakPtr());
  CallFuture early;
  handler.DismissUpdate(early.GetCallback());
  EXPECT_EQ(R"({"status":"not-ready"})", early.Get()->get_value_json());

  g_browser_process->local_state()->SetString(kCluUpdateDismissedVersionPref,
                                              "build 8127.18.1350");
  g_browser_process->local_state()->SetTime(kCluUpdateDismissedAtPref,
                                            base::Time::Now() - base::Hours(1));
  EnsureUpdatesStarted();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  window().Flush();
  EXPECT_EQ(true, *Update(window()).FindBool("dismissed"));
  EXPECT_FALSE(FrameShowsRelaunch());

  CallFuture again;
  handler.DismissUpdate(again.GetCallback());
  EXPECT_EQ(R"({"status":"dismissed"})", again.Get()->get_value_json());
}

// A dismissal stored without a time once hid its build's card for
// eleven days. A dismissal without a time, or from more than a day ago, hides nothing; the card shows Relaunch.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateADismissalWithoutATimeOrADayOldHidesNoCard) {
  for (const base::Time stored_at :
       {base::Time(), base::Time::Now() - base::Hours(25)}) {
    UseFakeDriver();
    g_browser_process->local_state()->SetString(kCluUpdateDismissedVersionPref,
                                                "build 8127.41.1972");
    g_browser_process->local_state()->SetTime(kCluUpdateDismissedAtPref,
                                              stored_at);
    EnsureUpdatesStarted();
    log_.client->OnCheckStarted();
    log_.client->OnUpdateReady("8127.41.1972", "158.0.8127.41");
    log_.client->OnCycleFinished();
    window().Flush();
    EXPECT_EQ(false, *Update(window()).FindBool("dismissed")) << stored_at;
    EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                                 kWaitForSelector, kRelaunch)));
  }
}

// While 1981 waits, the feed publishes 1993: Rio reads the feed on the updater's schedule, drops the waiting
// update, and the new cycle ends with 1993 ready; the card and Restart to update name 1993 and install it.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateANewerBuildReplacesTheWaitingOne) {
  UseFakeDriver();
  log_.interval = base::Milliseconds(20);
  log_.feed = std::vector<FeedItem>{
      {"8154.55.1981", "159.0.8154.55", ""}};
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8154.55.1981", "159.0.8154.55");
  log_.client->OnUpdateReady("8154.55.1981", "159.0.8154.55");
  log_.client->OnCycleFinished();
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.fetches >= 2; }));
  EXPECT_EQ(0, log_.replaces);
  EXPECT_EQ("ready", Status());

  log_.feed->insert(log_.feed->begin(),
                    FeedItem{"8154.55.1993", "159.0.8154.55", ""});
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.replaces == 1; }));
  window().Flush();
  EXPECT_EQ("downloading", Status());
  EXPECT_EQ("159.0.8154.55 (build 1993)",
            *Update(window()).FindString("version"));
  EXPECT_TRUE(base::test::RunUntil([&] { return !FrameShowsRelaunch(); }));

  log_.client->OnUpdateError("the installer went away");
  log_.client->OnCycleFinished();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8154.55.1993", "159.0.8154.55");
  log_.client->OnUpdateReady("8154.55.1993", "159.0.8154.55");
  log_.client->OnCycleFinished();
  window().Flush();
  EXPECT_EQ("ready", Status());
  EXPECT_TRUE(Toasts().empty());
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
  EXPECT_EQ("Rio 159.0.8154.55 (build 1993) installs when you quit.",
            content::EvalJs(frame(),
                            "document.querySelector('.clu-update-detail')"
                            ".textContent.trim()"));
  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kRelaunch)));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
  EXPECT_EQ(1, log_.replaces);
}

// 1250 and 1310 stored the short version, which every build shares; it names no build, so
// a later build's card still shows.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAShortVersionStoredByAnOlderBuildHidesNoCard) {
  UseFakeDriver();
  g_browser_process->local_state()->SetString(kCluUpdateDismissedVersionPref,
                                              "158.0.8127.18");
  g_browser_process->local_state()->SetTime(kCluUpdateDismissedAtPref,
                                            base::Time::Now());
  EnsureUpdatesStarted();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  window().Flush();
  EXPECT_EQ(false, *Update(window()).FindBool("dismissed"));
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
}

// Feeds may add the publish time to the short version ("158.0.8127.18 from 2026-11-11 2330 UTC") or " (build N)".
// This build keys on sparkle:version and shows the version and the build once; a short version stored by older builds
// still hides nothing.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAFeedShortVersionWithThePublishTimeShowsTheBuild) {
  UseFakeDriver();
  g_browser_process->local_state()->SetString(kCluUpdateDismissedVersionPref,
                                              "158.0.8127.18");
  g_browser_process->local_state()->SetTime(kCluUpdateDismissedAtPref,
                                            base::Time::Now());
  EnsureUpdatesStarted();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1360",
                             "158.0.8127.18 from 2026-11-11 2330 UTC");
  log_.client->OnCycleFinished();
  window().Flush();
  EXPECT_EQ("158.0.8127.18 (build 1360)",
            *Update(window()).FindString("version"));
  EXPECT_EQ(false, *Update(window()).FindBool("dismissed"));
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
  EXPECT_EQ("Rio 158.0.8127.18 (build 1360) installs when you quit.",
            content::EvalJs(frame(),
                            "document.querySelector('.clu-update-detail')"
                            ".textContent.trim()"));
}

// Restart to update stays disabled while Rio quits into the update. A page's "Stay" cancels
// that quit (UnloadController calls chrome::OnClosingAllBrowsers(false)) and the windows come back: app.update.installing
// clears, the button works again, and a second click installs again (Sparkle allows it after a cancelled quit).
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateACancelledQuitReenablesRestartToUpdate) {
  UseFakeDriver();
  EnsureUpdatesStarted();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  window().Flush();
  EXPECT_EQ(false, *Update(window()).FindBool("installing"));
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
  const std::string disabled = content::JsReplace(
      "document.querySelector($1).disabled", kRelaunch);

  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kRelaunch)));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
  window().Flush();
  EXPECT_EQ(true, *Update(window()).FindBool("installing"));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(frame(), disabled).ExtractBool(); }));

  chrome::OnClosingAllBrowsers(false);
  window().Flush();
  EXPECT_EQ(false, *Update(window()).FindBool("installing"));
  EXPECT_EQ("ready", Status());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !content::EvalJs(frame(), disabled).ExtractBool(); }));
  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kRelaunch)));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 2; }));
}

// Sparkle quits through [NSApp terminate:], and -[AppController
// tryToTerminateApplication] can stop before closing any window (the downloads in progress prompt answered "wait",
// the hold-to-quit panel let go) with no chrome::OnClosingAllBrowsers(false). The quit never started, so after the
// grace Restart to update works again in every window; a quit that started (every window closing) keeps it disabled.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAQuitThatNeverStartsReenablesRestartToUpdate) {
  UseFakeDriver();
  EnsureUpdatesStarted();
  CluUpdateService::Get().SetInstallQuitGraceForTesting(base::Seconds(1));
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  window().Flush();
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));
  const std::string disabled = content::JsReplace(
      "document.querySelector($1).disabled", kRelaunch);

  // A started quit: installing stays set past the grace, until the quit is cancelled.
  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kRelaunch)));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
  chrome::OnClosingAllBrowsers(true);
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Seconds(3));
  run_loop.Run();
  window().Flush();
  EXPECT_EQ(true, *Update(window()).FindBool("installing"));
  chrome::OnClosingAllBrowsers(false);
  window().Flush();
  EXPECT_EQ(false, *Update(window()).FindBool("installing"));

  // A quit that never starts: the button comes back by itself.
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !content::EvalJs(frame(), disabled).ExtractBool(); }));
  EXPECT_TRUE(content::ExecJs(
      frame(), content::JsReplace("document.querySelector($1).click()",
                                  kRelaunch)));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 2; }));
  window().Flush();
  EXPECT_EQ(true, *Update(window()).FindBool("installing"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    window().Flush();
    return !*Update(window()).FindBool("installing");
  }));
  EXPECT_EQ("ready", Status());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !content::EvalJs(frame(), disabled).ExtractBool(); }));
}

// Check for Updates… from the menu or the palette asks the updater once and toasts what it found.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateTheMenuCheckToastsItsResult) {
  UseFakeDriver();
  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  EXPECT_EQ(1, log_.checks);
  EXPECT_EQ("checking", Status());
  log_.client->OnCheckStarted();
  log_.client->OnUpdateNotFound();
  log_.client->OnCycleFinished();
  EXPECT_EQ("up-to-date", Status());
  EXPECT_EQ("Rio is up to date", LastToast());

  // A failure toasts for the user's check only.
  const size_t before = Toasts().size();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateError("feed unreachable");
  EXPECT_LE(Toasts().size(), before);
  EXPECT_NE("Couldn't check for updates", LastToast());
  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  log_.client->OnUpdateError("feed unreachable");
  EXPECT_EQ("error", Status());
  EXPECT_EQ("Couldn't check for updates", LastToast());
}

// General, "Automatically update Rio": on by default, and the switch turns Sparkle's scheduled checks and silent
// downloads off and on at once; "Check for Updates…" still checks with it off.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateTheGeneralSwitchDrivesAutomaticUpdates) {
  EXPECT_TRUE(CluAppSettings::Get()->GetBool(kAutoUpdateKey));
  UseFakeDriver();
  EXPECT_EQ(std::vector<bool>({true}), log_.automatic);

  CluAppSettings::Get()->SetGlobal(kAutoUpdateKey, base::Value(false));
  EXPECT_FALSE(CluUpdateService::Get().automatic());
  EXPECT_EQ(std::vector<bool>({true, false}), log_.automatic);
  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  EXPECT_EQ(1, log_.checks);

  // The updater started later (the next launch) gets the stored value.
  log_ = FakeUpdateDriver::Log();
  UseFakeDriver();
  EXPECT_EQ(std::vector<bool>({false}), log_.automatic);

  CluAppSettings::Get()->SetGlobal(kAutoUpdateKey, base::Value(true));
  EXPECT_EQ(std::vector<bool>({false, true}), log_.automatic);
}

// With "Automatically update Rio" off, opening About starts no check, so nothing downloads or installs on quit; it
// shows what is known. "Check for Updates…" still checks, and with the switch on again About checks too.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAboutNeverChecksWithAutomaticUpdatesOff) {
  UseFakeDriver();
  CluAppSettings::Get()->SetGlobal(kAutoUpdateKey, base::Value(false));
  std::vector<std::string> states;
  auto report = base::BindRepeating(
      [](std::vector<std::string>* out, const std::string& state,
         const std::string&) { out->push_back(state); },
      &states);
  ASSERT_TRUE(CheckForUpdatesFromAbout(report));
  EXPECT_EQ(0, log_.checks);
  EXPECT_EQ(states, (std::vector<std::string>{"disabled"}));
  EXPECT_NE("checking", Status());

  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  EXPECT_EQ(1, log_.checks);
  log_.client->OnUpdateNotFound();
  log_.client->OnCycleFinished();
  states.clear();
  ASSERT_TRUE(CheckForUpdatesFromAbout(report));
  EXPECT_EQ(1, log_.checks);
  EXPECT_EQ(states, (std::vector<std::string>{"updated"}));

  CluAppSettings::Get()->SetGlobal(kAutoUpdateKey, base::Value(true));
  ASSERT_TRUE(CheckForUpdatesFromAbout(report));
  EXPECT_EQ(2, log_.checks);
}

// About Rio over a ready update shows Relaunch, and its click installs through the updater (Sparkle's immediate
// install), never through chrome::AttemptRelaunch, whose relaunch would race Sparkle's installer over the bundle.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateAboutRelaunchInstallsThroughTheUpdater) {
  UseFakeDriver();
  CluAppSettings::Get()->SetGlobal(kAutoUpdateKey, base::Value(false));
  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  ASSERT_EQ("ready", Status());

  ASSERT_TRUE(window()
                  .CreateRow(GURL("chrome://settings/help"), std::nullopt, true)
                  .has_value());
  tabs::TabInterface* tab = window().ActiveTab();
  ASSERT_TRUE(tab);
  content::WebContents* about = tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(about));
  EXPECT_EQ(true, content::EvalJs(about, kClickAboutRelaunch));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
  // About started no check of its own over the ready update.
  EXPECT_EQ(1, log_.checks);
}

// Every Rio build shares Chromium's version, so About Rio names the build's CFBundleVersion
// as the update card, Copy Rio Info and the bug form do (FullVersion()): "Version 158.0.8127.18 (8127.18.1360)", and a
// relaunch into an update visibly changes it. A stand-in app bundle carries the CFBundleVersion; the test app may not.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest, CluUpdateAboutNamesTheBuild) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::FilePath app = dir.GetPath().Append("Rio.app");
  ASSERT_TRUE(base::CreateDirectory(app.Append("Contents")));
  ASSERT_TRUE(base::WriteFile(
      app.Append("Contents").Append("Info.plist"),
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<plist version=\"1.0\"><dict>"
      "<key>CFBundleIdentifier</key><string>org.example.rio.test</string>"
      "<key>CFBundleVersion</key><string>8127.18.1360</string>"
      "</dict></plist>\n"));
  base::apple::SetOverrideOuterBundlePath(app);
  base::ScopedClosureRunner restore(base::BindOnce(
      [] { base::apple::SetOverrideOuterBundlePath(base::FilePath()); }));
  const std::string full =
      base::StrCat({version_info::GetVersionNumber(), " (8127.18.1360)"});
  ASSERT_EQ(FullVersion(), full);

  ASSERT_TRUE(window()
                  .CreateRow(GURL("chrome://settings/help"), std::nullopt, true)
                  .has_value());
  tabs::TabInterface* tab = window().ActiveTab();
  ASSERT_TRUE(tab);
  content::WebContents* about = tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(about));
  const std::string text =
      content::EvalJs(about, content::JsReplace(kAboutTextWith, full))
          .ExtractString();
  EXPECT_NE(text.find(base::StrCat({"Version ", full})), std::string::npos)
      << text;
}

// Chrome://flags' Relaunch over a ready update installs through the updater too, never
// through chrome::AttemptRestart(). A restart there would end the test, so the install count proves the route.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateFlagsRelaunchInstallsThroughTheUpdater) {
  UseFakeDriver();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  ASSERT_EQ("ready", Status());

  ASSERT_TRUE(
      window().CreateRow(GURL("chrome://flags"), std::nullopt, true).has_value());
  tabs::TabInterface* tab = window().ActiveTab();
  ASSERT_TRUE(tab);
  content::WebContents* flags = tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(flags));
  ASSERT_EQ(GURL("chrome://flags/"), flags->GetLastCommittedURL());
  EXPECT_TRUE(content::ExecJs(flags, "chrome.send('restartBrowser')"));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
}

// Settings ▸ System's Relaunch sends "restart", not "relaunch"; over a ready update it
// installs through the updater too, never through chrome::AttemptRestart(), which would end the test. It keeps the
// session as AttemptRestart() does first: kWasRestarted is set before the updater installs.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateSettingsRestartInstallsThroughTheUpdater) {
  UseFakeDriver();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  ASSERT_EQ("ready", Status());

  ASSERT_TRUE(window()
                  .CreateRow(GURL("chrome://settings/system"), std::nullopt,
                             true)
                  .has_value());
  tabs::TabInterface* tab = window().ActiveTab();
  ASSERT_TRUE(tab);
  content::WebContents* settings = tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(settings));
  EXPECT_FALSE(
      g_browser_process->local_state()->GetBoolean(prefs::kWasRestarted));
  EXPECT_TRUE(content::ExecJs(settings, "chrome.send('restart')"));
  EXPECT_TRUE(base::test::RunUntil([&] { return log_.installs == 1; }));
  EXPECT_TRUE(log_.was_restarted_at_install);
  EXPECT_TRUE(
      g_browser_process->local_state()->GetBoolean(prefs::kWasRestarted));
}

// Starting Clu, its updater and an update cycle leave the default browser as it was.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest,
                       CluUpdateNeverChangesTheDefaultBrowser) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const shell_integration::DefaultWebClientState before =
      shell_integration::GetDefaultBrowser();
  UseFakeDriver();
  EXPECT_TRUE(window().RunCommand("platform.checkForUpdates"));
  log_.client->OnUpdateFound("8127.18.1350", "158.0.8127.18");
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  EXPECT_EQ(before, shell_integration::GetDefaultBrowser());
}

// An update of a self-signed build gives the Safe Storage entry a new per-build partition list, so macOS asks for the
// keychain once; the window publishes nothing about that list, and the sidebar shows no card offering to stop it.
IN_PROC_BROWSER_TEST_F(CluUpdateBrowserTest, CluUpdateShowsNoKeychainCard) {
  UseFakeDriver();
  log_.client->OnCheckStarted();
  log_.client->OnUpdateReady("8127.18.1350", "158.0.8127.18");
  log_.client->OnCycleFinished();
  window().Flush();
  EXPECT_EQ(true, content::EvalJs(frame(), content::JsReplace(
                                               kWaitForSelector, kRelaunch)));

  const base::DictValue state = window().CurrentState();
  EXPECT_FALSE(state.FindDict("app")->contains("keychainTrust"));
  EXPECT_EQ(false, content::EvalJs(frame(), content::JsReplace(
                                                "!!document.querySelector($1)",
                                                "[data-keychain]")));
  EXPECT_EQ(false,
            content::EvalJs(frame(), content::JsReplace(
                                         "document.body.innerText.includes($1)",
                                         "Stop the keychain prompt")));
}

}  // namespace
}  // namespace clu
