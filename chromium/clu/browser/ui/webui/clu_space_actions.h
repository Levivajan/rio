// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_SPACE_ACTIONS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_SPACE_ACTIONS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "ui/views/widget/widget.h"

class Profile;
class SessionID;

// What moves rows, pages and windows when spaces change across profiles. Each step runs in the
// order that keeps every model and window consistent: windows leave a space before its rows go, rows leave one
// profile's model before CluSpacesService moves the space, and the other profile's model takes them right after.
// Profiles load lazily here: an action that needs a profile's rows loads it first.
namespace clu {

class CluWindowState;

// The window swap of a cross-profile switch: the target window takes the source window's bounds and shows at
// opacity 0; once its frame WebUI shows the space, has painted it and the window's compositor has presented that, it
// shows at once over the source, which hides once the target has presented a frame at full opacity. No cross-fade (issue #3): one would show both profiles' favorites strips at once. It belongs to
// the target window and stops when either window goes.
class CluWindowFade {
 public:
  // `close_source` closes the source window at the end instead of hiding it (a window whose profile has no space
  // left).
  CluWindowFade(base::WeakPtr<CluWindowState> from,
                base::WeakPtr<CluWindowState> to,
                bool close_source);
  CluWindowFade(const CluWindowFade&) = delete;
  CluWindowFade& operator=(const CluWindowFade&) = delete;
  ~CluWindowFade();

  void Start();
  // Ends the fade now: the target fully shown, the source hidden (or closed).
  void Finish();
  bool finished() const { return finished_; }

  // Tests: called on every step with the target's opacity, whether the source is still visible, whether the
  // target's frame showed its space when it became visible, and how many frames the target's compositor has
  // presented since its frame painted the space.
  using TickObserver =
      base::RepeatingCallback<void(float opacity,
                                   bool source_visible,
                                   bool target_frame_ready,
                                   int presentations)>;
  static void SetTickObserverForTesting(TickObserver observer);
  // Tests: runs at the target frame's first paint with the closure that starts the rise, so a test can paint late.
  using PaintGate = base::RepeatingCallback<void(base::OnceClosure rise)>;
  static void SetPaintGateForTesting(PaintGate gate);

  // A frame that never paints (a load failure, a crash) must not leave an invisible window over the source. Only a
  // cap: the fade waits for the paint, which a new profile's first window on a busy Mac can take seconds to reach.
  static constexpr base::TimeDelta kPaintCap = base::Seconds(5);

 private:
  void OnFrameReady();
  void OnFramePainted();
  void Rise();
  void Show();
  // Runs `next` once the target's compositor has put its next frame on screen (at once without a compositor).
  void WhenPresented(void (CluWindowFade::*next)());

