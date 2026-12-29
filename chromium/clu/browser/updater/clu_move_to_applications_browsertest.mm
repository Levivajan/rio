// Copyright 2026 The Rio Authors. All rights reserved.

#import <AppKit/AppKit.h>
#include <sys/xattr.h>

#include <string>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/spaces/clu_spaces_prefs.h"
#include "clu/browser/updater/clu_move_to_applications.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"

// A launch with --no-first-run (every test launch, and Rio's own test launches from out/) never shows the
// "Move Rio to your Applications folder?" alert, whatever folder the test app runs from, and leaves Not Now unset.
namespace clu {

class CluMoveToApplicationsBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch("no-first-run");
  }
};

IN_PROC_BROWSER_TEST_F(CluMoveToApplicationsBrowserTest, NoAlertWithNoFirstRun) {
  ASSERT_TRUE(base::CommandLine::ForCurrentProcess()->HasSwitch("no-first-run"));
  // The startup hook ran before the first window and stopped at a switch, before any alert.
  const CluMoveOfferDecision decision = LastMoveOfferDecisionForTesting();
  EXPECT_TRUE(decision == CluMoveOfferDecision::kTestBinary || decision == CluMoveOfferDecision::kNoFirstRun)
      << static_cast<int>(decision);
  EXPECT_FALSE(NSApp.modalWindow);
  for (NSWindow* window in NSApp.windows) {
    EXPECT_FALSE(window.visible && [window.className containsString:@"Alert"]) << window.title.UTF8String;
  }
  EXPECT_FALSE(g_browser_process->local_state()->GetBoolean(kCluMoveToApplicationsDeclinedPref));
  EXPECT_TRUE(browser());

  // Called again with this launch's switches, it still decides without asking.
  MaybeOfferMoveToApplications(g_browser_process->local_state());
  EXPECT_NE(LastMoveOfferDecisionForTesting(), CluMoveOfferDecision::kOffer);
  EXPECT_FALSE(NSApp.modalWindow);
}

// Rio's offer is the only install offer. Chromium's own MaybeInstallFromDiskImage() ("Do you
// want to install Rio?", install.sh) is compiled out of ChromeBrowserMainPartsMac::PreCreateMainMessageLoop by
// chrome-browser-chrome_browser_main_mac.mm.patch, so it cannot show before Rio's alert or ignore its Not Now.
IN_PROC_BROWSER_TEST_F(CluMoveToApplicationsBrowserTest, ChromiumInstallFromDiskImageNeverRuns) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath src;
  ASSERT_TRUE(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &src));
  std::string main_mac;
  ASSERT_TRUE(base::ReadFileToString(src.Append("chrome/browser/chrome_browser_main_mac.mm"), &main_mac));
  const size_t guard = main_mac.find("#if !BUILDFLAG(CHROME_FOR_TESTING) && 0\n");
  const size_t call = main_mac.find("MaybeInstallFromDiskImage()");
  const size_t end = main_mac.find("#endif", guard);
  ASSERT_NE(guard, std::string::npos) << "the patch that turns off Chromium's install alert is not applied";
  ASSERT_NE(call, std::string::npos);
  EXPECT_LT(guard, call);
  EXPECT_LT(call, end);
  // The launch went on to Rio's own offer, which stopped at the test switches without an alert.
  EXPECT_NE(LastMoveOfferDecisionForTesting(), CluMoveOfferDecision::kNotChecked);
  EXPECT_FALSE(NSApp.modalWindow);
}

namespace {

constexpr char kQuarantine[] = "com.apple.quarantine";
constexpr char kQuarantineValue[] = "0083;00000000;Safari;";

bool HasQuarantine(const base::FilePath& path) {
  return getxattr(path.value().c_str(), kQuarantine, nullptr, 0, 0, XATTR_NOFOLLOW) >= 0;
}

void Quarantine(const base::FilePath& path) {
  ASSERT_EQ(setxattr(path.value().c_str(), kQuarantine, kQuarantineValue, sizeof(kQuarantineValue) - 1, 0,
                     XATTR_NOFOLLOW),
            0)
      << path;
}

// A stand-in bundle: Contents/MacOS/Rio and a framework-style Versions/Current link.
base::FilePath MakeBundle(const base::FilePath& dir) {
  const base::FilePath app = dir.Append("Rio.app");
  EXPECT_TRUE(base::CreateDirectory(app.Append("Contents/MacOS")));
  EXPECT_TRUE(base::CreateDirectory(app.Append("Contents/Frameworks/Versions/A")));
  EXPECT_TRUE(base::WriteFile(app.Append("Contents/MacOS/Rio"), "new"));
  EXPECT_TRUE(base::CreateSymbolicLink(base::FilePath("A"), app.Append("Contents/Frameworks/Versions/Current")));
  return app;
}

}  // namespace

