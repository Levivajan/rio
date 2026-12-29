// Copyright 2026 The Rio Authors. All rights reserved.

// CluWindowState's spaces: which space the window shows, the switch within its profile, the swipe, the sibling group
// a cross-profile switch uses, the private window, and the confirm and editor surfaces of the top overlay.

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/agent/clu_agent_controller.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_space_menu.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_sidebar_peek.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/widget/widget.h"

namespace clu {

namespace {

// A swipe with no message for this long is dropped (the frame reloaded or crashed mid-drag; swipe.ts).
constexpr base::TimeDelta kSwipeStale = base::Milliseconds(1500);
// The longest a swipe keeps the page area covered without a word from the frame: a drag, its settle and a
// cross-profile swap (CluWindowFade::kPaintCap is 5 s) all end well inside it.
constexpr base::TimeDelta kSwipeCoverCap = base::Seconds(8);
// The toast that names the space when the sidebar is hidden.
constexpr base::TimeDelta kSpaceToast = base::Seconds(1);
constexpr char kSpaceEditorSurface[] = "space-editor";
constexpr char kConfirmSurface[] = "confirm";
constexpr char kThemePickerSurface[] = "theme-picker";
// The theme editor's top when nothing anchors it: its inner group sits at y 133 of an 800 pt window.
constexpr int kThemePickerTop = 133;
// A switch the user asks for shows the incoming page (its WebContents made visible) in one task and swaps the
// page view (TabStripModel::ActivateTab hides the old one and lays the window out) a frame later, so the two halves
// never hold the same frame. The strip lands about 240 ms in, long after both.
constexpr base::TimeDelta kSpacePageGap = base::Milliseconds(20);

void PostToSelf(base::WeakPtr<CluWindowState> self,
                base::OnceCallback<void(CluWindowState*)> task,
                base::TimeDelta delay = base::TimeDelta()) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> self,
             base::OnceCallback<void(CluWindowState*)> task) {
            if (self) {
              std::move(task).Run(self.get());
            }
          },
          std::move(self), std::move(task)),
      delay);
}

}  // namespace

bool CluWindowState::is_private() {
  return profile()->IsOffTheRecord();
}

bool CluWindowState::is_blank() const {
  return shell_->is_blank();
}

bool CluWindowState::has_own_tabs() {
  return is_private() || is_blank();
}

bool CluWindowState::rows_ready() {
  return model_ready_ || private_ready_;
}

void CluWindowState::SetGroup(const std::string& group_id) {
  if (!group_id.empty()) {
    group_id_ = group_id;
  }
}

void CluWindowState::SetInitialSpace(const std::string& space_id) {
  initial_space_ = space_id;
}

void CluWindowState::SettleSpace() {
  CluModelService* m = model();
  if (!m || switch_pending_) {
    return;
  }
  std::vector<std::string> candidates;
  if (initial_space_) {
    candidates.push_back(*initial_space_);
  }
  if (launch_space_) {
    candidates.push_back(*launch_space_);
  }
  candidates.push_back(space_id_);
  if (CluSpacesService* spaces = CluSpacesService::Get()) {
    candidates.push_back(spaces->list().last_space());
  }
  for (const std::string& candidate : candidates) {
    if (m->FindSpace(candidate)) {
      space_id_ = candidate;
      return;
    }
  }
  if (!m->spaces().empty()) {
    space_id_ = m->default_space_id();
    return;
  }
  // This profile has no space left (they moved to other profiles or were deleted). A hidden sibling just goes; a
  // window on screen moves to the first space whose profile forced sign-in has not locked, in its profile's window,
  // and goes. With no such space it just goes too.
  CluSpacesService* spaces = CluSpacesService::Get();
  std::string first;
  if (spaces) {
    for (const SpaceEntry& space : spaces->list().spaces()) {
      if (!spaces->IsProfileLocked(space.profile_id)) {
        first = space.id;
        break;
      }
    }
  }
  if (hidden_by_switch_ || (spaces && first.empty())) {
    PostToSelf(GetWeakPtr(), base::BindOnce([](CluWindowState* self) {
                 self->browser()->GetWindow()->Close();
               }));
    return;
  }
  if (!first.empty()) {
    PostToSelf(GetWeakPtr(),
               base::BindOnce(
                   [](std::string first, CluWindowState* self) {
                     space_actions::SwitchWindowToSpace(self, first,
                                                        /*close_source=*/true);
                   },
                   first));
  }
}

