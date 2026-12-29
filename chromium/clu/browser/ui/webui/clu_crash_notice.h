// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_CRASH_NOTICE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_CRASH_NOTICE_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "url/gurl.h"

class Profile;

// The crash card (app.crashNotice, src/renderer/ui/platform/CrashBanner.tsx) and Help ▸ Report a Problem…: when the
// previous run of Rio ended unexpectedly (Chromium's clean exit beacon, which every clean quit writes), this run
// shows the card until the user dismisses it; Report opens the bug form with the versions filled in, Show crash
// report reveals the crash report written during the previous run. Nothing is uploaded and no crash report is read.
namespace clu {

// The bug form (kCluContactUrl) with `rio_version` in its version field and `macos_version` in its macos field.
GURL ReportProblemUrlFor(std::string_view rio_version,
                         std::string_view macos_version);
// The bug form with this Rio's full version (FullVersion()) and this Mac's macOS version.
GURL ReportProblemUrl();

// `short_version` with `bundle_version` (the app's CFBundleVersion, for example "158.0.8127.18 (8127.18.1322)"), as
// the form's placeholder asks; a missing or junk `bundle_version` leaves `short_version` alone.
std::string FullVersionFor(std::string_view short_version,
                           std::string_view bundle_version);
// Chromium's version with the build's CFBundleVersion from the app's Info.plist. Every Rio build shares Chromium's
// version, so the CFBundleVersion is what tells builds apart.
std::string FullVersion();

// The newest crash report of `process` in `dir` by modification time, modified within [not_before, not_after]: macOS
// names them <process>-<date>.ips (.crash before macOS 12). Reads file names and times only, never content. Blocks;
// nullopt without one.
std::optional<base::FilePath> NewestCrashReport(
    const base::FilePath& dir,
    const std::string& process,
    base::Time not_before = base::Time::Min(),
    base::Time not_after = base::Time::Max());

// NewestCrashReport() off the calling sequence up to `attempts` times, `delay` apart, until it finds one: macOS writes a
// report a few seconds after the crash. `found` runs once on the calling sequence, with the report or nullopt after
// the last attempt.
void FindCrashReport(
    base::FilePath dir,
    std::string process,
    base::Time not_before,
    base::Time not_after,
    int attempts,
    base::TimeDelta delay,
    base::OnceCallback<void(std::optional<base::FilePath>)> found);

// ~/Library/Logs/DiagnosticReports, where macOS writes crash reports.
base::FilePath CrashReportsDir();

// Finder shows the crash report the card found for the previous run; does nothing without one.
void ShowNewestCrashReport(Profile* profile);

class CluCrashNotice {
 public:
  static CluCrashNotice& Get();

  CluCrashNotice(const CluCrashNotice&) = delete;
  CluCrashNotice& operator=(const CluCrashNotice&) = delete;

  // True when the previous run of Rio ended unexpectedly and the card was not dismissed in this run; decided once
  // per run, so profiles opened later never bring it back. Private windows never show it. Also acknowledges
  // `profile`'s crash to its ExitTypeService, so a clean quit of this run records a clean exit.
  bool Shows(Profile* profile);

  // The crash report of the previous run, found off the UI thread after the first Shows() (looked for again for a short
  // while, since macOS writes it a few seconds after the crash); empty without one.
  const std::optional<base::FilePath>& report() const { return report_; }

  // Hides the card in every window for the rest of this run; the next unexpected quit brings it back.
  void Dismiss();
  bool dismissed() const { return dismissed_; }

  // Runs when the card's visibility changes, so every window republishes app.crashNotice.
  base::CallbackListSubscription AddObserver(base::RepeatingClosure callback);

  // Replaces this run's decision: `crashed` for the previous run, `report` for its crash report.
  void SetLastRunForTest(bool crashed, std::optional<base::FilePath> report);
  void ResetForTest();

 private:
  friend class base::NoDestructor<CluCrashNotice>;

  CluCrashNotice();
  ~CluCrashNotice();

  // Reads the clean exit beacon once and starts the search for the previous run's crash report.
  void Decide();
  void OnRunRecorded(std::string process,
                     base::Time started,
                     std::optional<base::Time> previous_start);
  void OnReportFound(std::optional<base::FilePath> report);

  bool decided_ = false;
  bool crashed_ = false;
  std::optional<base::FilePath> report_;
  bool dismissed_ = false;
  base::RepeatingClosureList observers_;
  base::WeakPtrFactory<CluCrashNotice> weak_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_CRASH_NOTICE_H_
