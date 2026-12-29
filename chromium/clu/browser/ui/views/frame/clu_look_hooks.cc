// Copyright 2026 The Rio Authors. All rights reserved.

// The look's hooks (clu_shell_hooks.h), in :frame because they reach the window's CluShell; the color supplier they
// hand out is in :look (clu_look.cc), which links without chrome.

#include "build/build_config.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "clu/browser/multitask/clu_mini_rules.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "clu/browser/ui/views/frame/clu_look_tokens.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "ui/color/color_provider_key.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/base/base_window.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace clu {

namespace {

bool IsCluWindow(BrowserWindowInterface* browser) {
  // Asked while the window is built too, before its shell exists: every normal window gets the Clu layout.
  return browser && browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
}

views::Widget* WidgetOf(BrowserWindowInterface* browser) {
  ui::BaseWindow* window = browser ? browser->GetWindow() : nullptr;
  return window ? views::Widget::GetWidgetForNativeWindow(
                      window->GetNativeWindow())
                : nullptr;
}

bool& ClosingAllWindowsFlag() {
  static bool closing = false;
  return closing;
}

// Takes the window that owns `host` out of its full screen through its own fullscreen controller.
void LeaveFullScreenOfHost(base::WeakPtr<views::Widget> host) {
  if (!host || !host->IsFullscreen()) {
    return;
  }
  for (BrowserWindowInterface* browser : GetAllBrowserWindowInterfaces()) {
    if (WidgetOf(browser) != host.get()) {
      continue;
    }
    if (ExclusiveAccessManager* access = ExclusiveAccessManager::From(browser)) {
      access->fullscreen_controller()->ToggleBrowserFullscreenMode(
          /*user_initiated=*/true);
    }
    return;
  }
}

// Ends the fullscreen transition `browser`'s controller started, for a window whose full screen did not change.
void CompleteFullscreenChange(base::WeakPtr<BrowserWindowInterface> browser) {
  ExclusiveAccessManager* access =
      browser ? ExclusiveAccessManager::From(browser.get()) : nullptr;
  if (access) {
    access->fullscreen_controller()->WindowFullscreenStateChanged();
  }
}

}  // namespace

bool GetTitlebarHeight(BrowserWindowInterface* browser, float* height) {
  if (!browser || !height) {
    return false;
  }
  // The Mini window's buttons sit in its toolbar row (asked while it is built too, before its shell exists).
  if (browser->GetType() == BrowserWindowInterface::TYPE_POPUP) {
    const CluShell* shell = CluShell::From(browser);
    if (shell ? !shell->is_mini() : !IsCreatingMiniWindow()) {
      return false;
    }
    *height = kMiniToolbarHeight;
    return true;
  }
  if (!IsCluWindow(browser)) {
    return false;
  }
  // macOS centers the buttons vertically in the titlebar (BrowserWindowFrame's _shouldCenterTrafficLights), so twice
  // the center y puts them on the top row. Their x comes from macOS 26's 13 pt inset plus half a 14 pt button: 20.
  *height = look::kTrafficLightCenterY * 2;
  return true;
}

bool IsWindowDragArea(BrowserWindowInterface* browser,
                      views::View* browser_view,
                      const gfx::Point& point) {
  CluShell* shell = CluShell::From(browser);
  if (!shell || !browser_view || !browser_view->parent() ||
      IsSecondaryClickEvent()) {
    return false;
  }
  return shell->IsWindowDragArea(views::View::ConvertPointToTarget(
      browser_view->parent(), browser_view, point));
}

bool IsInJoinedFullScreen(BrowserWindowInterface* browser) {
  if (!IsCluWindow(browser)) {
    return false;
  }
  views::Widget* widget = WidgetOf(browser);
  views::Widget* host = FullScreenHostOf(widget);
  return host && host != widget;
}

