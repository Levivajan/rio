// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_NOTCH_CLU_NOTCH_CONTROLLER_H_
#define CLU_BROWSER_NOTCH_CLU_NOTCH_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "clu/browser/commands/command_table.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/gfx/geometry/rect.h"

class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

namespace views {
class Widget;
}  // namespace views

// The notch (beta), Mac only, both parts off by default:
// - beta.notchCommandBar: a global chord (Cmd+Shift+Option+N, or shortcuts.custom["notch.commandBar"], never one a
//   command uses) opens Rio's command bar from any app in a borderless panel that grows out of the notch, or drops
//   from the top center of a screen without one. The panel hosts chrome://clu-overlay bound to the last active Rio
//   window (a new one when none is open), whose command bar session it shows (CluWindowState::OpenCommandBarInNotch);
//   the window itself is neither raised nor covered. The panel's document stays loaded while hidden, so keys typed
//   right after the chord reach the bar. Escape, or a click into another app, closes it and hands focus back; a
//   result shows the Rio window after it ran.
// - beta.notchNowPlaying: while a Rio tab plays heard media, or after the card paused it, a pill beside the notch
//   (artwork left, waveform right) that grows into a card with controls under the pointer. Fed from Rio's own tabs
//   (CluMediaCards::NowPlaying of normal windows), never MediaRemote; it never activates Rio. Hidden without a notch,
//   in full screen (below the notch too) and while a Rio tab shares a screen or window; both panels opt out of
//   screen capture.
// With both switches off it registers no chord, runs no timer, watches no mouse and makes no panel; it only listens
// to the settings for the switches. One instance for the browser process, on the UI thread.
namespace clu {

class CluNotchController : public CluAppSettings::Observer,
                           public ui::GlobalAcceleratorListener::Observer {
 public:
  // Made by the first Rio window (CluWindowAppState). Null before.
  static CluNotchController* Get();
  static void EnsureCreated();

  // The Rio window a notch panel's document belongs to, or null when `contents` is no notch panel's (CluBridgeHost
  // binds the panel's overlay document to that window, as the settings window's).
  static BrowserWindowInterface* BrowserFor(content::WebContents* contents);
  // Whether a page of `browser`, a tab or the open Peek's page, captures a screen or a window.
  static bool SharesScreen(BrowserWindowInterface* browser);

  CluNotchController(const CluNotchController&) = delete;
  CluNotchController& operator=(const CluNotchController&) = delete;

  // CluAppSettings::Observer:
  void OnAppSettingsChanged() override;

  // ui::GlobalAcceleratorListener::Observer:
  void OnKeyPressed(const ui::Accelerator& accelerator) override;
  void ExecuteCommand(const std::string& accelerator_group_id,
                      const std::string& command_id) override;

  // The chord pressed: opens the bar in the notch panel, or closes it when it is open.
  void ToggleCommandBar();

  // clu_browsertests.
  std::optional<CommandAccelerator> registered_chord() const {
    return registered_;
  }
  // The command panel while it shows a session; the warm one also while hidden.
  views::Widget* command_panel_for_testing();
  views::Widget* warm_command_panel_for_testing();
  views::Widget* now_playing_panel_for_testing();
  bool now_playing_watching_for_testing() const {
    return now_playing_timer_.IsRunning();
  }
  void UpdateNowPlayingForTesting() { UpdateNowPlaying(); }

 private:
  class Panel;
  // The Objective-C objects it holds: the app that had focus, the pointer monitors.
  struct Mac;

  CluNotchController();
  ~CluNotchController() override;

  // Registers or drops the chord and starts or stops the now playing watch to match the switches.
  void Apply();
  void SetChord(std::optional<CommandAccelerator> chord);

  // The command bar session the panel showed ended (Escape, a result, the window closed), in a task after the end:
  // `ran_result` shows the Rio window, otherwise focus goes back to the app that had it. A stale `generation` (an
  // older session's) does nothing.
  void OnCommandBarClosed(int generation, bool ran_result);
  // The panel for `browser`'s document on a screen with or without a notch, loaded and hidden; the warm one when it
  // matches.
  void EnsureCommandPanel(BrowserWindowInterface* browser, bool has_notch);
  void WarmCommandPanel();
  // The panel lost key status while it showed: the session ends.
  void OnCommandPanelDeactivated();
  void HideCommandPanel();
  void CloseCommandPanel();
  static void DisposePanel(std::unique_ptr<Panel> panel);

  // Every second while beta.notchNowPlaying is on: shows, moves or hides the pill.
  void UpdateNowPlaying();
  void HideNowPlaying();
  // The pointer moved: the pill grows into the card under it and shrinks back once it leaves.
  void OnMouseMoved();

  // The panel showing a window's document goes when that window closes.
  void OnBrowserClosed(BrowserWindowInterface* browser);

  base::ScopedObservation<CluAppSettings, CluAppSettings::Observer>
      settings_observation_{this};
  std::optional<CommandAccelerator> registered_;

  std::unique_ptr<Panel> command_panel_;
  bool command_showing_ = false;
  int command_generation_ = 0;
  std::unique_ptr<Mac> mac_;

  std::unique_ptr<Panel> now_playing_panel_;
  bool now_playing_expanded_ = false;
  gfx::Rect pill_bounds_;
  gfx::Rect expanded_bounds_;
  base::RepeatingTimer now_playing_timer_;

  base::WeakPtrFactory<CluNotchController> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_NOTCH_CLU_NOTCH_CONTROLLER_H_