void CluWindowState::ActivateSpaceTarget() {
  if (!model()) {
    return;
  }
  const std::optional<std::string> target = SpaceTarget();
  if (!target || !ActivateRow(*target)) {
    ShowEmpty();
    return;
  }
  // A window hidden by a cross-profile switch wakes its page as it shows again (CluWindowFade::Start()).
  if (!hidden_by_switch_) {
    WakeSpacePage();
  }
}

void CluWindowState::WakeSpacePage() {
  tabs::TabInterface* active = ActiveTab();
  if (!active || !CluTabId::Has(active->GetContents())) {
    return;
  }
  const SplitRow* split = multitask_->ShownSplit();
  auto asleep = [this](std::string_view id) {
    tabs::TabInterface* tab = FindTab(id);
    auto* unit = tab ? resource_coordinator::TabLifecycleUnitExternal::
                           FromWebContents(tab->GetContents())
                     : nullptr;
    return unit && unit->GetTabState() ==
                       ::mojom::LifecycleUnitState::DISCARDED;
  };
  for (const std::string& id :
       PagesToWake(CluTabId::Get(active->GetContents()),
                   split ? split->tab_ids : std::vector<std::string>(), asleep)) {
    // As Chromium's own wake on activation (TabLifecycleUnit::Load()); the load's start marks the tab live again.
    content::NavigationController& controller =
        FindTab(id)->GetContents()->GetController();
    controller.SetNeedsReload();
    controller.LoadIfNecessary();
  }
}

std::optional<std::string> CluWindowState::SpaceTarget() {
  CluModelService* m = model();
  if (!m) {
    return std::nullopt;
  }
  const CluTabTree& tree = m->tree();
  std::vector<std::string> pinned_tabs;
  for (const std::string& id : tree.Pinned(space_id_)) {
    for (const std::string& tab : tree.TabsUnder(id)) {
      pinned_tabs.push_back(tab);
    }
  }
  return PickSpaceTarget(
      tree.SpaceState(space_id_).active_tab_id, tree.Today(space_id_),
      pinned_tabs, [&](std::string_view id) {
        return m->IsInSpace(id, space_id_) &&
               !m->pending_clear().contains(std::string(id)) &&
               !m->WindowShowing(id, this);
      });
}

bool CluWindowState::ShowSpace(const std::string& space_id,
                               bool page_after_frame) {
  CluModelService* m = model();
  if (!m || !m->FindSpace(space_id)) {
    return false;
  }
  // The row shown before the switch: a favorite counts as in every space, so only a row picked after the switch keeps
  // the page in ShowSpacePage().
  const std::string before = ActiveRowId();
  const bool changed = EnterSpace(space_id);
  if (changed && page_after_frame) {
    // The frame WebUI slides its strip from the activeSpaceId patch, so it goes out first. Swapping the page
    // view (TabStripModel::ActivateTab hides one WebContents, shows the other and lays the window out) ran 25 to 54 ms
    // before the patch with heavy pages: the window drew nothing for up to 50 ms and the strip started 85 ms in,
    // after the page had already changed. Now the strip starts on the frame's compositor and the page swaps under it.
    MarkDirty();
    Flush();
    PostToSelf(GetWeakPtr(),
               base::BindOnce(
                   [](std::string space_id, std::string before,
                      CluWindowState* self) {
                     self->PrepareSpacePage(space_id, before);
                   },
                   space_id, before));
    ++pending_space_pages_;
    PostToSelf(GetWeakPtr(),
               base::BindOnce(
                   [](std::string space_id, std::string before,
                      CluWindowState* self) {
                     self->ShowSpacePage(space_id, before);
                   },
                   space_id, before),
               kSpacePageGap);
    return true;
  }
  if (changed || !ActiveTab()) {
    ActivateSpaceTarget();
  }
  UpdatePageShown();
  MarkDirty();
  Flush();
  return true;
}

bool CluWindowState::SpacePageMoves(const std::string& before) {
  // A row opened or picked in the new space since the switch already shows. The row from before the switch never
  // counts, even a favorite, which is in every space: the new space shows its own target, as ShowSpace() does.
  CluModelService* m = model();
  const std::string active = ActiveRowId();
  return m && (active.empty() || active == before ||
               !m->IsInSpace(active, space_id_));
}

