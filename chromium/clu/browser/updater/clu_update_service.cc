// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_update_service.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/default_clock.h"
#include "build/build_config.h"

namespace clu {

#if !BUILDFLAG(IS_MAC)
// Clu ships on Mac only; elsewhere (Linux test builds) nothing updates.
std::unique_ptr<CluUpdateDriver> CreatePlatformUpdateDriver() {
  return nullptr;
}
#endif

void CluUpdateDriver::FetchFeed(FeedCallback callback) {
  std::move(callback).Run(std::nullopt);
}

base::TimeDelta CluUpdateDriver::CheckInterval() const {
  return base::Hours(1);
}

bool CluUpdateDriver::ReplaceReadyUpdate() {
  return false;
}

// static
CluUpdateService& CluUpdateService::Get() {
  static base::NoDestructor<CluUpdateService> service;
  return *service;
}

CluUpdateService::CluUpdateService()
    : clock_(base::DefaultClock::GetInstance()) {
  model_.emplace(clock_);
  recheck_timer_.emplace(clock_, nullptr);
  dismissal_timer_.emplace(clock_, nullptr);
}

CluUpdateService::~CluUpdateService() = default;

void CluUpdateService::EnsureStarted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (started_) {
    return;
  }
  Start(CreatePlatformUpdateDriver());
}

void CluUpdateService::Start(std::unique_ptr<CluUpdateDriver> driver) {
  started_ = true;
  driver_ = std::move(driver);
  if (!driver_ || !driver_->Start(this)) {
    // A dev build, a package made without a feed, or a feed the rules refuse: Clu runs without updates.
    driver_.reset();
    return;
  }
  driver_->SetAutomatic(automatic_);
  model_->SetAvailable();
  Changed(std::nullopt);
}

void CluUpdateService::ArmRecheck() {
  ++recheck_generation_;
  recheck_timer_->Stop();
  if (!driver_ || !automatic_ || !model_->ready()) {
    return;
  }
  // The singleton is never destroyed, so Unretained is safe.
  recheck_timer_->Start(
      FROM_HERE, clock_->Now() + driver_->CheckInterval(),
      base::BindOnce(&CluUpdateService::OnRecheckDue, base::Unretained(this),
                     recheck_generation_));
}

void CluUpdateService::OnRecheckDue(int generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != recheck_generation_ || !driver_ || !model_->ready()) {
    return;
  }
  if (installing_) {
    // Rio is quitting into the waiting update: nothing to replace now.
    ArmRecheck();
    return;
  }
  driver_->FetchFeed(base::BindOnce(&CluUpdateService::OnFeedRead,
                                    base::Unretained(this), generation));
}

void CluUpdateService::OnFeedRead(int generation,
                                  std::optional<std::vector<FeedItem>> items) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != recheck_generation_ || !driver_ || !model_->ready()) {
    return;
  }
  std::optional<FeedItem> newer;
  if (items && !installing_) {
    newer = NewerFeedItem(*items, model_->build().value_or(std::string()),
                          base::SysInfo::OperatingSystemVersion());
  }
  // A feed that cannot be read, or has nothing newer, is read again at the next interval.
  if (!newer || !driver_->ReplaceReadyUpdate()) {
    ArmRecheck();
    return;
  }
  ++recheck_generation_;
  model_->BeginReplace(*newer);
  Changed(std::nullopt);
}

void CluUpdateService::ArmDismissalEnd() {
  const std::optional<base::Time> ends = model_->DismissalEnds();
  if (ends == dismissal_end_) {
    return;
  }
  ++dismissal_generation_;
  dismissal_end_ = ends;
  dismissal_timer_->Stop();
  if (!ends) {
    return;
  }
  // At least a minute: a clock that disagrees with the timer's time does not spin.
  dismissal_timer_->Start(
      FROM_HERE, std::max(*ends, clock_->Now() + base::Minutes(1)),
      base::BindOnce(&CluUpdateService::OnDismissalEnded,
                     base::Unretained(this), dismissal_generation_));
}

