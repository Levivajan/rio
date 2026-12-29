// Copyright 2026 The Rio Authors. All rights reserved.

#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version_info/version_info.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/exit_type_service.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_crash_notice.h"
#include "clu/browser/ui/webui/clu_platform_handler.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/common/clu_urls.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"

// After Rio quits unexpectedly the next run shows the crash card (src/renderer/ui/platform/CrashBanner.tsx) in
// the sidebar's card slot until the user dismisses it, and a later clean quit never brings it back; Report and Help ▸
// Report a Problem… open the bug form with the versions filled in; Show crash report finds a report written during
// the crashed run by name and time only.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kCard[] = "[data-crash-report]";
constexpr char kShowReport[] = "[data-crash-show-report]";
constexpr char kHasCard[] = "!!document.querySelector($1)";

class CluCrashNoticeBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(content::WaitForLoadStop(frame()));
  }

  void TearDownOnMainThread() override {
    CluCrashNotice::Get().ResetForTest();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  content::WebContents* frame() {
    return CluShell::From(browser())->frame_contents();
  }

  std::optional<bool> Shows() {
    const base::DictValue state = window().CurrentState();
    const base::DictValue* notice =
        state.FindDict("app")->FindDict("crashNotice");
    return notice ? notice->FindBool("show") : std::nullopt;
  }

  std::optional<bool> ShowsReport() {
    const base::DictValue state = window().CurrentState();
    const base::DictValue* notice =
        state.FindDict("app")->FindDict("crashNotice");
    return notice ? notice->FindBool("report") : std::nullopt;
  }

  bool FrameShowsCard() {
    return content::EvalJs(frame(), content::JsReplace(kHasCard, kCard))
        .ExtractBool();
  }

  bool FrameShowsShowReport() {
    return content::EvalJs(frame(), content::JsReplace(kHasCard, kShowReport))
        .ExtractBool();
  }
};

// A clean exit shows no card.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeHiddenAfterACleanExit) {
  EXPECT_EQ(Shows(), false);
  EXPECT_FALSE(FrameShowsCard());
}

IN_PROC_BROWSER_TEST_F(
    CluCrashNoticeBrowserTest,
    PRE_PRE_CluCrashNoticeACleanQuitAfterACrashNeverBringsItBack) {
  // This session ends as a crash in the profile's exit type for the next launch.
  ExitTypeService::GetInstanceForProfile(browser()->GetProfile())
      ->SetWaitingForUserToAckCrashForTest(true);
}

IN_PROC_BROWSER_TEST_F(
    CluCrashNoticeBrowserTest,
    PRE_CluCrashNoticeACleanQuitAfterACrashNeverBringsItBack) {
  // The profile still says crashed, but the previous run quit cleanly (the beacon), so no card.
  ExitTypeService* service =
      ExitTypeService::GetInstanceForProfile(browser()->GetProfile());
  ASSERT_EQ(service->last_session_exit_type(), ExitType::kCrashed);
  EXPECT_EQ(Shows(), false);
  EXPECT_FALSE(FrameShowsCard());
  // Rio acknowledges the crash the way the crash bubble does, so this clean quit records a clean exit.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !service->waiting_for_user_to_ack_crash(); }));
}

// The launch after that clean quit: the profile's exit type is clean again and no card shows.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeACleanQuitAfterACrashNeverBringsItBack) {
  EXPECT_NE(ExitTypeService::GetLastSessionExitType(browser()->GetProfile()),
            ExitType::kCrashed);
  EXPECT_FALSE(ExitTypeService::GetInstanceForProfile(browser()->GetProfile())
                   ->waiting_for_user_to_ack_crash());
  EXPECT_EQ(Shows(), false);
  EXPECT_FALSE(FrameShowsCard());
}

// After an unexpected quit of the previous run the card shows in every window of every profile, including one opened
// later; Dismiss hides it for the rest of the run.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeShowsAfterACrashUntilDismissed) {
  CluCrashNotice::Get().SetLastRunForTest(/*crashed=*/true, std::nullopt);
  EXPECT_EQ(Shows(), true);
  EXPECT_EQ(ShowsReport(), false);
  ASSERT_TRUE(base::test::RunUntil([&] { return FrameShowsCard(); }));
  EXPECT_FALSE(FrameShowsShowReport());

  CluPlatformHandler handler(window().GetWeakPtr());
  CallFuture dismissed;
  handler.DismissCrashNotice(dismissed.GetCallback());
  EXPECT_EQ("null", dismissed.Get()->get_value_json());
  EXPECT_EQ(Shows(), false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !FrameShowsCard(); }));
}