void CluWindowState::PrepareSpacePage(const std::string& space_id,
                                      const std::string& before) {
  // A later switch took over (a quick second press): its own task shows its page.
  if (!model() || space_id_ != space_id || !SpacePageMoves(before)) {
    return;
  }
  // Only a page already in this window's tab strip: one still to load or in another window swaps in ShowSpacePage().
  const std::optional<std::string> target = SpaceTarget();
  tabs::TabInterface* tab = target ? FindTab(*target) : nullptr;
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents || tab == ActiveTab() ||
      contents->GetVisibility() == content::Visibility::VISIBLE) {
    return;
  }
  HidePreShownPage();
  contents->WasShown();
  pre_shown_ = contents->GetWeakPtr();
}

void CluWindowState::HidePreShownPage() {
  content::WebContents* shown = pre_shown_.get();
  pre_shown_.reset();
  tabs::TabInterface* active = ActiveTab();
  if (!shown || (active && active->GetContents() == shown)) {
    return;
  }
  // A pane of the split on screen (the active tab's partner, or a third or fourth pane) stays drawn: Chromium shows a
  // page again only on a view or occlusion change, so hiding it here would freeze it.
  const SplitRow* split = multitask_->ShownSplit();
  if (split && CluTabId::Has(shown) &&
      std::ranges::contains(split->tab_ids, CluTabId::Get(shown))) {
    return;
  }
  // Nor a page whose view sits in a window, wherever it went meanwhile (another window took the row with
  // TakePageFrom(), or a pane). Hidden on screen, a page freezes on its last frame with its timers throttled and
  // requestAnimationFrame stopped, so a single page app that waits for them stays on its loading screen.
  if (views::Widget::GetWidgetForNativeView(shown->GetNativeView())) {
    return;
  }
  shown->WasHidden();
}

void CluWindowState::ShowSpacePage(const std::string& space_id,
                                   const std::string& before) {
  pending_space_pages_ = std::max(0, pending_space_pages_ - 1);
  CluModelService* m = model();
  // A later switch took over (a quick second press, or a switch that swapped the page at once): its own task shows
  // its page.
  const bool current = m && space_id_ == space_id;
  if (current && SpacePageMoves(before)) {
    ActivateSpaceTarget();
  }
  // The page shown ahead that did not become the window's page (a row picked meanwhile, a switch that moved on) goes
  // back to hidden, once no later switch's page half is still to run.
  if (current || pending_space_pages_ == 0) {
    HidePreShownPage();
  }
  if (!current) {
    return;
  }
  UpdatePageShown();
  MarkDirty();
  Flush();
}

bool CluWindowState::EnterSpace(const std::string& space_id) {
  const bool changed = space_id != space_id_;
  space_id_ = space_id;
  if (changed) {
    // A window hidden by a switch takes the space before it shows; its frame lands there without a slide.
    space_jump_ = hidden_by_switch_;
  }
  initial_space_.reset();
  launch_space_.reset();
  if (CluSpacesService* spaces = CluSpacesService::Get()) {
    spaces->SetLastSpace(space_id);
  }
  space_actions::SaveWindowSpaces();
  CluModelService* m = model();
  const SpaceRow* space = m ? m->FindSpace(space_id) : nullptr;
  // The floating sidebar shows the space it switched to, unless it shows the Library or is about to go.
  const bool peek_shows_space = sidebar_peek_ && sidebar_peek_->is_open() &&
                                !archive_panel_ &&
                                !sidebar_peek_->controller().retracting();
  if (changed && space && !DockedSidebarShown() && !peek_shows_space) {
    ShowToast(space->icon_kind == "emoji"
                  ? base::StrCat({space->icon_value, "  ", space->name})
                  : space->name,
              std::nullopt, kSpaceToast);
  }
  return changed;
}

