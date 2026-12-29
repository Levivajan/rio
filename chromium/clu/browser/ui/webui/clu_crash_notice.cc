// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_crash_notice.h"

#include <CoreFoundation/CoreFoundation.h>

#include <utility>

#include "base/apple/bundle_locations.h"
#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/sys_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/version_info/version_info.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/exit_type_service.h"
#include "chrome/common/chrome_paths.h"
#include "clu/common/clu_urls.h"
#include "components/metrics/metrics_service.h"

namespace clu {

GURL ReportProblemUrlFor(std::string_view rio_version,
                         std::string_view macos_version) {
  return GURL(base::StrCat(
      {kCluContactUrl, "&version=",
       base::EscapeQueryParamValue(rio_version, /*use_plus=*/true), "&macos=",
       base::EscapeQueryParamValue(macos_version, /*use_plus=*/true)}));
}

std::string FullVersionFor(std::string_view short_version,
                           std::string_view bundle_version) {
  const bool usable =
      !bundle_version.empty() && bundle_version.size() <= 32 &&
      bundle_version.find_first_not_of("0123456789.") == std::string_view::npos;
  if (!usable) {
    return std::string(short_version);
  }
  return base::StrCat({short_version, " (", bundle_version, ")"});
}

std::string FullVersion() {
  std::string bundle_version;
  base::apple::ScopedCFTypeRef<CFURLRef> url =
      base::apple::FilePathToCFURL(base::apple::OuterBundlePath());
  base::apple::ScopedCFTypeRef<CFBundleRef> bundle;
  if (url) {
    bundle.reset(CFBundleCreate(kCFAllocatorDefault, url.get()));
  }
  if (bundle) {
    if (CFStringRef version = base::apple::CFCast<CFStringRef>(
            CFBundleGetValueForInfoDictionaryKey(bundle.get(),
                                                 kCFBundleVersionKey))) {
      bundle_version = base::SysCFStringRefToUTF8(version);
    }
  }
  return FullVersionFor(version_info::GetVersionNumber(), bundle_version);
}

GURL ReportProblemUrl() {
  return ReportProblemUrlFor(
      FullVersion(),
      base::StrCat({"macOS ", base::SysInfo::OperatingSystemVersion()}));
}

std::optional<base::FilePath> NewestCrashReport(const base::FilePath& dir,
                                                const std::string& process,
                                                base::Time not_before,
                                                base::Time not_after) {
  if (process.empty()) {
    return std::nullopt;
  }
  const std::string prefix = process + "-";
  std::optional<base::FilePath> newest;
  base::Time newest_time;
  base::FileEnumerator files(dir, /*recursive=*/false,
                             base::FileEnumerator::FILES);
  for (base::FilePath path = files.Next(); !path.empty(); path = files.Next()) {
    const std::string name = path.BaseName().value();
    if (!name.starts_with(prefix) ||
        !(path.MatchesExtension(".ips") || path.MatchesExtension(".crash"))) {
      continue;
    }
    const base::Time modified = files.GetInfo().GetLastModifiedTime();
    if (modified < not_before || modified > not_after) {
      continue;
    }
    if (!newest || modified > newest_time) {
      newest = path;
      newest_time = modified;
    }
  }
  return newest;
}

void FindCrashReport(
    base::FilePath dir,
    std::string process,
    base::Time not_before,
    base::Time not_after,
    int attempts,
    base::TimeDelta delay,
    base::OnceCallback<void(std::optional<base::FilePath>)> found) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&NewestCrashReport, dir, process, not_before, not_after),
      base::BindOnce(
          [](base::FilePath dir, std::string process, base::Time not_before,
             base::Time not_after, int attempts, base::TimeDelta delay,
             base::OnceCallback<void(std::optional<base::FilePath>)> found,
             std::optional<base::FilePath> report) {
            if (report || attempts <= 1) {
              std::move(found).Run(std::move(report));
              return;
            }
            base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
                FROM_HERE,
                base::BindOnce(&FindCrashReport, std::move(dir),
                               std::move(process), not_before, not_after,
                               attempts - 1, delay, std::move(found)),
                delay);
          },
          dir, process, not_before, not_after, attempts, delay,
          std::move(found)));
}

base::FilePath CrashReportsDir() {
  return base::GetHomeDir()
      .Append("Library")
      .Append("Logs")
      .Append("DiagnosticReports");
}

void ShowNewestCrashReport(Profile* profile) {
  const std::optional<base::FilePath>& report = CluCrashNotice::Get().report();
  if (profile && report) {
    platform_util::ShowItemInFolder(profile, *report);
  }
}