// The decision belongs to the previous run, not to a profile's stored exit type: a profile whose exit type still
// says crashed shows no card when the previous run quit cleanly, and its crash is acknowledged.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeIgnoresAProfilesOldCrash) {
  ExitTypeService* service =
      ExitTypeService::GetInstanceForProfile(browser()->GetProfile());
  service->SetLastSessionExitTypeForTest(ExitType::kCrashed);
  service->SetWaitingForUserToAckCrashForTest(true);
  CluCrashNotice::Get().SetLastRunForTest(/*crashed=*/false, std::nullopt);
  EXPECT_EQ(Shows(), false);
  EXPECT_FALSE(FrameShowsCard());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !service->waiting_for_user_to_ack_crash(); }));
}

// With a report written during the crashed run the card offers Show crash report.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeOffersTheCrashedRunsReport) {
  CluCrashNotice::Get().SetLastRunForTest(
      /*crashed=*/true,
      base::FilePath("/tmp/Rio-2026-11-11-135500.ips"));
  EXPECT_EQ(Shows(), true);
  EXPECT_EQ(ShowsReport(), true);
  ASSERT_TRUE(base::test::RunUntil([&] { return FrameShowsShowReport(); }));
}

// The card's Report and Help ▸ Report a Problem… open the bug form as a new Today tab, with Rio's full version
// (Chromium's version and the build's CFBundleVersion) and the macOS version in the form's version and macos fields.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeReportOpensTheFormWithTheVersions) {
  const GURL form = ReportProblemUrl();
  EXPECT_TRUE(form.spec().starts_with(kCluContactUrl)) << form;
  EXPECT_TRUE(FullVersion().starts_with(version_info::GetVersionNumber()))
      << FullVersion();
  EXPECT_NE(form.query().find(base::StrCat(
                {"version=", base::EscapeQueryParamValue(FullVersion(),
                                                         /*use_plus=*/true),
                 "&"})),
            std::string::npos)
      << form;
  EXPECT_NE(form.query().find("macos=macOS+"), std::string::npos) << form;

  CluPlatformHandler handler(window().GetWeakPtr());
  const std::string before = window().ActiveRowId();
  CallFuture report;
  handler.ReportProblem(report.GetCallback());
  EXPECT_EQ(R"({"status":"opened"})", report.Get()->get_value_json());
  const std::string row = window().ActiveRowId();
  ASSERT_NE(row, before);
  const CluTabTree& tree = window().model()->tree();
  ASSERT_TRUE(tree.Get(row));
  EXPECT_EQ(GURL(tree.Get(row)->url), form);

  ASSERT_TRUE(window().CanRunCommand("platform.reportProblem"));
  ASSERT_TRUE(window().RunCommand("platform.reportProblem"));
  ASSERT_NE(window().ActiveRowId(), row);
  EXPECT_EQ(GURL(tree.Get(window().ActiveRowId())->url), form);
}

// Every build shares Chromium's version, so the form gets the build's CFBundleVersion
// beside it, as the form's placeholder "1.0.0 (8127.18.123)" asks; a missing or junk CFBundleVersion is left out.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeFormNamesTheBuild) {
  EXPECT_EQ(FullVersionFor("158.0.8127.18", "8127.18.1322"),
            "158.0.8127.18 (8127.18.1322)");
  EXPECT_EQ(FullVersionFor("158.0.8127.18", ""), "158.0.8127.18");
  EXPECT_EQ(FullVersionFor("158.0.8127.18", "8127.18.1322&x=1"),
            "158.0.8127.18");
  EXPECT_EQ(FullVersionFor("158.0.8127.18", std::string(64, '1')),
            "158.0.8127.18");
  EXPECT_EQ(ReportProblemUrlFor(FullVersionFor("158.0.8127.18", "8127.18.1322"),
                                "macOS 26.1")
                .query(),
            "template=bug_report.yml&version=158.0.8127.18+(8127.18.1322)&"
            "macos=macOS+26.1");
}