void CluWindowState::Swipe(SwipePhase phase,
                           double dx,
                           bool momentum,
                           const std::optional<std::string>& target) {
  CluSpacesService* spaces = CluSpacesService::Get();
  // The strip rests: the page shows again. Before the private check, so a cover never outlives its swipe.
  if (phase == SwipePhase::kSettled) {
    EndSwipeCover();
    return;
  }
  // Private windows have no switcher and no swipe.
  if (is_private() || !model() || !spaces) {
    return;
  }
  if (phase == SwipePhase::kBegin && !DockedSidebarShown()) {
    // The floating sidebar swipes over the page: only its own panel follows the fingers. With no cover "fade",
    // "settled" and the hold of the next page do nothing, and "end" switches as a click on a space does.
    LoadNeighbourModels();
    return;
  }
  if (phase == SwipePhase::kBegin) {
    // The cover runs from the drag's first frame until the strip rests; the frame WebUI's card shows the blended
    // space color under the page. The page does not vanish here; "fade" takes it out with the
    // fingers, so a spring back brings the same page back and a switch reads as one change.
    swipe_cover_timer_.Start(FROM_HERE, kSwipeCoverCap,
                             base::BindOnce(&CluWindowState::EndSwipeCover,
                                            base::Unretained(this)));
    swipe_cover_ = true;
    // A page still fading in from the last swipe is in: this drag fades it from there.
    if (page_reveal_timer_.IsRunning()) {
      ReleasePage();
    } else if (page_held_) {
      // A page still waiting for its first paint waits afresh once this cover ends. A paint during
      // the drag would use up the watch, and the cap left running kept the page out of sight until it fired.
      page_hold_cap_.Stop();
      held_paint_watch_.reset();
      held_contents_.reset();
    }
    LoadNeighbourModels();
    // The begin only covers the page. The drag's own frame draws the blend, so a swipe with no
    // neighbour publishes no swipe of fraction 0 for the theme to fall back to.
    return;
  }
  if (phase == SwipePhase::kFade) {
    // Per drag frame: no state, no publish. A page held for its first paint stays out of sight.
    if (swipe_cover_ && !page_held_) {
      shell_->SetPageOpacity(
          static_cast<float>(std::clamp(std::isfinite(dx) ? dx : 1.0, 0.0, 1.0)));
    }
    return;
  }
  if (phase == SwipePhase::kUpdate) {
    // Momentum never moves the drag.
    if (momentum) {
      return;
    }
    const int width = shell_->layout().sidebar_rect.width() > 0
                          ? shell_->layout().sidebar_rect.width()
                          : shell_->chrome_state().sidebar_width;
    swipe_ = ComputeSwipe(dx, width, spaces->list().Order(), space_id_);
    swipe_stale_timer_.Start(FROM_HERE, kSwipeStale,
                             base::BindOnce(&CluWindowState::ClearSwipe,
                                            base::Unretained(this)));
    MarkDirty();
    return;
  }
  const double fraction = swipe_ ? swipe_->fraction : 0;
  const double direction = dx != 0 ? dx : fraction;
  ClearSwipe();
  // The switch runs as the settle starts, not after it.
  const std::optional<SwitchTarget> next = SwipeEndTarget(target, direction);
  if (phase == SwipePhase::kEnd && next) {
    // The page it switches to stays out of sight under the strip and shows once the strip rests
    // and that page has painted, never as a white page.
    if (swipe_cover_) {
      HoldPage();
    }
    space_actions::SwitchWindow(this, *next);
  }
}

void CluWindowState::OnWheelPhase(bool phased, bool lifted) {
  // The current gesture's device: a mouse after a trackpad gesture goes back to the idle end at once.
  if (wheel_phased_ != phased) {
    wheel_phased_ = phased;
    MarkDirty();
    Flush();
  }
  if (lifted) {
    ++wheel_lifts_;
    // Once per gesture: the sidebar releases the swipe as soon as the fingers lift, not on the next batch.
    MarkDirty();
    Flush();
  }
}

void CluWindowState::OnWheelTouch() {
  ++wheel_touches_;
  // At once, ahead of the gesture's first wheel event where possible: the sidebar reads it to end a cooldown.
  MarkDirty();
  Flush();
}

void CluWindowState::EndSwipeCover() {
  swipe_cover_timer_.Stop();
  if (!swipe_cover_) {
    return;
  }
  swipe_cover_ = false;
  if (page_held_) {
    RevealPageWhenPainted();
    return;
  }
  // A spring back brought the page back with the strip; this only lands its last step.
  shell_->SetPageOpacity(1.f);
}

