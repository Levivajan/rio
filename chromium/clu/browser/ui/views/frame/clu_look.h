// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_VIEWS_FRAME_CLU_LOOK_H_
#define CLU_BROWSER_UI_VIEWS_FRAME_CLU_LOOK_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_provider_key.h"

namespace ui {
class ColorProvider;
}  // namespace ui

namespace views {
class Widget;
}  // namespace views

// The native half of Clu's look: the colors Chromium draws in a Clu window and the macOS window buttons. The numbers
// come from clu_look_tokens.h, generated from src/shared/look/tokens.ts.
namespace clu {

// Clu's color initializer: BrowserWidget::GetColorProviderKey() puts it in a normal Clu window's key as the app
// controller (clu::AdjustColorProviderKey), so it runs after every Chromium mixer and only for Clu windows; child
// widgets (bubbles, dialogs, the find bar, menus) inherit the window's key. It sets surfaces only: the accent stays
// whatever the key's user color gives (the space theme).
class CluColorSupplier : public ui::ColorProviderKey::InitializerSupplier {
 public:
  static CluColorSupplier* Get();

  CluColorSupplier();
  CluColorSupplier(const CluColorSupplier&) = delete;
  CluColorSupplier& operator=(const CluColorSupplier&) = delete;
  ~CluColorSupplier() override;

