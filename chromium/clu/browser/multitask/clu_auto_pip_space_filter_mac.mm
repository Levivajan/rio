// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_auto_pip_space_filter.h"

#import <Cocoa/Cocoa.h>
#include <CoreGraphics/CoreGraphics.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/picture_in_picture/auto_picture_in_picture_window_occlusion_helper_web_contents.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "content/public/browser/web_contents.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/widget/widget.h"

namespace clu {
namespace {

using OcclusionHelper = AutoPictureInPictureWindowOcclusionHelperBase;
using OcclusionState = OcclusionHelper::OcclusionState;

// On a tab's WebContents while its last occlusion came from the user leaving
// its window's Space.
const void* const kLeftItsSpaceKey = &kLeftItsSpaceKey;

AutoPipOcclusion ToRule(OcclusionState state) {
  switch (state) {
    case OcclusionState::kVisible:
      return AutoPipOcclusion::kVisible;
    case OcclusionState::kOccluded:
      return AutoPipOcclusion::kOccluded;
    case OcclusionState::kHidden:
      return AutoPipOcclusion::kHidden;
  }
  return AutoPipOcclusion::kHidden;
}

// When macOS last changed its displays, null before the first change.
base::TimeTicks& LastDisplayChange() {
  static base::TimeTicks last;
  return last;
}

void NoteDisplayChange() {
  LastDisplayChange() = base::TimeTicks::Now();
}

// Called on the main thread as a reconfiguration begins and again as it ends.
void OnDisplayReconfiguration(CGDirectDisplayID display,
                              CGDisplayChangeSummaryFlags flags,
                              void* user_info) {
  NoteDisplayChange();
}

std::optional<base::TimeDelta> SinceDisplayChange() {
  const base::TimeTicks last = LastDisplayChange();
  if (last.is_null()) {
    return std::nullopt;
  }
  return base::TimeTicks::Now() - last;
}

// Marked before the tab helper sees the state, since that may pop the call
// out. A hidden tab keeps its mark: the helper changes nothing for it.
void Forward(content::WebContents* contents,
             const OcclusionHelper::OcclusionStateChangedCallback& callback,
             OcclusionState state) {
  const AutoPipOcclusion reported = ToRule(state);
  if (reported != AutoPipOcclusion::kHidden) {
    if (OcclusionLeavesTheSpace(
            reported, AutoPipFactsForWindow(contents->GetTopLevelNativeWindow()))) {
      contents->SetUserData(kLeftItsSpaceKey,
                            std::make_unique<base::SupportsUserData::Data>());
    } else {
      contents->RemoveUserData(kLeftItsSpaceKey);
    }
  }
  callback.Run(state);
}

// Chromium's helper for one tab, with Rio's pass-through between it and the
// tab helper. While the displays settle it holds reports back
// (HeldForDisplayChange()), then passes on the window's state if it differs
// from what the tab helper last heard. The tab helper also reads the state
// itself (on a tab switch, and as a pop-out opens), so while observing it reads
// what it last heard too, never the state still settling.
class MarkingHelper : public AutoPictureInPictureWindowOcclusionHelperWebContents {
 public:
  MarkingHelper(content::WebContents* contents,
                OcclusionHelper::OcclusionStateChangedCallback callback)
      // The base owns this callback and runs it only while observing; it
      // never runs during construction, so `this` is safe to bind.
      : AutoPictureInPictureWindowOcclusionHelperWebContents(
            contents,
            base::BindRepeating(&MarkingHelper::OnReported,
                                base::Unretained(this))),
        contents_(contents),
        callback_(std::move(callback)),
        last_forwarded_(LiveState()) {}

  void StartObserving() override {
    AutoPictureInPictureWindowOcclusionHelperWebContents::StartObserving();
    if (!observing_) {
      // Chromium reports nothing on start: the tab helper reads the state.
      observing_ = true;
      last_forwarded_ = LiveState();
    }
  }