void CluWindowState::HoldPage() {
  page_reveal_timer_.Stop();
  page_hold_cap_.Stop();
  held_paint_watch_.reset();
  held_contents_.reset();
  // Out of sight but still drawn, so its renderer keeps full-rate frames for the paint the hold waits on.
  shell_->SetPageOpacity(CluShell::kHiddenPageOpacity);
  if (!page_held_) {
    page_held_ = true;
    MarkDirty();
  }
}

content::WebContents* CluWindowState::PageToPaint() {
  if (!shell_->page_shown()) {
    return nullptr;
  }
  tabs::TabInterface* tab = ActiveTab();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  return contents && !contents->IsCrashed() ? contents : nullptr;
}

bool CluWindowState::PageWaitsForPaint() {
  // Before the rows are read the space's page is still to come: the hold waits, and RevealPageWhenPainted() decides
  // once they are.
  if (!rows_ready()) {
    return true;
  }
  content::WebContents* page = PageToPaint();
  return page && !page->CompletedFirstVisuallyNonEmptyPaint();
}

void CluWindowState::RevealPageWhenPainted() {
  // Fading in already.
  if (!page_held_ || swipe_cover_ || page_reveal_timer_.IsRunning()) {
    return;
  }
  // Nothing will paint (an empty space's placeholder, a crashed page), so it shows now, not at the
  // cap, even while a wait for an earlier page runs.
  content::WebContents* contents = PageToPaint();
  if (!contents) {
    RevealPage();
    return;
  }
  // Already waiting for a paint (the cap runs).
  if (page_hold_cap_.IsRunning()) {
    return;
  }
  held_paint_watch_.reset();
  page_hold_cap_.Start(FROM_HERE, kPageHoldCap,
                       base::BindOnce(&CluWindowState::RevealPage,
                                      base::Unretained(this)));
  held_contents_ = contents->GetWeakPtr();
  // A page that is loading (a space not opened since launch) waits for its first non-empty paint; its white
  // background before that is what flashed after the swipe.
  if (!contents->CompletedFirstVisuallyNonEmptyPaint()) {
    held_paint_watch_ = std::make_unique<CluFirstPaintWatch>(
        contents, base::BindOnce(&CluWindowState::OnHeldPagePainted,
                                 GetWeakPtr()));
    return;
  }
  OnHeldPagePainted();
}

void CluWindowState::OnHeldPagePainted() {
  if (!page_held_ || swipe_cover_) {
    return;
  }
  content::WebContents* contents = held_contents_.get();
  if (!contents || contents != PageToPaint()) {
    // The page went or crashed, or another one took its place meanwhile: wait for that one, if any.
    page_hold_cap_.Stop();
    RevealPageWhenPainted();
    return;
  }
  // A page shown again after it was hidden may have dropped its frame: it waits until its renderer has submitted one.
  contents->GetPrimaryMainFrame()->InsertVisualStateCallback(base::BindOnce(
      [](base::WeakPtr<CluWindowState> self, bool /*painted*/) {
        if (self) {
          self->WhenHeldPagePresented();
        }
      },
      GetWeakPtr()));
}

void CluWindowState::WhenHeldPagePresented() {
  if (!page_held_ || swipe_cover_) {
    return;
  }
  ui::BaseWindow* window = browser_->GetWindow();
  views::Widget* widget =
      window ? views::Widget::GetWidgetForNativeWindow(window->GetNativeWindow())
             : nullptr;
  ui::Compositor* compositor = widget ? widget->GetCompositor() : nullptr;
  if (!compositor) {
    RevealPage();
    return;
  }
  // Then once the window has put that frame on screen (still out of sight): the fade starts from a drawn page.
  compositor->RequestSuccessfulPresentationTimeForNextFrame(base::BindOnce(
      [](base::WeakPtr<CluWindowState> self,
         const viz::FrameTimingDetails& /*details*/) {
        if (self) {
          self->RevealPage();
        }
      },
      GetWeakPtr()));
  compositor->ScheduleFullRedraw();
}

void CluWindowState::RevealPage() {
  page_hold_cap_.Stop();
  held_paint_watch_.reset();
  held_contents_.reset();
  if (!page_held_ || swipe_cover_ || page_reveal_timer_.IsRunning()) {
    return;
  }
  shell_->SetPageOpacity(1.f, kPageRevealFade);
  // The card keeps the window's color under the page until the page is fully in.
  page_reveal_timer_.Start(FROM_HERE, kPageRevealFade,
                           base::BindOnce(&CluWindowState::ReleasePage,
                                          base::Unretained(this)));
}