  base::WeakPtr<CluWindowState> from_;
  base::WeakPtr<CluWindowState> to_;
  const bool close_source_;
  base::OneShotTimer paint_cap_;
  bool finished_ = false;
  // Frames the target's compositor presented after its frame painted the space.
  int presentations_ = 0;
  // The target joined the full-screen space of the window it came from (JoinFullScreenOf()).
  bool joined_full_screen_ = false;
  // The source keeps its key look (colored window buttons) while the target, already key,
  // waits at opacity 0 over it; without it the buttons on screen went grey for the wait and back at the swap.
  std::unique_ptr<views::Widget::PaintAsActiveLock> source_active_;
  base::WeakPtrFactory<CluWindowFade> weak_ptr_factory_{this};
};

namespace space_actions {

// Every Clu window now (one CluWindowState per Browser with the Clu layout).
std::vector<CluWindowState*> AllWindows();

// spaces.switch from `window`: a space of its own profile switches in place (CluWindowState::ShowSpace()); a space
// of another profile shows the group's window of that profile, made at the same bounds when the group has none, and
// fades it in over `window`, which hides. `done(true)` once the switch is under way; false for a no-op (an index past
// the end, a step past either end, the space already shown, a private window).
void SwitchWindow(CluWindowState* window,
                  const SwitchTarget& target,
                  base::OnceCallback<void(bool)> done = base::NullCallback());
void SwitchWindowToSpace(
    CluWindowState* window,
    const std::string& space_id,
    bool close_source,
    base::OnceCallback<void(bool)> done = base::NullCallback());

// spaces.create: the space joins the list and `window` switches to it.
base::expected<std::string, SpacesError> CreateSpace(
    CluWindowState* window,
    const std::optional<std::string>& name,
    const std::optional<SpaceIconInput>& icon,
    const std::optional<std::string>& color,
    const std::optional<std::string>& profile_id);

// spaces.delete: the last space is refused. Windows showing the space switch
// to the previous space (else the next), its rows go to the archive with reason delete, then it leaves the list.
void DeleteSpace(
    const std::string& space_id,
    base::OnceCallback<void(base::expected<void, SpacesError>)> done,
    bool undo = false);
// DeleteSpace() for a user's delete: a toast in the window that is in front once it is done offers Undo, and
// Cmd+Shift+T brings the space back too, with its folders and tabs (CluSpacesService::RestoreSpace()).
void DeleteSpaceWithUndo(
    CluWindowState* window,
    const std::string& space_id,
    base::OnceCallback<void(base::expected<void, SpacesError>)> done);
// The switcher icon menu's Delete Space…: asks first with the pinned and Today counts, then deletes.
void ConfirmDeleteSpace(CluWindowState* window, const std::string& space_id);

// spaces.setProfile: a space with tabs answers needs-confirmation with their count until `confirmed`. Its rows move
// to the other profile's model (pages reload there without history when shown) and windows showing it follow it.
struct SetProfileResult {
  bool needs_confirmation = false;
  int tab_count = 0;
};
void SetSpaceProfile(
    const std::string& space_id,
    const std::string& profile_id,
    bool confirmed,
    base::OnceCallback<void(base::expected<SetProfileResult, SpacesError>)>
        done);

// tabs.move and tabs.bulk with a target, and Move To: a target in a space of another profile moves the rows across
// profiles. Without `confirmed` such a move answers kNeedsConfirmation and changes nothing; with `ask` the window asks
// in its overlay first ("Move to <profile>?"). A target in the window's own profile moves in place.
enum class MoveStatus { kMoved, kNeedsConfirmation };
void MoveRows(
    CluWindowState* window,
    std::vector<std::string> ids,
    DropTarget target,
    bool confirmed,
    bool ask,
    base::OnceCallback<void(base::expected<MoveStatus, TreeError>)> done);

// True when `target` is a space of another profile than `window`'s.
bool IsCrossProfile(CluWindowState* window, const DropTarget& target);

// "Move tab to <space>" in the command bar and Move Tab to Space 1 to 9: the window's active row, like a drop on the
// space's icon: a Today row to the top of its Today, a pinned row or a favorite to the end of its Pinned.
// Another profile asks first. CanMoveActiveRowTo() is false without a row, for its own space and for an unknown one.
bool CanMoveActiveRowTo(CluWindowState* window, std::string_view space_id);
void MoveActiveRowTo(CluWindowState* window, const std::string& space_id);
// The same from a Blank Window, whose tabs are no rows: they go to the top of the space's Today in a main window, live
// in the window's own profile, by their address in another one, which asks first.
void MoveBlankTabs(CluWindowState* window,
                   std::vector<std::string> tab_ids,
                   const std::string& space_id);

// window.newPrivate and Cmd+Shift+N: Chromium's incognito window of the profile, with Clu's private shell.
void OpenPrivateWindow(Profile* profile);
// window.newBlank and Ctrl+Cmd+N: a window of the profile whose tabs are in no space, opening on the command bar.
void OpenBlankWindow(Profile* profile);

// A quit begins (`closing`, before any window closes) or is cancelled. Beginning, Local State's last active
// profiles keep one profile per shown window, so a group's hidden space windows never come back as windows of their
// own, and each shown window that was in full screen (its own or another's it joined) is kept in
// kCluRestoreFullScreenPref as its profile and its place among that profile's windows (PlanQuitSession()). The hidden
// windows of the profiles that stay go in kCluRestoreHiddenPref the same way, so the launch closes them again. A
// window joined to a hidden window's full screen and that host go in kCluRestoreJoinedPref, so both come back and the
// guest rejoins the host. A cancelled quit forgets all three; ProfileManager has saved the list again.
void PrepareSessionForQuit(bool closing);

// A window took a space, or closed: Local State keeps each window's space at its place in the session
// (kCluWindowSpacesPref). Nothing while every window closes, when PrepareSessionForQuit() has written the last one.
void SaveWindowSpaces();

// A window is being built (CluWindowState's constructor). One session restore makes keeps its place among its
// profile's windows (CluWindowState::launch_ordinal()), which also records that session restore made it. One at the
// place of a window the quit left hidden by a cross-profile switch (kCluRestoreHiddenPref) closes once session restore
// has shown it, only during its profile's first restore in this process, and stays when it holds a page the launch
// opened. The process's first window takes both lists out of Local State. A window of its profile's first restore also
// opens on the space it showed (CluWindowState::set_launch_space()).
void NoteLaunchWindow(CluWindowState* window);
// True for a window the launch's session restore builds at the place of a Blank Window (kBlankWindowSpace).
// CluWindowState's constructor asks before it takes the profile's rows.
bool ComesBackBlank(CluWindowState* window);
// The Recently Closed entry of the window `browser_id` of `profile` goes, for a window the launch closed
// again (NoteLaunchWindow()), so History never reopens it. Nothing happens without one.
void ForgetClosedWindow(Profile* profile, const SessionID& browser_id);

// `window` is a window the launch's session restore brought back, at the place among its profile's windows a
// window that quit in full screen had: the window enters full screen, once. Once both windows of a joined
// pair are back, the guest rejoins the host's full screen as soon as the host is in it, once. A window of a profile
// not made by session restore ends that profile's entries. CluWindowState::OnModelLoaded() never asks for a window
// made for a space.
void RestoreFullScreenOnce(CluWindowState* window);
// RestoreFullScreenOnce() with `session_restore` in place of whether session restore made the window
// (launch_ordinal()).
void RestoreFullScreenOnceForTesting(CluWindowState* window,
                                     bool session_restore);
// The next RestoreFullScreenOnce() reads Local State again, as the process's first window does.
void ResetLaunchFullScreenForTesting();

}  // namespace space_actions

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_SPACE_ACTIONS_H_
