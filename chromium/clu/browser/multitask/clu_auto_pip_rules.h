// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MULTITASK_CLU_AUTO_PIP_RULES_H_
#define CLU_BROWSER_MULTITASK_CLU_AUTO_PIP_RULES_H_

#include <optional>

#include "base/time/time.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

// Where a call or video popped out by a window's occlusion goes (Chromium's
// AutoPictureInPictureOnWindowOccluded, on in Rio through the field trial
// testing config). Pure, so clu_unittests covers it.
namespace clu {

// AutoPictureInPictureWindowOcclusionHelperBase::OcclusionState, mirrored so
// the rule needs no chrome target.
enum class AutoPipOcclusion { kVisible, kOccluded, kHidden };

// What macOS says about the opener's window when its occlusion changes.
struct AutoPipWindowFacts {
  // -[NSWindow isOnActiveSpace]: the window is on the Space the user is on.
  bool on_active_space = true;
  // NSWindowStyleMaskFullScreen: the window is its own full-screen Space.
  bool full_screen = false;
  // NSWindowCollectionBehaviorFullScreenAuxiliary: the window can sit on
  // another app's full-screen Space. The rules don't read it; the browser
  // tests check the pop-out has it.
  bool joins_full_screen_spaces = false;
};

// True when an occlusion comes from the user leaving the window's Space (a
// swipe or Ctrl+arrow to another app's full screen or another desktop).
// Chromium orders the pop-out it opens then next to the window on the Space
// the user left, where its compositor stays hidden, so it shows up empty
//; Rio moves that pop-out to the user's Space. A full-screen window
// counts as left even before macOS reports the switch, since only leaving its
// Space occludes it. A window covered by another app on the user's own Space,
// kVisible and kHidden are not a Space change.
bool OcclusionLeavesTheSpace(AutoPipOcclusion reported,
                             const AutoPipWindowFacts& facts);

// How long after macOS reconfigures its displays (mirroring or
// extending to a TV over AirPlay, a display added or removed, a new
// resolution) a window it reports covered is still that reconfiguration.
inline constexpr base::TimeDelta kDisplayChangeSettle = base::Seconds(3);

// True when Rio holds a report back until the displays settle:
// `since_display_change` is the time since the last display change (none since
// launch: nullopt) and `last_forwarded` the state the tab helper last heard.
// Held: a covered or hidden window, and a shown one while the tab helper
// believes it covered, since that would close a pop-out the user opened by
// covering Rio before the change. Once the displays settle Rio passes on the
// window's state then if it differs from `last_forwarded`, so a moment's cover
// from mirroring or extending to a TV has gone back to shown and pops nothing
// out, and a real cover pops out after the wait.
bool HeldForDisplayChange(AutoPipOcclusion reported,
                          AutoPipOcclusion last_forwarded,
                          std::optional<base::TimeDelta> since_display_change);

// The pop-out opened by leaving a window's Space, on the display the user is
// on rather than the display of the window left behind.
struct AutoPipPlacement {
  // The work area of the display the user is on.
  gfx::Rect work_area;
  // The page's requested inner size, already fitted to that display by
  // Chromium's cap on site requests. Empty when the page asked for none.
  gfx::Size requested_inner;
  // The pop-out's frame: its window size minus its page size.
  gfx::Size frame_margin;
};

// The pop-out's window bounds: the page's size plus the frame (a fifth of the
// work area when the page asked for none), at least Chromium's 240 by 52 page
// minimum, at most 80% of the work area, in the bottom-right corner with
// Chromium's 2% margin, inside the work area. Empty for an empty work area.
gfx::Rect AutoPipBoundsOnUserDisplay(const AutoPipPlacement& placement);

}  // namespace clu

#endif  // CLU_BROWSER_MULTITASK_CLU_AUTO_PIP_RULES_H_