void CluWindowState::ReleasePage() {
  page_reveal_timer_.Stop();
  page_hold_cap_.Stop();
  held_paint_watch_.reset();
  held_contents_.reset();
  shell_->SetPageOpacity(1.f);
  if (page_held_) {
    page_held_ = false;
    MarkDirty();
  }
}

void CluWindowState::ClearSwipe() {
  swipe_stale_timer_.Stop();
  if (swipe_) {
    swipe_.reset();
    MarkDirty();
  }
}

void CluWindowState::SetHiddenBySwitch(bool hidden) {
  hidden_by_switch_ = hidden;
  ++switch_marks_;
  ++switch_turns_;
  MarkDirty();
  if (!hidden) {
    return;
  }
  switch_pending_ = false;
  ClearSwipe();
  // The cross-profile swipe handed off; this window shows its page again next time it shows.
  EndSwipeCover();
  ReleasePage();
  switcher_->Blur();
  Hover(std::nullopt, std::nullopt);
  // The space it showed may have moved on (deleted, or moved to the profile of the window that took over).
  PostToSelf(GetWeakPtr(), base::BindOnce([](CluWindowState* self) {
               self->ValidateSpace();
             }));
}

void CluWindowState::ValidateSpace() {
  CluModelService* m = model();
  if (!m || switch_pending_ || m->FindSpace(space_id_)) {
    return;
  }
  SettleSpace();
  if (m->FindSpace(space_id_)) {
    ActivateSpaceTarget();
    UpdatePageShown();
    MarkDirty();
  }
}

void CluWindowState::OnSpacesChanged() {
  MarkDirty();
  // A new profile's first window opens before its first space exists, so its always-allowed apps are read, and from then
  // on saved, once it has one (an Always allow there was never written).
  CluAgentController::Get().LoadAlways(browser_->GetProfile());
  // Posted: an action that changes spaces moves windows right after the change.
  PostToSelf(GetWeakPtr(), base::BindOnce([](CluWindowState* self) {
               self->ValidateSpace();
             }));
}

void CluWindowState::WhenFrameReady(base::OnceClosure callback) {
  if (frame_ready_for_testing()) {
    std::move(callback).Run();
    return;
  }
  on_frame_ready_.push_back(std::move(callback));
}

void CluWindowState::NotifyFrameReady() {
  if (!frame_ready_for_testing() || on_frame_ready_.empty()) {
    return;
  }
  // The snapshot with the space is out before anything shows the window.
  Flush();
  std::vector<base::OnceClosure> callbacks = std::move(on_frame_ready_);
  for (base::OnceClosure& callback : callbacks) {
    std::move(callback).Run();
  }
}

void CluWindowState::PrepareEmpty() {
  if (!ActiveTab()) {
    ShowEmpty();
  }
}

void CluWindowState::LeaveRow(const std::string& row_id) {
  if (ActiveRowId() == row_id) {
    LinkActivate(NextRowAfter(row_id));
  }
}

void CluWindowState::SetFade(std::unique_ptr<CluWindowFade> fade) {
  switch_marks_ += fade != nullptr;
  fade_ = std::move(fade);
}

bool CluWindowState::FadeRunning() const {
  return fade_ && !fade_->finished();
}

void CluWindowState::FinishFade() {
  if (FadeRunning()) {
    fade_->Finish();
  }
}

void CluWindowState::ClearFade(CluWindowFade* fade) {
  if (fade_.get() == fade) {
    fade_.reset();
  }
}

void CluWindowState::OnPrivateWindowReady() {
  if (!has_own_tabs() || browser_->IsDeleteScheduled()) {
    return;
  }
  private_ready_ = true;
  // A Blank Window's place in the session, for a crash too.
  if (is_blank()) {
    space_actions::SaveWindowSpaces();
  }
  // A Blank Window is made without a tab (space_actions::OpenBlankWindow()): it opens on the command bar too.
  if (is_blank() && !ActiveTab()) {
    ShowEmpty();
    OpenCommandBar(CommandBarMode::kNewTab);
    NotifyFrameReady();
    return;
  }
  // Clu has no new-tab page: a private window opens on the command bar.
  TabStripModel* strip = browser_->GetTabStripModel();
  // A window an extension made (chrome.windows.create) opens on the extension's tab instead.
  if (strip->count() == 1 && !CluExtensionTab::Is(strip->GetWebContentsAt(0)) &&
      IsNewTabPageContents(strip->GetWebContentsAt(0))) {
    CluPlaceholder::Mark(strip->GetWebContentsAt(0));
    OpenCommandBar(CommandBarMode::kNewTab);
  }
  UpdatePageShown();
  MarkDirty();
  NotifyFrameReady();
}