  // ui::ColorProviderKey::InitializerSupplier:
  void AddColorMixers(ui::ColorProvider* provider,
                      const ui::ColorProviderKey& key) const override;
};

// The colors the mixer sets, by mode, for the tests.
struct CluNativeColors {
  SkColor frame;
  SkColor surface;
  SkColor page;
  SkColor focus_ring;
  SkColor separator;
  // The focused split pane's outline: the space accent, else the default strong accent.
  SkColor split_focus;
  // The 2 x 24 pill in a two-pane split's gap (Chromium's native resize area), as the frame draws it for 3 and 4
  // panes (split.css): #a9a3a8 in light, white at 38% in dark.
  SkColor split_handle;
};
CluNativeColors NativeColorsFor(ui::ColorProviderKey::ColorMode mode,
                                std::optional<SkColor> accent = std::nullopt);
// The two-pane split's pill in `chrome`, the chrome set the frame wears for the space's tint (shell.setChrome),
// so it matches the pill the frame draws for 3 and 4 panes. Before the frame has said, the window's color mode.
SkColor SplitHandleColor(std::optional<ui::ColorProviderKey::ColorMode> chrome,
                         ui::ColorProviderKey::ColorMode window_mode);
// A window's color mode, read from its color provider (views code can't reach the protected
// Widget::GetColorProviderKey()): the page color CluColorSupplier sets from the key's mode, dark or light.
ui::ColorProviderKey::ColorMode WindowColorMode(const ui::ColorProvider& provider);

// In :frame (clu_look_hooks.cc, clu_window_buttons_mac.mm):
// Shows or hides macOS's close, minimize and zoom buttons (they follow the sidebar: hidden while it is hidden or in
// focus mode). No-op off Mac or for a widget without a native window.
void SetWindowButtonsVisible(views::Widget* widget, bool visible);
// Lets clicks pass through a widget's window to the window under it (the hover card, which only shows a title).
void SetWidgetIgnoresMouse(views::Widget* widget, bool ignore);
// While `widget`'s window is in macOS full screen, follows the bar macOS slides down over the screen's top when
// the pointer reaches it (the menu bar and the titlebar with the window's buttons). The bar is made clear, and
// `on_reveal` gets how far in points the top row moves down so the buttons sit in it and how far the bar reaches
// below the window's top, both 0 once the bar is gone. The watch ends when the returned object goes. Null off Mac
// or for a widget without a native window.
class TitlebarRevealWatch {
 public:
  virtual ~TitlebarRevealWatch() = default;
  // Ends the watch and leaves its accessory on the window, for a window whose views are being torn down. Taking
  // the accessory off makes AppKit relayout the titlebar, which asks the browser frame for its height
  // (BrowserWindowFrame's _titlebarHeight) while that frame's BrowserView is half destroyed.
  virtual void Abandon() {}
};
std::unique_ptr<TitlebarRevealWatch> WatchTitlebarReveal(
    views::Widget* widget,
    base::RepeatingCallback<void(int, int)> on_reveal);
// True while the app handles a right click or a Control-click: the drag area then gives the click to the frame WebUI
// so its menu opens, and only a left drag moves the window. False off Mac.
bool IsSecondaryClickEvent();
// A switch to a space of another profile, made from a window in macOS full screen, stays in that full-screen
// space. `guest` (the other profile's window) joins `host`'s space as its child window over the whole screen, and can
// never open a full-screen space of its own. While it is joined the host stays out of window cycling and the Window
// menu, hands any activation to the guest, and its bar's close button closes the guest; the guest shows no window
// buttons of its own (the host's bar buttons sit over its top row). `on_host_exit` runs once if the host leaves full
// screen while the guest is joined, or is about to close (ReleaseFullScreenGuestsOf()). False, with nothing done,
// when `host` is not in its own full screen or `guest` is. False off Mac.
bool JoinFullScreenOf(views::Widget* host,
                      views::Widget* guest,
                      base::OnceClosure on_host_exit);
// The window whose full screen `widget` shows in: `widget` in its own full screen, the host it joined, else null.
views::Widget* FullScreenHostOf(views::Widget* widget);
// True when `widget` is in its own macOS full screen and no full-screen transition runs, so its frame is final. Its
// frame need not be the display's: on a display with a camera notch macOS keeps it below the notch. False off Mac.
bool InSettledFullScreen(views::Widget* widget);
// Before `host` closes: every guest joined to its full screen leaves it (as LeaveFullScreenOf()) and takes `host`'s
// windowed bounds, then its `on_host_exit` runs. No-op when none joined.
void ReleaseFullScreenGuestsOf(views::Widget* host);
// Before `host` closes in a quit: every guest joined to its full screen ends its join and leaves `host`'s child
// windows and takes `host`'s windowed bounds, so the session saves those (no `on_host_exit`); the same quit closes it.
// No-op when none joined.
void DetachFullScreenGuestsOf(views::Widget* host);
// The host `guest` joined takes focus and window cycling back while `guest` still sits over it (a switch back to the
// host fades it in under the guest). No-op when it joined nothing.
void ReleaseFullScreenFocus(views::Widget* guest);
// Ends JoinFullScreenOf() for `guest`, which becomes a window of its own again. No-op when it joined nothing.
void LeaveFullScreenOf(views::Widget* guest);
// Tests: whether `widget`'s close button shows (on its bar in full screen), whether Cmd+' and the Window menu skip
// the window, and a click on its close button (its action while a full-screen bar is out of sight). False and no-ops
// off Mac.
bool WindowButtonsShownForTesting(views::Widget* widget);
bool SkippedByWindowCyclingForTesting(views::Widget* widget);
void ClickCloseButtonForTesting(views::Widget* widget);
// Tests: from now until the returned probe goes, counts each time `widget`'s window takes a
// new appearance (the browser window drops a set to the one it has) and each time one of its window buttons hides,
// shows or changes alpha (key-value observation, so a button set to the same value counts too). Null off Mac or
// without a native window.
class WindowChromeProbe {
 public:
  virtual ~WindowChromeProbe() = default;
  virtual int appearance_sets() const = 0;
  virtual int button_changes() const = 0;
};
std::unique_ptr<WindowChromeProbe> ProbeWindowChromeForTesting(
    views::Widget* widget);

}  // namespace clu

#endif  // CLU_BROWSER_UI_VIEWS_FRAME_CLU_LOOK_H_