// A Rio downloaded in a browser is quarantined; the copy in Applications must not be, or Gatekeeper translocates it
// on every launch and Sparkle cannot update it.
IN_PROC_BROWSER_TEST_F(CluMoveToApplicationsBrowserTest, CopyDropsQuarantine) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  ASSERT_TRUE(base::CreateDirectory(temp.GetPath().Append("from")));
  ASSERT_TRUE(base::CreateDirectory(temp.GetPath().Append("to")));
  const base::FilePath bundle = MakeBundle(temp.GetPath().Append("from"));
  Quarantine(bundle);
  Quarantine(bundle.Append("Contents/MacOS/Rio"));
  Quarantine(bundle.Append("Contents/Frameworks/Versions/Current"));

  const base::FilePath target = temp.GetPath().Append("to/Rio.app");
  std::string error;
  ASSERT_TRUE(PlaceBundleCopy(bundle, target, &error)) << error;
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(target.Append("Contents/MacOS/Rio"), &contents));
  EXPECT_EQ(contents, "new");
  EXPECT_FALSE(HasQuarantine(target));
  EXPECT_FALSE(HasQuarantine(target.Append("Contents/MacOS/Rio")));
  EXPECT_FALSE(HasQuarantine(target.Append("Contents/Frameworks/Versions/Current")));
  EXPECT_FALSE(base::PathExists(base::FilePath(target.value() + ".moving")));
  // The source keeps its attribute: only the copy changes.
  EXPECT_TRUE(HasQuarantine(bundle));
}

// A copy that fails partway leaves the Rio already in Applications as it was and no partial copy beside it.
IN_PROC_BROWSER_TEST_F(CluMoveToApplicationsBrowserTest, FailedCopyKeepsTheExistingApp) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  ASSERT_TRUE(base::CreateDirectory(temp.GetPath().Append("from")));
  ASSERT_TRUE(base::CreateDirectory(temp.GetPath().Append("to")));
  const base::FilePath bundle = MakeBundle(temp.GetPath().Append("from"));
  const base::FilePath unreadable = bundle.Append("Contents/MacOS/Rio");
  ASSERT_TRUE(base::SetPosixFilePermissions(unreadable, 0));
  const base::FilePath target = MakeBundle(temp.GetPath().Append("to"));
  ASSERT_TRUE(base::WriteFile(target.Append("Contents/MacOS/Rio"), "old"));

  std::string error;
  EXPECT_FALSE(PlaceBundleCopy(bundle, target, &error));
  EXPECT_FALSE(error.empty());
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(target.Append("Contents/MacOS/Rio"), &contents));
  EXPECT_EQ(contents, "old");
  EXPECT_FALSE(base::PathExists(base::FilePath(target.value() + ".moving")));
  ASSERT_TRUE(base::SetPosixFilePermissions(unreadable, 0600));
}

// When the new copy cannot be opened, the relaunch shell stops: the old copy is neither trashed nor ejected, so the
// user can still open Rio from where it was.
IN_PROC_BROWSER_TEST_F(CluMoveToApplicationsBrowserTest, RelaunchKeepsTheOldCopyWhenOpenFails) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  const base::FilePath old_copy = temp.GetPath().Append("Old.app");
  ASSERT_TRUE(base::CreateDirectory(old_copy));
  // A process that has already ended stands in for the Rio that quits.
  base::Process done = base::LaunchProcess({"/usr/bin/true"}, base::LaunchOptions());
  ASSERT_TRUE(done.IsValid());
  int exit_code = -1;
  ASSERT_TRUE(done.WaitForExitWithTimeout(base::Seconds(30), &exit_code));

  base::Process shell = base::LaunchProcess(
      MoveRelaunchArgv(done.Pid(), temp.GetPath().Append("missing/Rio.app"), base::FilePath(), old_copy),
      base::LaunchOptions());
  ASSERT_TRUE(shell.IsValid());
  ASSERT_TRUE(shell.WaitForExitWithTimeout(base::Seconds(30), &exit_code));
  EXPECT_NE(exit_code, 0);
  EXPECT_TRUE(base::DirectoryExists(old_copy));
}

}  // namespace clu