// Overlay prompts ------------------------------------------------------------------------------------------------------

void CluWindowState::OpenConfirm(base::DictValue props,
                                 base::OnceCallback<void(bool)> done) {
  OpenPrompt(kConfirmSurface, std::move(props));
  if (prompts_.empty()) {
    std::move(done).Run(false);
    return;
  }
  prompt_callbacks_[prompts_.back().instance_id] = base::BindOnce(
      [](base::OnceCallback<void(bool)> done, base::Value result) {
        std::move(done).Run(result.is_bool() && result.GetBool());
      },
      std::move(done));
}

bool CluWindowState::RespondOverlay(std::string_view instance_id,
                                    const base::Value& result) {
  const auto it = std::ranges::find_if(
      prompts_, [&](const OverlaySurfaceSnapshot& prompt) {
        return prompt.instance_id == instance_id;
      });
  if (it == prompts_.end()) {
    return false;
  }
  prompts_.erase(it);
  base::OnceCallback<void(base::Value)> callback;
  if (const auto found = prompt_callbacks_.find(instance_id);
      found != prompt_callbacks_.end()) {
    callback = std::move(found->second);
    prompt_callbacks_.erase(found);
  }
  MarkDirty();
  Flush();
  UpdateTopOverlay();
  FocusActivePage();
  if (callback) {
    std::move(callback).Run(result.Clone());
  }
  return true;
}

void CluWindowState::FailPrompts() {
  auto callbacks = std::move(prompt_callbacks_);
  prompt_callbacks_.clear();
  for (auto& [id, callback] : callbacks) {
    std::move(callback).Run(base::Value(false));
  }
}

void CluWindowState::OpenThemePicker(const std::string& space_id,
                                     const std::optional<gfx::Rect>& anchor,
                                     bool after_menu) {
  if (has_own_tabs()) {
    return;
  }
  // Without an anchor (the space menu, the View menu, the command bar): the default place, its inner group at
  // y 133 of the window.
  const gfx::Rect at = anchor.value_or(gfx::Rect(
      12, kThemePickerTop,
      std::max(0, shell_->chrome_state().sidebar_width - 24), 28));
  base::DictValue props =
      base::DictValue()
          .Set("spaceId", space_id)
          .Set("anchor", base::DictValue()
                             .Set("x", at.x())
                             .Set("y", at.y())
                             .Set("width", at.width())
                             .Set("height", at.height()));
  // From the space menu the editor waits for the menu's fade before it opens (picker.css).
  if (after_menu) {
    props.Set("afterMenu", true);
  }
  // Nothing dims while the editor is open: the sidebar shows the edit live. A click outside closes it.
  OpenPrompt(kThemePickerSurface, std::move(props), "light-dismiss");
  if (prompts_.empty()) {
    return;
  }
  // Every way the picker goes (Esc, a click outside, another prompt, the window closing) ends its preview.
  prompt_callbacks_[prompts_.back().instance_id] = base::BindOnce(
      [](std::string space_id, base::Value) {
        if (CluAppSettings* settings = CluAppSettings::Get()) {
          settings->RevertPreview(space_id);
        }
      },
      space_id);
}

void CluWindowState::OpenSpaceEditor(const std::optional<std::string>& space_id,
                                     const std::string& view) {
  if (has_own_tabs()) {
    return;
  }
  // Create a Space has no backing of its own: it draws over the docked sidebar's empty stretch, so the docked sidebar
  // comes back first (from Cmd+S or focus mode) and the Library gives that stretch back.
  if (!space_id && view != "profiles") {
    ShowDockedSidebar();
    SetArchivePanel(false);
  }
  OpenPrompt(kSpaceEditorSurface,
             base::DictValue()
                 .Set("spaceId", space_id ? base::Value(*space_id)
                                          : base::Value())
                 .Set("view", view == "profiles" ? "profiles" : "space"));
}

}  // namespace clu