// Junk in a version is escaped into its own field and never adds another.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeFormUrlEscapesTheVersions) {
  const GURL url = ReportProblemUrlFor("1.0 (8127&x=1)", "macOS 26.1#a");
  EXPECT_EQ(url.spec(),
            base::StrCat({kCluContactUrl,
                          "&version=1.0+(8127%26x%3D1)&macos=macOS+26.1%23a"}));
  EXPECT_FALSE(url.has_ref());
}

// The newest report of the browser process by modification time, optionally within a time window; helpers, other apps, other files and a missing
// folder never match. Only names and times are read.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeFindsTheNewestCrashReport) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::Time now = base::Time::Now();
  auto write = [&](const char* name, base::TimeDelta age) {
    const base::FilePath path = dir.GetPath().AppendASCII(name);
    ASSERT_TRUE(base::WriteFile(path, "x"));
    ASSERT_TRUE(base::TouchFile(path, now - age, now - age));
  };
  write("Rio-2026-11-10-120000.ips", base::Hours(30));
  write("Rio-2026-11-11-090000.ips", base::Hours(5));
  write("Rio Helper (Renderer)-2026-11-11-130000.ips", base::Hours(1));
  write("Other-2026-11-11-135000.ips", base::Minutes(10));
  write("Rio-2026-11-11-135500.txt", base::Minutes(5));
  write("Rio-2026-11-11-100000.crash", base::Hours(4));

  EXPECT_EQ(NewestCrashReport(dir.GetPath(), "Rio"),
            dir.GetPath().AppendASCII("Rio-2026-11-11-100000.crash"));
  EXPECT_EQ(NewestCrashReport(dir.GetPath(), "Rio Preview"), std::nullopt);
  EXPECT_EQ(NewestCrashReport(dir.GetPath(), ""), std::nullopt);
  EXPECT_EQ(NewestCrashReport(dir.GetPath().AppendASCII("missing"), "Rio"),
            std::nullopt);

  // Only reports modified within the crashed run count: an older crash's report is never offered.
  EXPECT_EQ(NewestCrashReport(dir.GetPath(), "Rio", now - base::Hours(6),
                              now - base::Hours(4) - base::Minutes(30)),
            dir.GetPath().AppendASCII("Rio-2026-11-11-090000.ips"));
  EXPECT_EQ(NewestCrashReport(dir.GetPath(), "Rio", now - base::Hours(2), now),
            std::nullopt);
}

// macOS writes the crash report a few seconds after the crash, so a run started right away
// looks again: a report that appears after the first search is still found, and a search that finds nothing reports
// that once, after its last attempt. A report older than the crashed run is never found, however often it looks.
IN_PROC_BROWSER_TEST_F(CluCrashNoticeBrowserTest,
                       CluCrashNoticeFindsAReportWrittenAfterLaunch) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::Time now = base::Time::Now();
  const base::FilePath late = dir.GetPath().AppendASCII("Rio-late.ips");

  base::test::TestFuture<std::optional<base::FilePath>> none;
  FindCrashReport(dir.GetPath(), "Rio", now - base::Hours(1),
                  now + base::Minutes(1), 2, base::Milliseconds(10),
                  none.GetCallback());
  EXPECT_EQ(none.Get(), std::nullopt);

  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(
                     [](base::FilePath path) {
                       base::ScopedAllowBlockingForTesting allow_blocking;
                       ASSERT_TRUE(base::WriteFile(path, "x"));
                     },
                     late),
      base::Milliseconds(300));
  base::test::TestFuture<std::optional<base::FilePath>> found;
  FindCrashReport(dir.GetPath(), "Rio", now - base::Hours(1),
                  now + base::Minutes(1), 4, base::Seconds(1),
                  found.GetCallback());
  EXPECT_EQ(found.Get(), late);

  const base::Time old_time = now - base::Hours(3);
  ASSERT_TRUE(base::TouchFile(late, old_time, old_time));
  base::test::TestFuture<std::optional<base::FilePath>> old;
  FindCrashReport(dir.GetPath(), "Rio", now - base::Hours(1),
                  now + base::Minutes(1), 2, base::Milliseconds(10),
                  old.GetCallback());
  EXPECT_EQ(old.Get(), std::nullopt);
}

}  // namespace
}  // namespace clu
