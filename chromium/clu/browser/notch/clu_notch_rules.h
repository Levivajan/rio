// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_NOTCH_CLU_NOTCH_RULES_H_
#define CLU_BROWSER_NOTCH_CLU_NOTCH_RULES_H_

#include <optional>

#include "base/containers/span.h"
#include "base/values.h"
#include "clu/browser/commands/command_table.h"
#include "ui/gfx/geometry/rect.h"

// The notch's rules (beta): where the notch is on a screen, where the command bar panel and
// the now playing pill go, which global chord opens the bar, and when now playing may show. Pure, so clu_unittests
// covers them; CluNotchController (clu_notch_controller_mac.mm) feeds them NSScreen and Rio's own state.
namespace clu {

// The command id the chord is stored under in shortcuts.custom ("Cmd+Shift+Option+N" by default, null for no key).
// The default is a chord no command of the table uses (Cmd+Option+N is New Mini Window); src/shared/notch.ts names
// the same id and chord for the Shortcuts pane.
inline constexpr char kNotchCommandBarShortcutId[] = "notch.commandBar";
inline constexpr char kNotchCommandBarDefaultChord[] = "Cmd+Shift+Option+N";

// The command bar panel: the bar's own width plus the black rim that grows out of the notch.
inline constexpr int kNotchCommandWidth = 600;
inline constexpr int kNotchCommandHeight = 460;
// Without a notch the bar drops this far below the top of the visible frame (under the menu bar).
inline constexpr int kNotchlessDropGap = 8;
// Now playing: artwork and waveform each get this much beside the notch; the hover card's size below it.
inline constexpr int kNowPlayingWing = 44;
inline constexpr int kNowPlayingCardWidth = 400;
inline constexpr int kNowPlayingCardHeight = 224;
inline constexpr int kNowPlayingCardGap = 10;

// One screen in screen coordinates (top-left origin, as display::Display): its frame, its visible frame (no menu
// bar, no Dock), NSScreen's safeAreaInsets.top, and the widths of auxiliaryTopLeftArea and auxiliaryTopRightArea.
struct NotchScreen {
  gfx::Rect bounds;
  gfx::Rect work_area;
  int safe_area_top = 0;
  int aux_left_width = 0;
  int aux_right_width = 0;
};

// `notch` is empty when the screen has none (an older Mac, an external display, junk insets).
struct NotchGeometry {
  bool has_notch = false;
  gfx::Rect notch;
};

NotchGeometry ComputeNotch(const NotchScreen& screen);

// The command bar panel: flush with the top of the screen and centered on the notch, so the bar grows out of it;
// without a notch, centered on the screen just under the menu bar, with no notch drawn. Kept inside the screen.
gfx::Rect CommandPanelBounds(const NotchScreen& screen);

// The compact pill (artwork left of the notch, waveform right) and, on hover, the pill plus the card under it.
// Empty without a notch: notchless displays keep the sidebar's media card and get no floating widget.
gfx::Rect NowPlayingPillBounds(const NotchScreen& screen);
gfx::Rect NowPlayingExpandedBounds(const NotchScreen& screen);

// The global chord: shortcuts.custom["notch.commandBar"] when it is an assignable chord, nullopt when it is null
// (the user removed the key), else (missing or junk) Cmd+Shift+Option+N. A chord that a command of `table` answers to
// with `custom_shortcuts` applied gives nullopt: a global hot key would take it from Rio's own windows.
std::optional<CommandAccelerator> NotchCommandBarChord(
    const base::DictValue& custom_shortcuts,
    base::span<const CommandSpec> table);
std::optional<CommandAccelerator> NotchCommandBarChord(
    const base::DictValue& custom_shortcuts);

// A normal-level window's bounds (CGWindowListCopyWindowInfo, screen coordinates) fill `screen` in full screen: the
// whole frame, or on a notched screen the frame below the camera housing, where macOS puts full screen windows.
bool IsFullScreenWindowRect(const gfx::Rect& window, const NotchScreen& screen);

struct NowPlayingInputs {
  bool switch_on = false;
  bool has_notch = false;
  // A Rio tab plays heard media, or the card paused it (CluMediaCards::NowPlaying).
  bool playing = false;
  // The frontmost app (Rio or any other) fills the notch's screen in full screen.
  bool full_screen = false;
  // A Rio tab captures a screen or a window. Other apps' screen sharing (Zoom, FaceTime) is not detected; the panels
  // opt out of capture instead (NSWindowSharingNone), which keeps them out of the shared picture where macOS honors it.
  bool screen_sharing = false;
};

bool ShouldShowNowPlaying(const NowPlayingInputs& inputs);

}  // namespace clu

#endif  // CLU_BROWSER_NOTCH_CLU_NOTCH_RULES_H_
