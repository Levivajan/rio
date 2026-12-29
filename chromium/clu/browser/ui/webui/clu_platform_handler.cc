// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_platform_handler.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_data_service.h"
#include "chrome/browser/sessions/session_data_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/common/pref_names.h"
#include "clu/browser/settings/clu_settings_prefs.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "clu/browser/ui/webui/clu_crash_notice.h"
#include "clu/browser/system/clu_open_at_login.h"
#include "clu/browser/ui/webui/clu_default_browser.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/browser/updater/clu_update_service.h"
#include "components/prefs/pref_service.h"

namespace clu {

namespace {

constexpr base::TimeDelta kUpdateToast = base::Seconds(4);

mojom::CallResultPtr Status(std::string_view status) {
  return ValueResult(base::Value(base::DictValue().Set("status", status)));
}

PrefService* LocalState() {
  return g_browser_process ? g_browser_process->local_state() : nullptr;
}

}  // namespace

void KeepSessionForRestart() {
  // AttemptRestartInternal()'s steps (application_lifetime_desktop.cc): session cookies and "clear on exit" data
  // survive, and kWasRestarted makes the next start restore the last session as a restart does.
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [](BrowserWindowInterface* browser) {
        browser->GetProfile()->SaveSessionState();
        if (SessionDataService* session_data =
                SessionDataServiceFactory::GetForProfile(
                    browser->GetProfile())) {
          session_data->SetForceKeepSessionState();
        }
        return true;
      });
  if (PrefService* local_state = LocalState()) {
    local_state->SetBoolean(prefs::kWasRestarted, true);
  }
  // The installer may end Rio before its quit gets to write.
  if (CluSpacesService* spaces = CluSpacesService::Get()) {
    spaces->FlushToDisk();
  }
}

void EnsureUpdatesStarted() {
  CluUpdateService& service = CluUpdateService::Get();
  // Installing quits Rio through the updater (Sparkle's immediate install), not chrome::AttemptRestart(), so the
  // updater keeps the session first.
  service.SetBeforeInstall(base::BindRepeating(&KeepSessionForRestart));
  // A cancelled quit (a page's "Stay" fades the windows back in) leaves Rio running: the card's Restart to update
  // works again. A quit the Mac stops before closing anything sends neither, and the service's grace re-arms it.
  static base::NoDestructor<base::CallbackListSubscription> quit_cancelled(
      chrome::AddClosingAllBrowsersCallback(base::BindRepeating([](bool closing) {
        // Before any window closes (ProfileManager has just saved the last active profiles), full-screen guests
        // stay put and the next launch restores one window per shown window, in full screen where it was.
        SetClosingAllWindows(closing);
        space_actions::PrepareSessionForQuit(closing);
        if (closing) {
          CluUpdateService::Get().OnQuitStarted();
        } else {
          CluUpdateService::Get().OnQuitCancelled();
        }
      })));
  if (PrefService* prefs = LocalState()) {
    service.LoadDismissedVersion(
        prefs->GetString(kCluUpdateDismissedVersionPref),
        prefs->GetTime(kCluUpdateDismissedAtPref));
  }
  service.EnsureStarted();
}

UpdateCheckOutcome CheckForUpdatesFrom(CluWindowState& window) {
  return CluUpdateService::Get().Check(base::BindRepeating(
      [](base::WeakPtr<CluWindowState> window, const std::string& text) {
        if (window) {
          window->ShowToast(text, std::nullopt, kUpdateToast);
        }
      },
      window.GetWeakPtr()));
}

CluPlatformHandler::CluPlatformHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}

CluPlatformHandler::~CluPlatformHandler() = default;

void CluPlatformHandler::RequestDefaultBrowser(
    RequestDefaultBrowserCallback callback) {
  CluDefaultBrowser::Get().Request(base::BindOnce(
      [](RequestDefaultBrowserCallback callback, std::string_view status) {
        std::move(callback).Run(Status(status));
      },
      std::move(callback)));
}

void CluPlatformHandler::SetOpenAtLogin(
    mojom::PlatformSetOpenAtLoginInputPtr input,
    SetOpenAtLoginCallback callback) {
  CluOpenAtLogin::Get().Set(
      input->on, base::BindOnce(
                     [](SetOpenAtLoginCallback callback,
                        std::string_view status) {
                       std::move(callback).Run(Status(status));
                     },
                     std::move(callback)));
}

void CluPlatformHandler::CheckForUpdates(CheckForUpdatesCallback callback) {
  if (!window_) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kRejected, "the window is closing"));
    return;
  }
  std::move(callback).Run(
      Status(UpdateCheckOutcomeName(CheckForUpdatesFrom(*window_))));
}

void CluPlatformHandler::InstallUpdate(InstallUpdateCallback callback) {
  // Answers first: installing quits Clu, and this document goes with it.
  const bool ready = CluUpdateService::Get().Snapshot().status ==
                     UpdateStatus::kReady;
  std::move(callback).Run(Status(ready ? "installing" : "not-ready"));
  if (ready) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce([] { CluUpdateService::Get().Install(); }));
  }
}

void CluPlatformHandler::DismissUpdate(DismissUpdateCallback callback) {
  CluUpdateService& service = CluUpdateService::Get();
  if (!service.Dismiss()) {
    std::move(callback).Run(Status("not-ready"));
    return;
  }
  // Stored, so the card stays hidden for this version after a relaunch that did not install it, until the day is over.
  if (PrefService* prefs = LocalState()) {
    prefs->SetString(kCluUpdateDismissedVersionPref,
                     service.dismissed_version().value_or(std::string()));
    prefs->SetTime(kCluUpdateDismissedAtPref, service.dismissed_at());
  }
  std::move(callback).Run(Status("dismissed"));
}

void CluPlatformHandler::ReportProblem(ReportProblemCallback callback) {
  const bool opened = window_ && window_->RunCommand("platform.reportProblem");
  std::move(callback).Run(Status(opened ? "opened" : "rejected"));
}

void CluPlatformHandler::ShowCrashReport(ShowCrashReportCallback callback) {
  if (!window_) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kRejected, "the window is closing"));
    return;
  }
  ShowNewestCrashReport(window_->profile());
  std::move(callback).Run(NullResult());
}

void CluPlatformHandler::DismissCrashNotice(
    DismissCrashNoticeCallback callback) {
  CluCrashNotice::Get().Dismiss();
  std::move(callback).Run(NullResult());
}

}  // namespace clu