namespace {

// Touched when each run decides the card, so its modification time is when the previous run started.
constexpr char kRunMarker[] = "Clu Run Started";

// macOS writes a crash report a few seconds after the crash, so a run started right after one looks again for a while:
// the first search right away, then every kReportRetryDelay, for reports modified up to the last search.
constexpr int kReportAttempts = 6;
constexpr base::TimeDelta kReportRetryDelay = base::Seconds(5);

// Records `started` as this run's start and, when the previous run crashed, returns the previous run's start, from
// which its crash report is looked for. Without a record of the previous start it returns nullopt, so an older
// crash's report is never offered. Blocks.
std::optional<base::Time> RecordRun(const base::FilePath& marker,
                                    base::Time started,
                                    bool crashed) {
  base::File::Info previous;
  const bool has_previous =
      !marker.empty() && base::GetFileInfo(marker, &previous);
  if (!marker.empty() && !(base::WriteFile(marker, "") &&
                           base::TouchFile(marker, started, started))) {
    return std::nullopt;
  }
  if (!crashed || !has_previous || previous.last_modified > started) {
    return std::nullopt;
  }
  return previous.last_modified;
}

// Acknowledges a crash the way the crash bubble does when it closes: a CrashedLock taken and released, after which a
// clean quit records a clean exit (ExitTypeService waits for a session restore in progress first).
void AcknowledgeCrash(base::WeakPtr<Profile> profile) {
  if (!profile) {
    return;
  }
  if (ExitTypeService* service =
          ExitTypeService::GetInstanceForProfile(profile.get())) {
    service->CreateCrashedLock();
  }
}

}  // namespace

CluCrashNotice& CluCrashNotice::Get() {
  static base::NoDestructor<CluCrashNotice> notice;
  return *notice;
}

CluCrashNotice::CluCrashNotice() = default;
CluCrashNotice::~CluCrashNotice() = default;

bool CluCrashNotice::Shows(Profile* profile) {
  Decide();
  if (!profile || profile->IsOffTheRecord()) {
    return false;
  }
  if (ExitTypeService* service =
          ExitTypeService::GetInstanceForProfile(profile);
      service && service->waiting_for_user_to_ack_crash()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&AcknowledgeCrash, profile->GetWeakPtr()));
  }
  return crashed_ && !dismissed_;
}

void CluCrashNotice::Decide() {
  if (decided_) {
    return;
  }
  decided_ = true;
  metrics::MetricsService* metrics =
      g_browser_process ? g_browser_process->metrics_service() : nullptr;
  crashed_ = metrics && !metrics->WasLastShutdownClean();
  base::FilePath user_data;
  base::FilePath exe;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data);
  base::PathService::Get(base::FILE_EXE, &exe);
  const base::Time started = base::Time::Now();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&RecordRun,
                     user_data.empty() ? base::FilePath()
                                       : user_data.AppendASCII(kRunMarker),
                     started, crashed_),
      base::BindOnce(&CluCrashNotice::OnRunRecorded,
                     weak_factory_.GetWeakPtr(), exe.BaseName().value(),
                     started));
}

void CluCrashNotice::OnRunRecorded(std::string process,
                                   base::Time started,
                                   std::optional<base::Time> previous_start) {
  if (!previous_start) {
    return;
  }
  FindCrashReport(CrashReportsDir(), std::move(process), *previous_start,
                  started + kReportRetryDelay * kReportAttempts,
                  kReportAttempts, kReportRetryDelay,
                  base::BindOnce(&CluCrashNotice::OnReportFound,
                                 weak_factory_.GetWeakPtr()));
}

void CluCrashNotice::OnReportFound(std::optional<base::FilePath> report) {
  if (!report || report_) {
    return;
  }
  report_ = std::move(report);
  observers_.Notify();
}

void CluCrashNotice::SetLastRunForTest(bool crashed,
                                       std::optional<base::FilePath> report) {
  decided_ = true;
  crashed_ = crashed;
  report_ = std::move(report);
  dismissed_ = false;
  observers_.Notify();
}

void CluCrashNotice::ResetForTest() {
  crashed_ = false;
  report_.reset();
  dismissed_ = false;
}

void CluCrashNotice::Dismiss() {
  if (dismissed_) {
    return;
  }
  dismissed_ = true;
  observers_.Notify();
}

base::CallbackListSubscription CluCrashNotice::AddObserver(
    base::RepeatingClosure callback) {
  return observers_.Add(std::move(callback));
}

}  // namespace clu