void ReleaseFullScreenGuests(BrowserWindowInterface* browser) {
  // A guest released during a quit left the host's space, took new bounds and posted its host-exit work into
  // windows the same quit was tearing down; quitting from a full-screen window other spaces had joined crashed there.
  // The guests still leave the host's child windows: AppKit's order out of a host with a bridged child window left on
  // it fails NativeWidgetNSWindowBridge's check.
  if (!IsCluWindow(browser)) {
    return;
  }
  if (IsClosingAllWindows()) {
    DetachFullScreenGuestsOf(WidgetOf(browser));
  } else {
    ReleaseFullScreenGuestsOf(WidgetOf(browser));
  }
}

void SetClosingAllWindows(bool closing) {
  ClosingAllWindowsFlag() = closing;
}

bool IsClosingAllWindows() {
  // Only once the quit closes windows: a Cmd+Q the downloads alert's Don't Quit stops never sends the cancel, but
  // -stopTryingToTerminateApplication resets this.
  return ClosingAllWindowsFlag() && browser_shutdown::IsTryingToQuit();
}

bool RouteFullscreenRequest(BrowserWindowInterface* browser, bool fullscreen) {
  if (!IsInJoinedFullScreen(browser)) {
    return false;
  }
  views::Widget* host = FullScreenHostOf(WidgetOf(browser));
  ExclusiveAccessManager* access = ExclusiveAccessManager::From(browser);
  const FullscreenController* controller =
      access ? access->fullscreen_controller() : nullptr;
  if (!fullscreen &&
      !(controller && controller->IsExtensionFullscreenOrPending())) {
    // Posted: the guest's own request is still on the stack. The guest's controller completes once the guest is let
    // go (CluShell::FollowFullScreenOf()).
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&LeaveFullScreenOfHost, host->GetWeakPtr()));
    return true;
  }
  // An extension's full screen (BrowserExtensionWindowController toggles because the window itself is not full
  // screen) or a page's full screen on another display: the guest already covers the screen and stays as it is. The
  // controller started a transition, which completes now with the window still in the host's full screen.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&CompleteFullscreenChange, browser->GetWeakPtr()));
  return true;
}

bool GetTabModalDialogTop(BrowserWindowInterface* browser, int* y) {
  CluShell* shell = CluShell::From(browser);
  if (!shell || !shell->frame_view() || !y) {
    return false;
  }
  // The frame WebUI fills the client area, so the card's rect in its coordinates is the shown page rect.
  *y = shell->frame_view()->ConvertRectToWidget(shell->shown_page_rect()).y();
  return true;
}

void AdjustColorProviderKey(BrowserWindowInterface* browser,
                            ui::ColorProviderKey& key) {
  if (IsCluWindow(browser) && !key.app_controller) {
    key.app_controller = CluColorSupplier::Get();
  }
}

#if !BUILDFLAG(IS_MAC)
void SetWindowButtonsVisible(views::Widget* widget, bool visible) {}
void SetWidgetIgnoresMouse(views::Widget* widget, bool ignore) {}
std::unique_ptr<TitlebarRevealWatch> WatchTitlebarReveal(
    views::Widget* widget,
    base::RepeatingCallback<void(int, int)> on_reveal) {
  return nullptr;
}
bool IsSecondaryClickEvent() {
  return false;
}
bool JoinFullScreenOf(views::Widget* host,
                      views::Widget* guest,
                      base::OnceClosure on_host_exit) {
  return false;
}
views::Widget* FullScreenHostOf(views::Widget* widget) {
  return nullptr;
}
bool InSettledFullScreen(views::Widget* widget) {
  return false;
}
void ReleaseFullScreenGuestsOf(views::Widget* host) {}
void DetachFullScreenGuestsOf(views::Widget* host) {}
void ReleaseFullScreenFocus(views::Widget* guest) {}
bool WindowButtonsShownForTesting(views::Widget* widget) {
  return false;
}
bool SkippedByWindowCyclingForTesting(views::Widget* widget) {
  return false;
}
void ClickCloseButtonForTesting(views::Widget* widget) {}
std::unique_ptr<WindowChromeProbe> ProbeWindowChromeForTesting(
    views::Widget* widget) {
  return nullptr;
}
void LeaveFullScreenOf(views::Widget* guest) {}
#endif

}  // namespace clu
