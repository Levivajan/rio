// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_PLATFORM_HANDLER_H_
#define CLU_BROWSER_UI_WEBUI_CLU_PLATFORM_HANDLER_H_

#include "base/memory/weak_ptr.h"
#include "clu/browser/ui/webui/bridge/bridge_handlers.h"
#include "clu/browser/updater/clu_update_rules.h"

// platform.checkForUpdates and platform.installUpdate: the frame's Relaunch button and the
// overlay's palette row reach CluUpdateService, the browser's one updater. platform.requestDefaultBrowser
// (onboarding and Settings) reaches CluDefaultBrowser, and
// platform.setOpenAtLogin macOS's login items (clu_open_at_login.h). The crash card's platform.reportProblem,
// platform.showCrashReport and platform.dismissCrashNotice reach CluCrashNotice (clu_crash_notice.h). Every other
// platform method answers kNotImplemented.
namespace clu {

class CluWindowState;

// A check the user asked for in `window` (the menu item, the palette row, the bridge): its toasts show there.
UpdateCheckOutcome CheckForUpdatesFrom(CluWindowState& window);

// Before the updater installs and relaunches: what chrome::AttemptRestart() does to keep the session (each window's
// profile saves its session state and keeps session-only data; Local State's kWasRestarted is set).
void KeepSessionForRestart();

// Starts the browser's updater with the build whose update card the user closed, from Local State, and
// KeepSessionForRestart() as its before-install step.
void EnsureUpdatesStarted();

class CluPlatformHandler : public DefaultPlatformHandler {
 public:
  explicit CluPlatformHandler(base::WeakPtr<CluWindowState> window);
  ~CluPlatformHandler() override;

  // mojom::PlatformHandler:
  void RequestDefaultBrowser(RequestDefaultBrowserCallback callback) override;
  void SetOpenAtLogin(mojom::PlatformSetOpenAtLoginInputPtr input,
                      SetOpenAtLoginCallback callback) override;
  void CheckForUpdates(CheckForUpdatesCallback callback) override;
  void InstallUpdate(InstallUpdateCallback callback) override;
  void DismissUpdate(DismissUpdateCallback callback) override;
  void ReportProblem(ReportProblemCallback callback) override;
  void ShowCrashReport(ShowCrashReportCallback callback) override;
  void DismissCrashNotice(DismissCrashNoticeCallback callback) override;

 private:
  base::WeakPtr<CluWindowState> window_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_PLATFORM_HANDLER_H_