  void StopObserving() override {
    AutoPictureInPictureWindowOcclusionHelperWebContents::StopObserving();
    observing_ = false;
    settle_timer_.Stop();
  }

  OcclusionState GetOcclusionState() const override {
    return observing_ ? last_forwarded_ : LiveState();
  }

 private:
  OcclusionState LiveState() const {
    return AutoPictureInPictureWindowOcclusionHelperWebContents::
        GetOcclusionState();
  }

  // The base reports GetOcclusionState(), which here is what the tab helper
  // last heard, so the new state is read from the base.
  void OnReported(OcclusionState) {
    const OcclusionState state = LiveState();
    const std::optional<base::TimeDelta> since = SinceDisplayChange();
    if (HeldForDisplayChange(ToRule(state), ToRule(last_forwarded_), since)) {
      // A newer change restarts the wait in Recheck().
      if (!settle_timer_.IsRunning()) {
        settle_timer_.Start(FROM_HERE, kDisplayChangeSettle - *since, this,
                            &MarkingHelper::Recheck);
      }
      return;
    }
    Pass(state);
  }

  void Recheck() {
    if (!observing_) {
      return;
    }
    if (const std::optional<base::TimeDelta> since = SinceDisplayChange();
        since && *since < kDisplayChangeSettle) {
      settle_timer_.Start(FROM_HERE, kDisplayChangeSettle - *since, this,
                          &MarkingHelper::Recheck);
      return;
    }
    const OcclusionState state = LiveState();
    if (state != last_forwarded_) {
      Pass(state);
    }
  }

  void Pass(OcclusionState state) {
    last_forwarded_ = state;
    Forward(contents_, callback_, state);
  }

  // The tab helper owns this helper, so the WebContents outlives it.
  const raw_ptr<content::WebContents> contents_;
  const OcclusionHelper::OcclusionStateChangedCallback callback_;
  bool observing_ = false;
  // What the tab helper last heard.
  OcclusionState last_forwarded_;
  base::OneShotTimer settle_timer_;
};

std::unique_ptr<OcclusionHelper> CreateMarkingHelper(
    content::WebContents* contents,
    OcclusionHelper::OcclusionStateChangedCallback callback) {
  return std::make_unique<MarkingHelper>(contents, std::move(callback));
}

// The pop-out's frame: its window size minus its page size.
gfx::Size FrameMargin(views::Widget* widget, content::WebContents* child) {
  gfx::Size page = child->GetContainerBounds().size();
  if (page.IsEmpty()) {
    page = widget->GetClientAreaBoundsInScreen().size();
  }
  gfx::Size margin = widget->GetWindowBoundsInScreen().size();
  margin.Enlarge(-page.width(), -page.height());
  return margin;
}

void BringToUserSpace(base::WeakPtr<content::WebContents> opener,
                      base::WeakPtr<content::WebContents> child) {
  auto* manager = PictureInPictureWindowManager::GetInstance();
  // The pop-out may have closed or been replaced since the notification.
  if (!opener || !child || manager->GetWebContents() != opener.get() ||
      manager->GetChildWebContents() != child.get()) {
    return;
  }
  views::Widget* widget =
      views::Widget::GetWidgetForNativeWindow(child->GetTopLevelNativeWindow());
  if (!widget) {
    return;
  }

  // The display the user is on, never the one of the full-screen window left
  // behind.
  display::Screen* screen = display::Screen::Get();
  const display::Display display =
      screen->GetDisplayNearestPoint(screen->GetCursorScreenPoint());
  AutoPipPlacement placement{.work_area = display.work_area(),
                             .frame_margin = FrameMargin(widget, child.get())};
  // The page's request rather than a size cached from a bigger window.
  if (const auto& options = child->GetPictureInPictureOptions();
      options && options->width > 0 && options->height > 0) {
    placement.requested_inner =
        PictureInPictureWindowManager::AdjustRequestedSizeIfNecessary(
            gfx::Size(base::saturated_cast<int>(options->width),
                      base::saturated_cast<int>(options->height)),
            display);
  }
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(placement);
  if (!bounds.IsEmpty()) {
    widget->SetBounds(bounds);
  }

  // The pop-out already joins every Space (visible_on_all_workspaces); this
  // lets it join a full-screen app's Space too, as macOS's own PiP does.
  // MoveToActiveFullscreenSpace() then orders it front on the active Space
  // with orderFrontRegardless, which neither activates Rio nor takes the key
  // window from the app the user switched to. On the active Space its
  // compositor turns visible and the call draws
  // (NativeWidgetMacNSWindowHost::UpdateCompositorVisibility). Set first,
  // since the move restores the collection behavior it finds.
  widget->SetCanAppearInExistingFullscreenSpaces(true);
  widget->MoveToActiveFullscreenSpace();
}

class PopOutPlacer : public PictureInPictureWindowManager::Observer {
 public:
  void OnEnterPictureInPicture() override {
    auto* manager = PictureInPictureWindowManager::GetInstance();
    content::WebContents* opener = manager->GetWebContents();
    // Document pop-outs (Meet's) only: a video pop-out has no child contents.
    content::WebContents* child = manager->GetChildWebContents();
    if (!opener || !child || !opener->GetUserData(kLeftItsSpaceKey)) {
      return;
    }
    // Chromium notifies before it builds the pop-out's window (both the
    // standalone and the Browser-backed path), then builds and shows it in
    // the same task.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&BringToUserSpace, opener->GetWeakPtr(),
                                  child->GetWeakPtr()));
  }
};

}  // namespace