void CluUpdateService::OnDismissalEnded(int generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != dismissal_generation_) {
    return;
  }
  dismissal_end_.reset();
  Changed(std::nullopt);
}

UpdateCheckOutcome CluUpdateService::Check(ToastCallback toast) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const UpdateCheckOutcome outcome = model_->BeginCheck(/*user=*/true);
  if (std::optional<std::string> now = ToastForCheckOutcome(outcome);
      now && toast) {
    toast.Run(*now);
  }
  if (outcome == UpdateCheckOutcome::kChecking ||
      outcome == UpdateCheckOutcome::kBusy) {
    // The running check's result toasts in this window.
    toast_ = std::move(toast);
  }
  if (outcome == UpdateCheckOutcome::kChecking) {
    Changed(std::nullopt);
    RunCheck();
  }
  return outcome;
}

void CluUpdateService::RunCheck() {
  if (!automatic_ && !downloads_for_check_) {
    downloads_for_check_ = true;
    driver_->SetDownloads(true);
  }
  driver_->CheckNow();
}

void CluUpdateService::SetAutomatic(bool automatic) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool changed = automatic != automatic_;
  automatic_ = automatic;
  if (driver_) {
    driver_->SetAutomatic(automatic_);
  }
  // Settings apply the same value again often; only a change starts or stops the reads while an update waits.
  if (changed) {
    ArmRecheck();
  }
}

bool CluUpdateService::Install() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!driver_ || !model_->ready()) {
    return false;
  }
  if (before_install_) {
    before_install_.Run();
  }
  if (!driver_->InstallNow()) {
    return false;
  }
  installing_ = true;
  quit_started_ = false;
  // The singleton is never destroyed, so Unretained is safe.
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&CluUpdateService::OnInstallQuitGraceOver,
                     base::Unretained(this), ++install_attempt_),
      install_quit_grace_);
  Changed(std::nullopt);
  return true;
}

void CluUpdateService::OnQuitStarted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  quit_started_ = true;
}

void CluUpdateService::OnInstallQuitGraceOver(int attempt) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (attempt == install_attempt_ && !quit_started_) {
    OnQuitCancelled();
  }
}

void CluUpdateService::OnQuitCancelled() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  quit_started_ = false;
  if (!installing_) {
    return;
  }
  installing_ = false;
  Changed(std::nullopt);
}

void CluUpdateService::SetBeforeInstall(base::RepeatingClosure before_install) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  before_install_ = std::move(before_install);
}

bool CluUpdateService::Dismiss() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!model_->Dismiss()) {
    return false;
  }
  Changed(std::nullopt);
  return true;
}

void CluUpdateService::LoadDismissedVersion(std::string_view stored,
                                            base::Time stored_at) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool before = model_->Snapshot().dismissed;
  model_->LoadDismissedVersion(stored, stored_at);
  if (model_->Snapshot().dismissed != before) {
    Changed(std::nullopt);
  }
}

bool CluUpdateService::CheckFromAbout(AboutCallback report) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!driver_ || !model_->available()) {
    return false;
  }
  about_.push_back(std::move(report));
  const UpdateStatus before = model_->Snapshot().status;
  // With automatic updates off, opening About never checks: a check here would download and install on quit, which
  // only "Check for Updates…" may do. About shows what is known already.
  if (automatic_ && before != UpdateStatus::kChecking &&
      before != UpdateStatus::kDownloading && before != UpdateStatus::kReady) {
    // A background check: its outcome never toasts.
    model_->BeginCheck(/*user=*/false);
    Changed(std::nullopt);
    RunCheck();
  } else {
    ReportToAbout();
  }
  return true;
}

void CluUpdateService::ReportToAbout() {
  if (about_.empty()) {
    return;
  }
  const UpdateSnapshot now = model_->Snapshot();
  std::string state = "disabled";
  bool settled = true;
  switch (now.status) {
    case UpdateStatus::kChecking:
      state = "checking";
      settled = false;
      break;
    case UpdateStatus::kDownloading:
      state = "updating";
      settled = false;
      break;
    case UpdateStatus::kReady:
      state = "nearly-updated";
      break;
    case UpdateStatus::kUpToDate:
      state = "updated";
      break;
    case UpdateStatus::kIdle:
    case UpdateStatus::kUnavailable:
    case UpdateStatus::kError:
      // A quiet check that failed ends idle: the feed is not reachable (not published yet, or offline). About shows
      // nothing rather than an error.
      break;
  }
  // A report may open another check; run a copy.
  const std::vector<AboutCallback> reports = about_;
  if (settled) {
    about_.clear();
  }
  for (const AboutCallback& report : reports) {
    report.Run(state, now.version.value_or(std::string()));
  }
}

UpdateSnapshot CluUpdateService::Snapshot() const {
  UpdateSnapshot snapshot = model_->Snapshot();
  snapshot.installing = installing_;
  return snapshot;
}

base::CallbackListSubscription CluUpdateService::AddObserver(
    base::RepeatingClosure callback) {
  return observers_.Add(std::move(callback));
}

void CluUpdateService::SetDriverForTesting(
    std::unique_ptr<CluUpdateDriver> driver) {
  ResetForTesting();
  Start(std::move(driver));
}

void CluUpdateService::SetClockForTesting(const base::Clock* clock) {
  clock_ = clock ? clock : base::DefaultClock::GetInstance();
  model_->set_clock(clock_);
  recheck_timer_.emplace(clock_, nullptr);
  dismissal_timer_.emplace(clock_, nullptr);
}

void CluUpdateService::ResetForTesting() {
  // Each unit test brings its own task environment, so its own sequence.
  DETACH_FROM_SEQUENCE(sequence_checker_);
  driver_.reset();
  toast_.Reset();
  about_.clear();
  started_ = false;
  downloads_for_check_ = false;
  installing_ = false;
  quit_started_ = false;
  ++install_attempt_;
  ++recheck_generation_;
  ++dismissal_generation_;
  recheck_timer_->Stop();
  dismissal_timer_->Stop();
  dismissal_end_.reset();
  install_quit_grace_ = kInstallQuitGrace;
  model_.emplace(clock_);
  observers_.Notify();
}

void CluUpdateService::OnCheckStarted() {
  model_->BeginCheck(/*user=*/false);
  Changed(std::nullopt);
}

void CluUpdateService::OnUpdateFound(std::string_view build,
                                     std::string_view short_version) {
  Changed(model_->OnFound(build, short_version));
}

void CluUpdateService::OnUpdateNotFound() {
  Changed(model_->OnNotFound());
}

void CluUpdateService::OnUpdateReady(std::string_view build,
                                     std::string_view short_version) {
  Changed(model_->OnReady(build, short_version));
  ArmRecheck();
}

void CluUpdateService::OnUpdateError(std::string_view message) {
  LOG(WARNING) << "Clu update: " << message;
  Changed(model_->OnError());
}

void CluUpdateService::OnCycleFinished() {
  if (downloads_for_check_) {
    downloads_for_check_ = false;
    if (driver_) {
      driver_->SetDownloads(automatic_);
    }
  }
  model_->OnCycleFinished();
  Changed(std::nullopt);
}

void CluUpdateService::Changed(std::optional<std::string> toast) {
  if (toast && toast_) {
    toast_.Run(*toast);
  }
  ArmDismissalEnd();
  observers_.Notify();
  ReportToAbout();
}

bool CheckForUpdatesFromAbout(
    base::RepeatingCallback<void(const std::string&, const std::string&)> report) {
  return CluUpdateService::Get().CheckFromAbout(std::move(report));
}

bool RelaunchForUpdate() {
  return CluUpdateService::Get().Install();
}

}  // namespace clu