AutoPipWindowFacts AutoPipFactsForWindow(gfx::NativeWindow native_window) {
  AutoPipWindowFacts facts;
  NSWindow* window = native_window.GetNativeNSWindow();
  if (!window) {
    // A tab with no window (mid-drag, closing) is not on the user's Space.
    facts.on_active_space = false;
    return facts;
  }
  facts.on_active_space = window.onActiveSpace;
  facts.full_screen = (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
  facts.joins_full_screen_spaces =
      (window.collectionBehavior &
       NSWindowCollectionBehaviorFullScreenAuxiliary) != 0;
  return facts;
}

void InstallAutoPipSpaceFilter() {
  // EnsureCluServiceFactoriesBuilt() runs again for every TestingProfile, and
  // the manager's observer list takes an observer only once.
  static bool installed = false;
  if (installed) {
    return;
  }
  installed = true;
  // The patch budget is spent (apply.sh --stats: 62 of 62 files), so Rio
  // reaches the helper through its factory seam rather than a patch to
  // auto_picture_in_picture_tab_helper.cc. On macOS the platform helper is
  // this same WebContents helper (picture_in_picture/BUILD.gn,
  // use_web_contents_occlusion_helper), and it passes every state through.
  OcclusionHelper::SetFactoryForTesting(  // IN-TEST
      base::BindRepeating(&CreateMarkingHelper));
  static base::NoDestructor<PopOutPlacer> placer;
  PictureInPictureWindowManager::GetInstance()->AddObserver(placer.get());
  // For the life of the process. It comes as a reconfiguration begins,
  // before the windows' occlusion changes, and only for a real display change
  // (mirroring, a display added or removed, a new mode): not for the menu bar
  // or the Dock, which NSApplicationDidChangeScreenParametersNotification also
  // reports and which a switch to another app's full screen can move.
  CGDisplayRegisterReconfigurationCallback(&OnDisplayReconfiguration, nullptr);
}

void SimulateDisplayReconfigurationForTesting() {
  OnDisplayReconfiguration(kCGNullDirectDisplay,
                           kCGDisplayBeginConfigurationFlag, nullptr);
}

}  // namespace clu
