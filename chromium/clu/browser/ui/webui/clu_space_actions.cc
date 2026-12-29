// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_space_actions.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/session_common_utils.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/spaces/clu_spaces_prefs.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace clu {

namespace {

// A pinned index past the end of any list: the move lands at the end (the list clamps it).
constexpr int kEndOfList = 1 << 20;

CluWindowFade::TickObserver& TickObserverForTesting() {
  static base::NoDestructor<CluWindowFade::TickObserver> observer;
  return *observer;
}

CluWindowFade::PaintGate& PaintGateForTesting() {
  static base::NoDestructor<CluWindowFade::PaintGate> gate;
  return *gate;
}

views::Widget* WidgetOf(CluWindowState* window) {
  ui::BaseWindow* base = window ? window->browser()->GetWindow() : nullptr;
  return base ? views::Widget::GetWidgetForNativeWindow(base->GetNativeWindow())
              : nullptr;
}

// Runs `callback` with the model of `profile_id` once its rows are read; null when the profile cannot load.
void WithModel(const std::string& profile_id,
               base::OnceCallback<void(CluModelService*)> callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces) {
    std::move(callback).Run(nullptr);
    return;
  }
  spaces->LoadProfile(
      profile_id,
      base::BindOnce(
          [](base::OnceCallback<void(CluModelService*)> callback,
             Profile* profile) {
            CluModelService* model =
                profile ? CluModelService::Get(profile) : nullptr;
            if (!model) {
              std::move(callback).Run(nullptr);
              return;
            }
            // Unretained: the model owns the callback it runs. The spaces service's own WhenLoaded hook ran first
            // (it was added when the factory built the model), so the model already knows its spaces.
            model->WhenLoaded(base::BindOnce(std::move(callback),
                                             base::Unretained(model)));
          },
          std::move(callback)));
}

int TabCount(CluModelService* model, const std::string& space_id) {
  if (!model) {
    return 0;
  }
  int count = static_cast<int>(model->tree().Today(space_id).size());
  for (const std::string& id : model->tree().Pinned(space_id)) {
    count += static_cast<int>(model->tree().TabsUnder(id).size());
  }
  return count;
}

void RunDone(base::OnceCallback<void(bool)> done, bool value) {
  if (done) {
    std::move(done).Run(value);
  }
}

// The full-screen window `guest` joined left full screen (its bar's green button, or ⌃⌘F from the guest). The
// guest becomes a window of its own at the host's windowed bounds, and the host it covered hides, as after any switch.
// A host still in its full screen is closing: the guest already has its windowed bounds (ReleaseFullScreenGuestsOf())
// and the host is left alone.
void OnHostLeftFullScreen(base::WeakPtr<views::Widget> host,
                          base::WeakPtr<CluWindowState> guest) {
  if (!guest) {
    return;
  }
  LeaveFullScreenOf(WidgetOf(guest.get()));
  guest->shell().FollowFullScreenOf(nullptr);
  if (!host || host->IsClosed() || host->IsFullscreen()) {
    return;
  }
  for (CluWindowState* window : space_actions::AllWindows()) {
    if (window != guest.get() && WidgetOf(window) == host.get() &&
        window->hidden_by_switch()) {
      guest->browser()->GetWindow()->SetBounds(host->GetWindowBoundsInScreen());
      window->browser()->GetWindow()->Hide();
      return;
    }
  }
}

}  // namespace

// CluWindowFade --------------------------------------------------------------------------------------------------------

CluWindowFade::CluWindowFade(base::WeakPtr<CluWindowState> from,
                             base::WeakPtr<CluWindowState> to,
                             bool close_source)
    : from_(std::move(from)), to_(std::move(to)), close_source_(close_source) {}

CluWindowFade::~CluWindowFade() {
  // A fade cut short lets the source settle again and leaves the target fully shown, never half transparent.
  if (from_ && !finished_) {
    from_->set_switch_pending(false);
  }
  if (to_) {
    if (views::Widget* widget = WidgetOf(to_.get())) {
      widget->SetOpacity(1.f);
    }
  }
}

// static
void CluWindowFade::SetTickObserverForTesting(TickObserver observer) {
  TickObserverForTesting() = std::move(observer);
}

// static
void CluWindowFade::SetPaintGateForTesting(PaintGate gate) {
  PaintGateForTesting() = std::move(gate);
}

void CluWindowFade::Start() {
  if (!to_) {
    return;
  }
  ui::BaseWindow* target = to_->browser()->GetWindow();
  if (from_) {
    ui::BaseWindow* source = from_->browser()->GetWindow();
    const gfx::Rect bounds = source->GetBounds();
    if (!source->IsFullscreen() && !target->IsFullscreen() &&
        !bounds.IsEmpty() && target->GetBounds() != bounds) {
      target->SetBounds(bounds);
    }
  }
  views::Widget* guest = WidgetOf(to_.get());
  if (guest) {
    guest->SetOpacity(0.f);
  }
  // From a window in full screen (or one showing in another's full screen), the target shows in that same
  // full-screen space, over the window that owns it, never on the desktop or in a full-screen space of its own. A
  // closing source that owns the space takes it along, so its target stays a window of its own; a closing guest's
  // target joins the host like any other.
  views::Widget* source = from_ ? WidgetOf(from_.get()) : nullptr;
  views::Widget* host = FullScreenHostOf(source);
  if (close_source_ && host == source) {
    host = nullptr;
  }
  if (host && guest && host != guest) {
    joined_full_screen_ = JoinFullScreenOf(
        host, guest,
        base::BindOnce(
            [](base::WeakPtr<views::Widget> host,
               base::WeakPtr<CluWindowState> guest) {
              // After AppKit's exit notification returns, never inside it.
              base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE,
                  base::BindOnce(&OnHostLeftFullScreen, host, guest));
            },
            host->GetWeakPtr(), to_));
    if (joined_full_screen_) {
      to_->shell().FollowFullScreenOf(host);
    }
  } else if (host && host == guest && source != host) {
    // Back to the host: it takes focus while the guest still sits over it, until the fade hides the guest.
    ReleaseFullScreenFocus(source);
  }
  // The window on screen keeps its colored window buttons until it hides: showing the target makes it key while it
  // is still invisible. Not in a full-screen space: its bar is out of sight there, and a host held active under a
  // joined guest kept its close button disabled after the lock went, so that button stopped closing the guest.
  if (source && source != guest && !FullScreenHostOf(source)) {
    source_active_ = source->LockPaintAsActive();
  }
  to_->SetHiddenBySwitch(false);
  // The space's page that Memory Saver discarded while this window was hidden loads now, before
  // the window is key; it shows once it painted, as below.
  to_->WakeSpacePage();
  // A page that never painted (a space not opened since launch) waits under the window's color
  // and fades in once it paints, instead of showing white. An empty space or a crashed page has
  // nothing to wait for.
  if (to_->PageWaitsForPaint()) {
    to_->HoldPage();
  }
  target->Show();
  paint_cap_.Start(FROM_HERE, kPaintCap,
                   base::BindOnce(&CluWindowFade::Finish,
                                  weak_ptr_factory_.GetWeakPtr()));
  to_->WhenFrameReady(base::BindOnce(&CluWindowFade::OnFrameReady,
                                     weak_ptr_factory_.GetWeakPtr()));
}

void CluWindowFade::OnFrameReady() {
  if (!to_ || finished_) {
    return;
  }
  // The window's rows are read and its space's page is in the strip: a held page waits for that page's paint.
  to_->RevealPageWhenPainted();
  // WhenFrameReady() has sent the frame the snapshot with the space. The rise waits until the frame's renderer has
  // put a frame on screen after that (the window shows, at opacity 0, so it composites), never on a fixed delay.
  content::WebContents* frame = to_->shell().frame_contents();
  if (!frame) {
    OnFramePainted();
    return;
  }
  frame->GetPrimaryMainFrame()->InsertVisualStateCallback(base::BindOnce(
      [](base::WeakPtr<CluWindowFade> fade, bool /*painted*/) {
        // A renderer that went away answers false; the rise goes on, and Finish() shows the window either way.
        if (fade) {
          fade->OnFramePainted();
        }
      },
      weak_ptr_factory_.GetWeakPtr()));
}

void CluWindowFade::OnFramePainted() {
  if (!to_ || finished_) {
    return;
  }
  if (PaintGateForTesting()) {
    PaintGateForTesting().Run(base::BindOnce(&CluWindowFade::Rise,
                                             weak_ptr_factory_.GetWeakPtr()));
    return;
  }
  Rise();
}

void CluWindowFade::Rise() {
  if (!to_ || finished_) {
    return;
  }
  // The visual-state callback fires once the frame's renderer has submitted its frame to viz, not once the window
  // has drawn it: the target still at opacity 0 waits for its own compositor to put a frame on screen first.
  WhenPresented(&CluWindowFade::Show);
}

void CluWindowFade::Show() {
  if (!to_ || finished_) {
    return;
  }
  // The target shows at once, already drawn with its space. A fade would show both windows' frames
  // for its length: two favorites strips side by side, the names over each other. The source stays under it until the
  // target has drawn a frame at full opacity, so no step shows the target's older content with nothing beneath.
  if (views::Widget* widget = WidgetOf(to_.get())) {
    widget->SetOpacity(1.f);
  }
  if (TickObserverForTesting()) {
    TickObserverForTesting().Run(
        1.f, from_ && from_->browser()->GetWindow()->IsVisible(),
        to_->frame_ready_for_testing(), presentations_);
  }
  WhenPresented(&CluWindowFade::Finish);
}

void CluWindowFade::WhenPresented(void (CluWindowFade::*next)()) {
  views::Widget* widget = WidgetOf(to_.get());
  ui::Compositor* compositor = widget ? widget->GetCompositor() : nullptr;
  if (!compositor) {
    (this->*next)();
    return;
  }
  // kPaintCap still runs: a window that never presents (it went off screen) shows and swaps at the cap.
  compositor->RequestSuccessfulPresentationTimeForNextFrame(base::BindOnce(
      [](base::WeakPtr<CluWindowFade> fade, void (CluWindowFade::*next)(),
         const viz::FrameTimingDetails& /*details*/) {
        if (fade && !fade->finished_) {
          ++fade->presentations_;
          (fade.get()->*next)();
        }
      },
      weak_ptr_factory_.GetWeakPtr(), next));
  compositor->ScheduleFullRedraw();
}

void CluWindowFade::Finish() {
  if (finished_) {
    return;
  }
  finished_ = true;
  paint_cap_.Stop();
  if (to_) {
    if (views::Widget* widget = WidgetOf(to_.get())) {
      widget->SetOpacity(1.f);
    }
  }
  if (from_ && from_.get() != to_.get()) {
    if (from_->FadeRunning()) {
      // The source became the target of a newer fade meanwhile: it stays on screen, and that fade owns it.
      from_->set_switch_pending(false);
    } else if (close_source_) {
      LeaveFullScreenOf(WidgetOf(from_.get()));
      from_->browser()->GetWindow()->Close();
    } else {
      from_->SetHiddenBySwitch(true);
      views::Widget* source = WidgetOf(from_.get());
      // The window that owns the full-screen space stays under the target that joined it; hiding it would end
      // the space and take macOS elsewhere. A window that only showed in that space hides and lets go of it.
      if (!joined_full_screen_ || FullScreenHostOf(source) != source) {
        from_->browser()->GetWindow()->Hide();
        LeaveFullScreenOf(source);
        from_->shell().FollowFullScreenOf(nullptr);
      }
    }
  }
  // The source is off screen (or under the target that joined its full screen): it looks like any other window again.
  source_active_.reset();
  // A paint cap that ended the fade before the target's frame was ready still lets its held page show.
  if (to_) {
    to_->RevealPageWhenPainted();
  }
  if (TickObserverForTesting() && to_) {
    TickObserverForTesting().Run(1.f, false, to_->frame_ready_for_testing(),
                                 presentations_);
  }
  // The target owns this fade: it lets go from a posted task, after this call returns, unless a newer fade took its
  // place meanwhile.
  if (to_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<CluWindowState> to,
                          base::WeakPtr<CluWindowFade> fade) {
                         if (to && fade) {
                           to->ClearFade(fade.get());
                         }
                       },
                       to_, weak_ptr_factory_.GetWeakPtr()));
  }
}

namespace space_actions {

namespace {

// SwitchWindowToSpace(); `page_after_frame` for the switches the user asks for (CluWindowState::ShowSpace()).
void SwitchTo(CluWindowState* window,
              const std::string& space_id,
              bool close_source,
              base::OnceCallback<void(bool)> done,
              bool page_after_frame);

}  // namespace

std::vector<CluWindowState*> AllWindows() {
  std::vector<CluWindowState*> windows;
  for (BrowserWindowInterface* browser : GetAllBrowserWindowInterfaces()) {
    if (CluWindowState* state =
            CluWindowState::Get(browser->GetUnownedUserDataHost())) {
      windows.push_back(state);
    }
  }
  return windows;
}

namespace {

// `window`'s place among its profile's windows, oldest first. Session restore brings a profile's
// windows back in the order they were opened, so the restored window has the place the quitting one had.
bool RestoredBySession(CluWindowState* window) {
  // Mini windows (popups omitted from session restore) never come back, so they hold no place.
  return window->browser()->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         !window->shell().is_mini() && !window->browser()->IsDeleteScheduled();
}

// At quit, a window session restore will bring back: Chromium drops restored tabs with no navigation it tracks
// (ShouldTrackURLForRestore()) and windows left with no tab. A window's placeholder new-tab page counts like any tab,
// since the session saves its committed entry. A page's initial entry never counts. The session never saves it
// (SessionServiceBase::BuildCommandsForTab()), and a placeholder that never loaded has only that.
bool RestoredAfterQuit(CluWindowState* window) {
  if (!RestoredBySession(window)) {
    return false;
  }
  TabStripModel* strip = window->browser()->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    content::NavigationController& controller =
        strip->GetWebContentsAt(i)->GetController();
    for (int j = 0; j < controller.GetEntryCount(); ++j) {
      content::NavigationEntry* entry = controller.GetEntryAtIndex(j);
      if (!entry->IsInitialEntry() &&
          ShouldTrackURLForRestore(entry->GetVirtualURL())) {
        return true;
      }
    }
  }
  return false;
}

// A window whose tabs have no entry the session keeps shows Rio's empty state, a placeholder that never loaded
// (CluWindowState::EnsurePlaceholder(), as in a window a cross-profile switch made for an empty space). Chromium drops
// a window with no navigation, so the quit writes this placeholder a new-tab entry (PrepareSessionForQuit()), and the
// window comes back with its placeholder, as a window whose opening new-tab page is its placeholder does.
content::WebContents* UnsavedPlaceholderOf(CluWindowState* window) {
  if (!RestoredBySession(window) || RestoredAfterQuit(window)) {
    return nullptr;
  }
  TabStripModel* strip = window->browser()->GetTabStripModel();
  if (CluPlaceholder::Is(strip->GetActiveWebContents())) {
    return strip->GetActiveWebContents();
  }
  for (int i = 0; i < strip->count(); ++i) {
    if (CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
      return strip->GetWebContentsAt(i);
    }
  }
  return nullptr;
}

// `restored`: the windows the quitting session brings back; without it, the ones the launch's session restore has
// brought back so far, each with its tabs.
int SessionOrdinal(CluWindowState* window,
                   const std::set<CluWindowState*>* restored = nullptr) {
  int ordinal = 0;
  for (CluWindowState* other : AllWindows()) {
    if (other != window && other->profile() == window->profile() &&
        (restored ? restored->contains(other) : RestoredBySession(other)) &&
        other->browser()->GetSessionID().id() <
            window->browser()->GetSessionID().id()) {
      ++ordinal;
    }
  }
  return ordinal;
}

// The space of each window at the place it comes back at. `restored`: SessionOrdinal(). Null while a window has none yet
// (its rows still load): the list Local State has is the better one until then.
std::optional<std::vector<WindowSpace>> WindowSpacesNow(
    const std::set<CluWindowState*>* restored = nullptr) {
  std::vector<WindowSpace> windows;
  for (CluWindowState* window : AllWindows()) {
    if (window->profile()->IsOffTheRecord() || !RestoredBySession(window) ||
        (restored && !restored->contains(window))) {
      continue;
    }
    // A Blank Window has no space and never gets one.
    if (window->space_id().empty() && !window->is_blank()) {
      return std::nullopt;
    }
    windows.push_back(
        {.window = {.profile = window->profile()->GetBaseName().AsUTF8Unsafe(),
                    .ordinal = SessionOrdinal(window, restored)},
         .space_id = window->is_blank() ? std::string(kBlankWindowSpace)
                                        : window->space_id()});
  }
  return windows;
}

constexpr char kFullScreenProfileKey[] = "profile";
constexpr char kFullScreenWindowKey[] = "window";
constexpr char kJoinedHostProfileKey[] = "host_profile";
constexpr char kJoinedHostWindowKey[] = "host_window";

}  // namespace

void SaveWindowSpaces() {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state || IsClosingAllWindows()) {
    return;
  }
  const std::optional<std::vector<WindowSpace>> windows = WindowSpacesNow();
  // With no window left the last ones stay: Chromium's session keeps its last window too.
  if (windows && !windows->empty()) {
    local_state->SetList(kCluWindowSpacesPref, WindowSpacesValue(*windows));
  }
}

void PrepareSessionForQuit(bool closing) {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state) {
    return;
  }
  if (!closing) {
    local_state->ClearPref(kCluRestoreFullScreenPref);
    local_state->ClearPref(kCluRestoreHiddenPref);
    local_state->ClearPref(kCluRestoreJoinedPref);
    return;
  }
  std::vector<std::string> last_active;
  for (const base::Value& entry :
       local_state->GetList(prefs::kProfilesLastActive)) {
    if (entry.is_string()) {
      last_active.push_back(entry.GetString());
    }
  }
  // What the quit writes into a profile's session comes after one reset of it from the live windows. A reset drops
  // every command written before it, and once one is pending none other runs before the session's next save
  // (SessionServiceBase::ScheduleCommand()), so every write after it stays.
  std::set<SessionService*> reset;
  auto session_of = [&reset](CluWindowState* window) {
    SessionService* service =
        SessionServiceFactory::GetForProfileIfExisting(window->profile());
    if (service && reset.insert(service).second) {
      // The reason only names a histogram, and none of Chromium's fits a quit; the reset is the same for each.
      service->ResetFromCurrentBrowsers(SessionService::ResetReason::kServiceStartup);
    }
    return service;
  };
  std::set<CluWindowState*> restored;
  for (CluWindowState* window : AllWindows()) {
    if (window->profile()->IsOffTheRecord()) {
      continue;
    }
    // A window showing in another's full screen (JoinFullScreenOf()) carries that display's frame, and
    // the session saves it as the guest's own bounds. Its session takes the host's windowed bounds now, while the
    // session services still run (BrowserCloseManager::CloseBrowsers() shuts them down before it closes any window,
    // and closes the guest, the most recently active, before its host).
    views::Widget* widget = WidgetOf(window);
    views::Widget* host = FullScreenHostOf(widget);
    if (host && host != widget) {
      const gfx::Rect windowed = host->GetRestoredBounds();
      if (SessionService* service =
              windowed.IsEmpty() ? nullptr : session_of(window)) {
        service->SetWindowBounds(window->browser()->GetSessionID(), windowed,
                                 ui::mojom::WindowShowState::kNormal);
      }
    }
    if (RestoredAfterQuit(window)) {
      restored.insert(window);
    } else if (content::WebContents* placeholder =
                   UnsavedPlaceholderOf(window)) {
      const SessionID tab_id =
          sessions::SessionTabHelper::IdForTab(placeholder);
      if (SessionService* service =
              tab_id.is_valid() ? session_of(window) : nullptr) {
        const std::unique_ptr<content::NavigationEntry> entry =
            content::NavigationController::CreateNavigationEntry(
                GURL(chrome::kChromeUINewTabURL), content::Referrer(),
                std::nullopt, std::nullopt, ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                /*is_renderer_initiated=*/false, std::string(),
                window->profile(), nullptr);
        // Without its page state. A fresh entry's page state holds item and document sequence numbers
        // of -1; restore keeps them, Blink commits the page with document_sequence_number -1, and the browser kills
        // that renderer as a bad message (RenderFrameHostImpl, RFH_INVALID_DOCUMENT_SEQUENCE_NUMBER), so the tab
        // read "New Tab - Crashed". With none saved, restore builds the page state from the URL and Blink numbers it.
        service->UpdateTabNavigation(
            window->browser()->GetSessionID(), tab_id,
            sessions::ContentSerializedNavigationBuilder::FromNavigationEntry(
                0, entry.get(),
                sessions::ContentSerializedNavigationBuilder::
                    EXCLUDE_PAGE_STATE));
        restored.insert(window);
      }
    }
  }
  if (const auto spaces = WindowSpacesNow(&restored);
      spaces && !spaces->empty()) {
    local_state->SetList(kCluWindowSpacesPref, WindowSpacesValue(*spaces));
  }
  std::vector<QuitWindow> windows;
  for (CluWindowState* window : AllWindows()) {
    if (window->profile()->IsOffTheRecord() || !RestoredBySession(window)) {
      continue;
    }
    views::Widget* widget = WidgetOf(window);
    views::Widget* host = FullScreenHostOf(widget);
    windows.push_back(
        {.profile = window->profile()->GetBaseName().AsUTF8Unsafe(),
         .group_id = window->group_id(),
         .hidden = window->hidden_by_switch(),
         .full_screen = host != nullptr,
         .joined = host && host != widget,
         // A window session restore drops holds no restore place, so a full screen there restores none.
         .ordinal = restored.contains(window)
                        ? SessionOrdinal(window, &restored)
                        : -1});
  }
  const QuitSession session = PlanQuitSession(last_active, windows);
  base::ListValue profiles;
  for (const std::string& profile : session.profiles) {
    profiles.Append(profile);
  }
  local_state->SetList(prefs::kProfilesLastActive, std::move(profiles));
  auto to_list = [](const std::vector<SessionWindow>& entries) {
    base::ListValue list;
    for (const SessionWindow& entry : entries) {
      list.Append(base::DictValue()
                      .Set(kFullScreenProfileKey, entry.profile)
                      .Set(kFullScreenWindowKey, entry.ordinal));
    }
    return list;
  };
  local_state->SetList(kCluRestoreFullScreenPref,
                       to_list(session.full_screen_windows));
  local_state->SetList(kCluRestoreHiddenPref, to_list(session.hidden_windows));
  base::ListValue joined;
  for (const JoinedWindow& entry : session.joined_windows) {
    joined.Append(base::DictValue()
                      .Set(kFullScreenProfileKey, entry.guest.profile)
                      .Set(kFullScreenWindowKey, entry.guest.ordinal)
                      .Set(kJoinedHostProfileKey, entry.host.profile)
                      .Set(kJoinedHostWindowKey, entry.host.ordinal));
  }
  local_state->SetList(kCluRestoreJoinedPref, std::move(joined));
}

namespace {

// What the last quit left for the launch (PrepareSessionForQuit()), taken out of Local State by the process's
// first window.
struct LaunchWindows {
  std::vector<FullScreenWindow> full_screen;
  std::vector<SessionWindow> hidden;
  std::vector<JoinedWindow> joined;
  // The space each window showed.
  std::vector<WindowSpace> spaces;
  base::CallbackListSubscription restored;
  // The guests waiting for their host's full screen (RejoinOnceFor()). Plain
  // pairs the launch's own events settle (SettleRejoins()), so no later full-screen change of a host reaches them.
  struct RejoinWait {
    base::WeakPtr<CluWindowState> host;
    base::WeakPtr<CluWindowState> guest;
    // Each window's switch_marks() when the wait began, so a switch the user made and undid
    // before the next settle still drops the pair.
    int host_marks = 0;
    int guest_marks = 0;
  };
  std::vector<RejoinWait> rejoins;
  // The windows waiting to enter full screen, in the order their spaces loaded, and the turn
  // of the one entering now. macOS runs one full-screen transition at a time, so each starts once the previous one's
  // full-screen change came (EnterNextFullScreen()).
  std::deque<base::WeakPtr<CluWindowState>> to_full_screen;
  base::CallbackListSubscription entering;
  int turn = 0;
  bool turn_running = false;
  // The window whose turn runs, and the windows whose launch enter transition completed in
  // full screen (EndFullScreenTurn()). Only these take a guest back.
  base::WeakPtr<CluWindowState> turn_window;
  // Each keeps its FullscreenController subscription, and goes at the first change that leaves
  // full screen, so a full screen the user makes later never counts as the launch's.
  struct Entered {
    base::WeakPtr<CluWindowState> window;
    base::CallbackListSubscription changed;
  };
  std::vector<Entered> entered;
  // The profiles whose launch restore has ended, and the windows those restores made
  // (NoteLaunchWindow()). Only these rejoin: a window a later restore makes is never one of a pair.
  std::set<std::string> restored_profiles;
  std::vector<base::WeakPtr<CluWindowState>> restore_windows;
};

std::optional<LaunchWindows>& LaunchWindowsSlot() {
  static base::NoDestructor<std::optional<LaunchWindows>> windows;
  return *windows;
}

// [{profile, window}]; junk entries are skipped. With `bare_names`, a bare profile name (what older builds wrote for
// full screen) names that profile's first window.
std::vector<SessionWindow> ReadSessionWindows(const base::ListValue& list,
                                              bool bare_names) {
  std::vector<SessionWindow> windows;
  for (const base::Value& entry : list) {
    if (entry.is_string() && bare_names) {
      windows.push_back({.profile = entry.GetString()});
    } else if (entry.is_dict()) {
      const std::string* profile =
          entry.GetDict().FindString(kFullScreenProfileKey);
      const std::optional<int> ordinal =
          entry.GetDict().FindInt(kFullScreenWindowKey);
      if (profile && !profile->empty() && ordinal && *ordinal >= 0) {
        windows.push_back({.profile = *profile, .ordinal = *ordinal});
      }
    }
  }
  return windows;
}

// [{profile, window, host_profile, host_window}]; junk entries are skipped.
std::vector<JoinedWindow> ReadJoinedWindows(const base::ListValue& list) {
  std::vector<JoinedWindow> windows;
  for (const base::Value& entry : list) {
    if (!entry.is_dict()) {
      continue;
    }
    const base::DictValue& dict = entry.GetDict();
    const std::string* guest = dict.FindString(kFullScreenProfileKey);
    const std::optional<int> guest_ordinal = dict.FindInt(kFullScreenWindowKey);
    const std::string* host = dict.FindString(kJoinedHostProfileKey);
    const std::optional<int> host_ordinal = dict.FindInt(kJoinedHostWindowKey);
    if (guest && !guest->empty() && guest_ordinal && *guest_ordinal >= 0 &&
        host && !host->empty() && host_ordinal && *host_ordinal >= 0 &&
        *guest != *host) {
      windows.push_back(
          {.guest = {.profile = *guest, .ordinal = *guest_ordinal},
           .host = {.profile = *host, .ordinal = *host_ordinal}});
    }
  }
  return windows;
}

// The launch's session-restore window at `place` (its profile and launch_ordinal()), else null.
CluWindowState* LaunchWindowAt(const LaunchWindows& launch,
                               const SessionWindow& place) {
  for (const base::WeakPtr<CluWindowState>& window : launch.restore_windows) {
    if (window && window->launch_ordinal() == place.ordinal &&
        window->profile()->GetBaseName().AsUTF8Unsafe() == place.profile &&
        !window->browser()->IsDeleteScheduled()) {
      return window.get();
    }
  }
  return nullptr;
}

// `profile`'s launch restore has ended: its hidden entries go, and so does each pair that can no longer rejoin
// (JoinedLaunchEntryEnds()).
void EndLaunchRestoreOf(const std::string& profile) {
  std::optional<LaunchWindows>& launch = LaunchWindowsSlot();
  if (!launch) {
    return;
  }
  std::erase_if(launch->hidden, [&profile](const SessionWindow& entry) {
    return entry.profile == profile;
  });
  launch->restored_profiles.insert(profile);
  std::erase_if(launch->joined, [&launch](const JoinedWindow& pair) {
    return JoinedLaunchEntryEnds(pair, launch->restored_profiles,
                                 LaunchWindowAt(*launch, pair.guest) != nullptr,
                                 LaunchWindowAt(*launch, pair.host) != nullptr);
  });
}

// Read once and cleared at once, so the lists never outlive the launch after the quit, and lists a later quit of this
// process writes (one the downloads alert's Don't Quit stopped) are never read by it.
LaunchWindows& TakeLaunchWindows(PrefService* local_state) {
  std::optional<LaunchWindows>& launch = LaunchWindowsSlot();
  if (!launch) {
    launch.emplace();
    launch->full_screen = ReadSessionWindows(
        local_state->GetList(kCluRestoreFullScreenPref), /*bare_names=*/true);
    launch->hidden = ReadSessionWindows(
        local_state->GetList(kCluRestoreHiddenPref), /*bare_names=*/false);
    launch->joined =
        ReadJoinedWindows(local_state->GetList(kCluRestoreJoinedPref));
    launch->spaces =
        ReadWindowSpaces(local_state->GetList(kCluWindowSpacesPref));
    local_state->ClearPref(kCluRestoreFullScreenPref);
    local_state->ClearPref(kCluRestoreHiddenPref);
    local_state->ClearPref(kCluRestoreJoinedPref);
    // A profile's hidden entries (and its joined ones) belong to its first
    // session restore in this process.
    // Once that restore has built its windows (ProcessSessionWindowsAndNotify() notifies after ProcessSessionWindows(),
    // for the synchronous and the asynchronous restore alike), they go, so a later restore of the profile (the crash
    // bubble's Restore, a Dock click with no window open) closes nothing.
    launch->restored = SessionRestore::RegisterOnSessionRestoredCallback(
        base::BindRepeating([](Profile* profile, int) {
          if (profile && !profile->IsOffTheRecord()) {
            EndLaunchRestoreOf(profile->GetBaseName().AsUTF8Unsafe());
          }
        }));
    // A profile whose restore ended before this first window (it brought back no window) has had its restore too.
    if (ProfileManager* profiles =
            g_browser_process ? g_browser_process->profile_manager()
                              : nullptr) {
      for (Profile* profile : profiles->GetLoadedProfiles()) {
        if (profile->restored_last_session() &&
            !SessionRestore::IsRestoring(profile)) {
          EndLaunchRestoreOf(profile->GetBaseName().AsUTF8Unsafe());
        }
      }
    }
  }
  return *launch;
}

// `guest` goes back into `host`'s full screen, as the cross-profile switch left it before the quit
// (CluWindowFade::Start() and Finish()): it joins the host's space over the whole screen, and the host stays under it,
// hidden by the switch, each window on its own space. Only once NextRejoinStep() says so, so
// the host's enter transition has completed and the guest takes its final full-screen bounds.
void Rejoin(CluWindowState* host, CluWindowState* guest) {
  views::Widget* host_widget = WidgetOf(host);
  views::Widget* guest_widget = WidgetOf(guest);
  guest->SetGroup(host->group_id());
  if (!JoinFullScreenOf(
          host_widget, guest_widget,
          base::BindOnce(
              [](base::WeakPtr<views::Widget> host,
                 base::WeakPtr<CluWindowState> guest) {
                base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                    FROM_HERE,
                    base::BindOnce(&OnHostLeftFullScreen, host, guest));
              },
              host_widget->GetWeakPtr(), guest->GetWeakPtr()))) {
    return;
  }
  guest->shell().FollowFullScreenOf(host_widget);
  guest->SetHiddenBySwitch(false);
  host->SetHiddenBySwitch(true);
  guest->browser()->GetWindow()->Show();
  guest->browser()->GetWindow()->Activate();
}

// Any range of weak windows (the queue is a deque).
template <typename Range>
bool Contains(const Range& windows, const CluWindowState* window) {
  return std::ranges::any_of(
      windows, [window](const base::WeakPtr<CluWindowState>& entry) {
        return entry.get() == window;
      });
}

// Whether the user moved `window` during the launch's wait: a switch away from it (or its fade) runs or ran, it is
// minimized, or a switch started, hid, showed or faded into it since the wait began (`marks`), the
// profile load and the fade of a switch from it included.
bool MovedByUser(CluWindowState* window, int marks) {
  return window->hidden_by_switch() || window->switch_pending() ||
         window->FadeRunning() || window->switch_marks() != marks ||
         window->browser()->GetWindow()->IsMinimized();
}

RejoinState RejoinStateOf(const LaunchWindows& launch,
                          const LaunchWindows::RejoinWait& wait) {
  CluWindowState* host = wait.host.get();
  CluWindowState* guest = wait.guest.get();
  views::Widget* host_widget =
      host && !host->browser()->IsDeleteScheduled() ? WidgetOf(host) : nullptr;
  views::Widget* guest_widget = guest && !guest->browser()->IsDeleteScheduled()
                                    ? WidgetOf(guest)
                                    : nullptr;
  if (!host_widget || !guest_widget) {
    return {.closed = true};
  }
  const FullScreenWindow host_place = {
      .profile = host->profile()->GetBaseName().AsUTF8Unsafe(),
      .ordinal = host->launch_ordinal().value_or(-1)};
  return {.host_entering =
              std::ranges::find(launch.full_screen, host_place) !=
                  launch.full_screen.end() ||
              Contains(launch.to_full_screen, host) ||
              (launch.turn_running && launch.turn_window.get() == host),
          .host_entered =
              std::ranges::any_of(launch.entered,
                                  [host](const LaunchWindows::Entered& entry) {
                                    return entry.window.get() == host;
                                  }) &&
              FullScreenHostOf(host_widget) == host_widget,
          .guest_full_screen = FullScreenHostOf(guest_widget) != nullptr,
          .moved = MovedByUser(host, wait.host_marks) ||
                   MovedByUser(guest, wait.guest_marks)};
}

// Each waiting pair joins, keeps waiting or goes for good (NextRejoinStep()). Runs at the
// launch's events only: a wait begins, a full-screen turn ends or starts, a profile's full-screen entries go. One at a
// time, so a host that just took a guest is hidden by that switch when the next pair is looked at.
void SettleRejoins() {
  std::optional<LaunchWindows>& launch = LaunchWindowsSlot();
  if (!launch) {
    return;
  }
  std::vector<LaunchWindows::RejoinWait> waits = std::move(launch->rejoins);
  launch->rejoins.clear();
  for (LaunchWindows::RejoinWait& wait : waits) {
    const RejoinState state = RejoinStateOf(*launch, wait);
    DVLOG(1) << "Q1 rejoin: closed " << state.closed << " entering " << state.host_entering << " entered "
             << state.host_entered << " guest_full_screen " << state.guest_full_screen << " moved " << state.moved
             << (wait.host ? base::StrCat({" host hidden ", wait.host->hidden_by_switch() ? "1" : "0", " pending ",
                                           wait.host->switch_pending() ? "1" : "0", " fade ",
                                           wait.host->FadeRunning() ? "1" : "0", " marks ",
                                           base::NumberToString(wait.host->switch_marks()), "/",
                                           base::NumberToString(wait.host_marks)})
                           : std::string())
             << (wait.guest ? base::StrCat({" guest hidden ", wait.guest->hidden_by_switch() ? "1" : "0", " pending ",
                                            wait.guest->switch_pending() ? "1" : "0", " fade ",
                                            wait.guest->FadeRunning() ? "1" : "0", " marks ",
                                            base::NumberToString(wait.guest->switch_marks()), "/",
                                            base::NumberToString(wait.guest_marks)})
                            : std::string());
    switch (NextRejoinStep(state)) {
      case RejoinStep::kWait:
        launch->rejoins.push_back(std::move(wait));
        break;
      case RejoinStep::kJoin:
        Rejoin(wait.host.get(), wait.guest.get());
        break;
      case RejoinStep::kDrop:
        break;
    }
  }
}

// `window`, a window the launch's session restore brought back at `self`, is one of a joined pair the quit
// wrote. Once the other window of the pair is back too, the guest rejoins the host; the window that comes second
// starts it. A window a later restore made at the same place is not the launch's (LaunchWindowAt()).
void RejoinOnceFor(CluWindowState* window,
                   const SessionWindow& self,
                   LaunchWindows& launch) {
  if (LaunchWindowAt(launch, self) != window) {
    return;
  }
  for (auto it = launch.joined.begin(); it != launch.joined.end(); ++it) {
    const bool is_guest = it->guest == self;
    if (!is_guest && it->host != self) {
      continue;
    }
    CluWindowState* other =
        LaunchWindowAt(launch, is_guest ? it->host : it->guest);
    if (!other || other == window) {
      return;
    }
    launch.joined.erase(it);
    CluWindowState* host = is_guest ? other : window;
    CluWindowState* guest = is_guest ? window : other;
    launch.rejoins.push_back({.host = host->GetWeakPtr(),
                              .guest = guest->GetWeakPtr(),
                              .host_marks = host->switch_marks(),
                              .guest_marks = guest->switch_marks()});
    SettleRejoins();
    return;
  }
}

void EnterNextFullScreen();
void LeftEnteredFullScreen(base::WeakPtr<CluWindowState> window);

// True when `window` is in its own macOS full screen and its transition is done (InSettledFullScreen()). Its frame is
// never compared with the display's: on a display with a camera notch macOS keeps a full-screen window below the notch.
bool FullScreenSettled(CluWindowState* window) {
  return InSettledFullScreen(WidgetOf(window));
}

// `window` is in its own launch full screen: guests may join it (RejoinStateOf()) until it leaves it.
void MarkEntered(LaunchWindows& launch, CluWindowState* window) {
  ExclusiveAccessManager* access =
      ExclusiveAccessManager::From(window->browser());
  FullscreenController* controller =
      access ? access->fullscreen_controller() : nullptr;
  LaunchWindows::Entered entered{.window = window->GetWeakPtr()};
  if (controller) {
    entered.changed =
        controller->RegisterOnFullscreenStateChanged(base::BindRepeating(
            [](base::WeakPtr<CluWindowState> window) {
              base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE, base::BindOnce(&LeftEnteredFullScreen, window));
            },
            window->GetWeakPtr()));
  }
  launch.entered.push_back(std::move(entered));
}

// A host the launch put in full screen left it (the green button, Ctrl+Cmd+F), so a full screen
// it enters again is the user's and no guest joins it.
void LeftEnteredFullScreen(base::WeakPtr<CluWindowState> window) {
  std::optional<LaunchWindows>& launch = LaunchWindowsSlot();
  DVLOG(1) << "Q1 entered host changed: full screen "
           << (window && window->browser()->GetWindow()->IsFullscreen());
  if (!launch || (window && window->browser()->GetWindow()->IsFullscreen())) {
    return;
  }
  std::erase_if(launch->entered, [&window](const LaunchWindows::Entered& entry) {
    return !entry.window || entry.window.get() == window.get();
  });
  SettleRejoins();
}

// The turn ends at the entering window's full-screen change, entered or failed, or after kFullScreenTurnLimit, in case
// the window closed mid-transition and reports none. Only the change marks the transition
// complete; a turn that hits the limit enters nothing for the rejoins.
constexpr base::TimeDelta kFullScreenTurnLimit = base::Seconds(5);

// Unique for the process, so a turn's late end never ends a turn of a later LaunchWindows (tests reset it).
int NextFullScreenTurn() {
  static int turn = 0;
  return ++turn;
}

void EndFullScreenTurn(int turn, bool transition_completed) {
  std::optional<LaunchWindows>& launch = LaunchWindowsSlot();
  if (!launch || !launch->turn_running || launch->turn != turn) {
    return;
  }
  launch->turn_running = false;
  launch->entering = {};
  CluWindowState* window = launch->turn_window.get();
  DVLOG(1) << "Q1 turn end: completed " << transition_completed << " window " << !!window << " full screen "
           << (window && window->browser()->GetWindow()->IsFullscreen());
  if (window && window->browser()->GetWindow()->IsFullscreen() &&
      (transition_completed || FullScreenSettled(window))) {
    MarkEntered(*launch, window);
  }
  launch->turn_window = nullptr;
  EnterNextFullScreen();
}

// The next waiting window enters full screen once no other window's transition runs. Ends are
// posted, so a guest waiting for this host (SettleRejoins()) joins it before the next window starts.
void EnterNextFullScreen() {
  std::optional<LaunchWindows>& launch = LaunchWindowsSlot();
  SettleRejoins();
  while (launch && !launch->turn_running && !launch->to_full_screen.empty()) {
    base::WeakPtr<CluWindowState> window = launch->to_full_screen.front();
    launch->to_full_screen.pop_front();
    if (!window || window->browser()->IsDeleteScheduled()) {
      continue;
    }
    // Session restore can bring the window back in full screen already. Once its transition is done
    // (FullScreenSettled()) it counts as entered; while it still runs, its turn waits for the FullscreenController
    // change without toggling, so a guest joins the final frame, not the one on the way. Its
    // guest joins it now and the next window starts in a later task, one transition at a time.
    const bool already = window->browser()->GetWindow()->IsFullscreen();
    if (already && FullScreenSettled(window.get())) {
      DVLOG(1) << "Q1 already in full screen at its turn";
      MarkEntered(*launch, window.get());
      SettleRejoins();
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&EnterNextFullScreen));
      return;
    }
    ExclusiveAccessManager* access =
        ExclusiveAccessManager::From(window->browser());
    FullscreenController* controller =
        access ? access->fullscreen_controller() : nullptr;
    if (controller) {
      const int turn = NextFullScreenTurn();
      launch->turn = turn;
      launch->turn_running = true;
      launch->turn_window = window;
      launch->entering =
          controller->RegisterOnFullscreenStateChanged(base::BindRepeating(
              [](int turn) {
                base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                    FROM_HERE, base::BindOnce(&EndFullScreenTurn, turn,
                                              /*transition_completed=*/true));
              },
              turn));
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&EndFullScreenTurn, turn,
                         /*transition_completed=*/false),
          kFullScreenTurnLimit);
    }
    if (!already) {
      chrome::ToggleFullscreenMode(window->browser());
    }
  }
  // A window skipped above, or toggled with no controller to report, enters nothing for the rejoins.
  SettleRejoins();
}

void RestoreFullScreenOnceFor(CluWindowState* window, bool session_restore) {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state || !window || window->profile()->IsOffTheRecord()) {
    return;
  }
  LaunchWindows& launch_windows = TakeLaunchWindows(local_state);
  std::vector<FullScreenWindow>& launch = launch_windows.full_screen;
  const std::string profile = window->profile()->GetBaseName().AsUTF8Unsafe();
  // Only the launch's session restore: a window of this profile opened any other way (Cmd+N, a link from another app)
  // ends the profile's entries, so a profile the launch did not restore never jumps into full screen later. Restore
  // review: only this profile's. Session restore's fallback window for a profile with nothing to restore is no
  // session-restore window, and its model can load before another profile's restored window asks.
  if (!session_restore) {
    std::erase_if(launch, [&profile](const FullScreenWindow& entry) {
      return entry.profile == profile;
    });
    std::erase_if(launch_windows.joined, [&profile](const JoinedWindow& entry) {
      return entry.guest.profile == profile || entry.host.profile == profile;
    });
    // A waiting guest whose host was to enter full screen at launch stops waiting.
    SettleRejoins();
    return;
  }
  // The place the window had when it was built (NoteLaunchWindow()): a hidden window of its profile that came back
  // before it may have closed since.
  const FullScreenWindow self = {
      .profile = profile,
      .ordinal = window->launch_ordinal().value_or(
          SessionOrdinal(window))};
  RejoinOnceFor(window, self, launch_windows);
  auto found = std::ranges::find(launch, self);
  if (found == launch.end()) {
    return;
  }
  launch.erase(found);
  // Every full-screen window of the profile comes back in full screen, one after another.
  // Started after the window shows: a window that is not on screen yet cannot open a full-screen space.
  launch_windows.to_full_screen.push_back(window->GetWeakPtr());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&EnterNextFullScreen));
}

}  // namespace

bool ComesBackBlank(CluWindowState* window) {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state || window->profile()->IsOffTheRecord() ||
      !window->browser()->CreatedBySessionRestore() ||
      !RestoredBySession(window)) {
    return false;
  }
  const LaunchWindows& launch = TakeLaunchWindows(local_state);
  const std::string profile = window->profile()->GetBaseName().AsUTF8Unsafe();
  // As the spaces are: only the profile's first restore in this process has the quit's places.
  return !launch.restored_profiles.contains(profile) &&
         SpaceOfWindow(launch.spaces, {.profile = profile,
                                       .ordinal = SessionOrdinal(window)}) ==
             kBlankWindowSpace;
}

void NoteLaunchWindow(CluWindowState* window) {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state || !window || window->profile()->IsOffTheRecord()) {
    return;
  }
  // The process's first window takes the lists, whatever made it, so a restore that ends later drops its entries.
  LaunchWindows& launch = TakeLaunchWindows(local_state);
  // Read here, while SessionRestoreImpl builds the window (CreateRestoredBrowser()), before ShowBrowser() calls
  // set_is_session_restore(false).
  if (!window->browser()->CreatedBySessionRestore() ||
      !RestoredBySession(window)) {
    return;
  }
  // Built in session order, so the windows of its profile already here are the ones before it.
  const int ordinal = SessionOrdinal(window);
  window->set_launch_ordinal(ordinal);
  const std::string profile = window->profile()->GetBaseName().AsUTF8Unsafe();
  if (!launch.restored_profiles.contains(profile)) {
    launch.restore_windows.push_back(window->GetWeakPtr());
    if (std::optional<std::string> space = SpaceOfWindow(
            launch.spaces, {.profile = profile, .ordinal = ordinal});
        space && !window->is_blank()) {
      window->set_launch_space(std::move(*space));
    }
  }
  // While its profile's session restore builds its windows, the asynchronous one too.
  // StartupBrowserCreator restores only the first profile synchronously; every later one goes through
  // SessionService::RestoreIfNecessary(). The entries go once the profile's first restore ends (TakeLaunchWindows()).
  if (!SessionRestore::IsRestoring(window->profile())) {
    return;
  }
  auto found = std::ranges::find(
      launch.hidden, SessionWindow{.profile = profile, .ordinal = ordinal});
  if (found == launch.hidden.end()) {
    return;
  }
  launch.hidden.erase(found);
  // A window a cross-profile switch had hidden. Its group's shown window comes back too
  // (PlanQuitSession()), and its rows stay in clu.db, so switching back to its space makes a window again, as before
  // the quit. Posted: session restore is still adding its tabs and showing it.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window) {
            if (!window || window->browser()->IsDeleteScheduled()) {
              return;
            }
            // Session restore puts the launch's pages (a link from another app, open -a
            // Rio <url>) in the window it activates, else the profile's last restored window (OpenStartupUrls()), and
            // either can be this one. A web page with no row id in its history is such a page: the window stays,
            // shown and focused, with it.
            TabStripModel* strip = window->browser()->GetTabStripModel();
            for (int i = 0; i < strip->count(); ++i) {
              content::WebContents* page = strip->GetWebContentsAt(i);
              if (!CluPlaceholder::Is(page) &&
                  IsWebUrl(page->GetVisibleURL()) &&
                  !CluTabId::FromHistory(page)) {
                return;
              }
            }
            // No Recently Closed entry, which would reopen the hidden space with every page loading
            // (ForgetClosedWindow()).
            window->set_forget_when_closed();
            window->browser()->GetWindow()->Close();
          },
          window->GetWeakPtr()));
}

void ForgetClosedWindow(Profile* profile, const SessionID& browser_id) {
  sessions::TabRestoreService* service =
      profile ? TabRestoreServiceFactory::GetForProfileIfExisting(profile)
              : nullptr;
  if (!service || !browser_id.is_valid()) {
    return;
  }
  // The window entry BrowserClosing() made: its tabs carry the closed window's id. Ids first, since a removal changes
  // the list.
  std::vector<SessionID> entries;
  for (const auto& entry : service->entries()) {
    if (entry->type != sessions::tab_restore::WINDOW) {
      continue;
    }
    const auto& closed =
        static_cast<const sessions::tab_restore::Window&>(*entry);
    if (std::ranges::any_of(closed.tabs, [&browser_id](const auto& tab) {
          return tab->browser_id == browser_id.id();
        })) {
      entries.push_back(entry->id);
    }
  }
  for (const SessionID& id : entries) {
    service->RemoveEntryById(id);
  }
}

void RestoreFullScreenOnce(CluWindowState* window) {
  if (window) {
    // Whether session restore made the window, as NoteLaunchWindow() recorded it while
    // the window was built (OnModelLoaded() runs after ShowBrowser() has called set_is_session_restore(false)).
    RestoreFullScreenOnceFor(window, window->launch_ordinal().has_value());
  }
}

void RestoreFullScreenOnceForTesting(CluWindowState* window,
                                     bool session_restore) {
  RestoreFullScreenOnceFor(window, session_restore);
}

void ResetLaunchFullScreenForTesting() {
  LaunchWindowsSlot().reset();
}

bool IsCrossProfile(CluWindowState* window, const DropTarget& target) {
  if (target.section == Section::kFavorite) {
    return false;
  }
  CluModelService* model = window->model();
  return model && !model->FindSpace(target.space_id);
}

void SwitchWindow(CluWindowState* window,
                  const SwitchTarget& target,
                  base::OnceCallback<void(bool)> done) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window || window->is_private() || !window->model() || !spaces) {
    RunDone(std::move(done), false);
    return;
  }
  const std::optional<std::string> space_id =
      ResolveSwitch(spaces->list().Order(), window->space_id(), target);
  if (!space_id) {
    RunDone(std::move(done), false);
    return;
  }
  SwitchTo(window, *space_id, /*close_source=*/false, std::move(done),
           /*page_after_frame=*/true);
}

void SwitchWindowToSpace(CluWindowState* window,
                         const std::string& space_id,
                         bool close_source,
                         base::OnceCallback<void(bool)> done) {
  SwitchTo(window, space_id, close_source, std::move(done),
           /*page_after_frame=*/false);
}

namespace {

void SwitchTo(CluWindowState* window,
              const std::string& space_id,
              bool close_source,
              base::OnceCallback<void(bool)> done,
              bool page_after_frame) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry = spaces ? spaces->list().FindSpace(space_id)
                                   : nullptr;
  if (!window || !entry || window->has_own_tabs()) {
    RunDone(std::move(done), false);
    return;
  }
  // A window on its way out (its profile switch is loading, or it is the source of a running fade) takes no other
  // switch: two fades would each hide their source, and no window would be left on screen.
  if (window->switch_pending()) {
    RunDone(std::move(done), false);
    return;
  }
  // The window's own profile: in place.
  if (CluModelService* model = window->model();
      model && model->FindSpace(space_id)) {
    RunDone(std::move(done), window->ShowSpace(space_id, page_after_frame));
    return;
  }
  // A window still fading in (key repeat, a quick second press) settles first, then switches from there.
  window->FinishFade();
  window->set_switch_pending(true);
  // A profile Chromium opens no window for (locked by forced sign-in) refuses the switch like a missing one.
  spaces->LoadProfileForWindow(
      entry->profile_id,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> from, std::string space_id,
             bool close_source, base::OnceCallback<void(bool)> done,
             Profile* profile) {
            if (!from) {
              RunDone(std::move(done), false);
              return;
            }
            // The source stays pending until the fade ends (CluWindowFade::Finish() hides it), so it never settles on
            // another space while it is still on screen under the fading target.
            if (!profile) {
              from->set_switch_pending(false);
              RunDone(std::move(done), false);
              return;
            }
            // The group's window of that profile, else a new one at the same bounds.
            CluWindowState* to = nullptr;
            for (CluWindowState* window : AllWindows()) {
              if (window != from.get() && window->profile() == profile &&
                  window->group_id() == from->group_id() &&
                  !window->browser()->IsDeleteScheduled()) {
                to = window;
                break;
              }
            }
            if (!to) {
              BrowserWindowCreateParams params(*profile,
                                               /*from_user_gesture=*/true);
              params.initial_bounds = from->browser()->GetWindow()->GetBounds();
              params.should_trigger_session_restore = false;
              BrowserWindowInterface* browser =
                  CreateBrowserWindow(std::move(params));
              to = browser ? CluWindowState::GetOrCreate(browser) : nullptr;
              if (!to) {
                from->set_switch_pending(false);
                RunDone(std::move(done), false);
                return;
              }
              to->SetGroup(from->group_id());
              to->PrepareEmpty();
            }
            to->SetInitialSpace(space_id);
            if (to->model()) {
              to->ShowSpace(space_id);
            }
            auto fade = std::make_unique<CluWindowFade>(
                from, to->GetWeakPtr(), close_source);
            CluWindowFade* raw = fade.get();
            to->SetFade(std::move(fade));
            raw->Start();
            RunDone(std::move(done), true);
          },
          window->GetWeakPtr(), space_id, close_source, std::move(done)));
}

}  // namespace

base::expected<std::string, SpacesError> CreateSpace(
    CluWindowState* window,
    const std::optional<std::string>& name,
    const std::optional<SpaceIconInput>& icon,
    const std::optional<std::string>& color,
    const std::optional<std::string>& profile_id) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces) {
    return base::unexpected(SpacesError::kNotFound);
  }
  base::expected<std::string, SpacesError> id =
      spaces->CreateSpace(name, icon, color, profile_id);
  if (id.has_value() && window) {
    // The new space goes right after the window's space.
    const int current = spaces->list().IndexOf(window->space_id());
    if (current >= 0) {
      std::ignore = spaces->ReorderSpace(id.value(), current + 1);
    }
    SwitchWindowToSpace(window, id.value(), /*close_source=*/false);
  }
  return id;
}

void DeleteSpace(
    const std::string& space_id,
    base::OnceCallback<void(base::expected<void, SpacesError>)> done,
    bool undo) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry = spaces ? spaces->list().FindSpace(space_id)
                                   : nullptr;
  if (!entry) {
    std::move(done).Run(base::unexpected(SpacesError::kNotFound));
    return;
  }
  if (spaces->list().spaces().size() <= 1) {
    std::move(done).Run(base::unexpected(SpacesError::kLastSpace));
    return;
  }
  WithModel(
      entry->profile_id,
      base::BindOnce(
          [](std::string space_id,
             base::OnceCallback<void(base::expected<void, SpacesError>)> done,
             bool undo, CluModelService* model) {
            CluSpacesService* spaces = CluSpacesService::Get();
            if (!spaces || !spaces->list().FindSpace(space_id)) {
              std::move(done).Run(base::unexpected(SpacesError::kNotFound));
              return;
            }
            if (!FallbackSpace(spaces->list().Order(), space_id)) {
              std::move(done).Run(base::unexpected(SpacesError::kLastSpace));
              return;
            }
            // A window leaves for a neighbour whose profile can open a window: never one forced sign-in locked
            //. With none, the delete is refused before any row goes.
            std::vector<std::string> order;
            for (const std::string& id : spaces->list().Order()) {
              const SpaceEntry* space = spaces->list().FindSpace(id);
              if (id == space_id ||
                  (space && !spaces->IsProfileLocked(space->profile_id))) {
                order.push_back(id);
              }
            }
            const std::optional<std::string> fallback =
                FallbackSpace(order, space_id);
            // Hidden siblings settle by themselves once the space is gone (ValidateSpace()).
            std::vector<CluWindowState*> leaving;
            for (CluWindowState* window : AllWindows()) {
              if (window->space_id() == space_id && !window->is_private() &&
                  !window->hidden_by_switch()) {
                leaving.push_back(window);
              }
            }
            if (!fallback && !leaving.empty()) {
              std::move(done).Run(
                  base::unexpected(SpacesError::kProfileLocked));
              return;
            }
            // Windows leave first, so the archive's fallback never picks a row of the space that goes.
            for (CluWindowState* window : leaving) {
              SwitchWindowToSpace(window, *fallback, /*close_source=*/false);
            }
            if (model) {
              model->DeleteSpaceRows(space_id, /*keep=*/undo);
            }
            base::expected<std::string, SpacesError> deleted =
                undo ? spaces->DeleteSpaceWithUndo(space_id)
                     : spaces->DeleteSpace(space_id);
            if (!deleted.has_value()) {
              // The space stays, so its tabs come back out of the archive.
              if (model && undo) {
                model->RestoreSpaceRows(space_id, base::DoNothing());
              }
              std::move(done).Run(base::unexpected(deleted.error()));
              return;
            }
            // No agent keeps an approval for a space that is gone.
            CluAgentSessions::Get().ForgetSpace(space_id);
            std::move(done).Run(base::ok());
          },
          space_id, std::move(done), undo));
}

void DeleteSpaceWithUndo(
    CluWindowState* window,
    const std::string& space_id,
    base::OnceCallback<void(base::expected<void, SpacesError>)> done) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry =
      spaces ? spaces->list().FindSpace(space_id) : nullptr;
  DeleteSpace(
      space_id,
      base::BindOnce(
          [](std::string group_id, std::string name,
             base::OnceCallback<void(base::expected<void, SpacesError>)> done,
             base::expected<void, SpacesError> result) {
            if (result.has_value()) {
              // The window that asked may have left for the group's window of another profile.
              for (CluWindowState* window : AllWindows()) {
                if (window->group_id() == group_id &&
                    !window->hidden_by_switch() &&
                    !window->browser()->IsDeleteScheduled()) {
                  window->LinkToast(base::StrCat({"Deleted ", name}),
                                    "archive.reopenClosed");
                  break;
                }
              }
            }
            std::move(done).Run(std::move(result));
          },
          window ? window->group_id() : std::string(),
          entry ? entry->name : std::string(), std::move(done)),
      /*undo=*/true);
}

void ConfirmDeleteSpace(CluWindowState* window, const std::string& space_id) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry = spaces ? spaces->list().FindSpace(space_id)
                                   : nullptr;
  if (!window || !entry || spaces->list().spaces().size() <= 1) {
    return;
  }
  WithModel(
      entry->profile_id,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window, std::string space_id,
             CluModelService* model) {
            CluSpacesService* spaces = CluSpacesService::Get();
            const SpaceEntry* entry =
                spaces ? spaces->list().FindSpace(space_id) : nullptr;
            if (!window || !entry) {
              return;
            }
            int pinned = 0;
            int today = 0;
            if (model) {
              today = static_cast<int>(model->tree().Today(space_id).size());
              pinned = TabCount(model, space_id) - today;
            }
            const DeleteSpaceText text =
                MakeDeleteSpaceText(entry->name, pinned, today);
            window->OpenConfirm(
                base::DictValue()
                    .Set("title", text.title)
                    .Set("body", text.body)
                    .Set("confirmLabel", "Delete")
                    .Set("cancelLabel", "Cancel")
                    .Set("destructive", true),
                base::BindOnce(
                    [](base::WeakPtr<CluWindowState> window,
                       std::string space_id, bool confirmed) {
                      if (!confirmed) {
                        return;
                      }
                      DeleteSpaceWithUndo(
                          window.get(), space_id,
                          base::BindOnce(
                              [](base::WeakPtr<CluWindowState> window,
                                 base::expected<void, SpacesError> result) {
                                if (!result.has_value() && window) {
                                  window->ShowToast(
                                      "The space could not be deleted",
                                      std::nullopt, base::Milliseconds(1500));
                                }
                              },
                              window));
                    },
                    window, space_id));
          },
          window->GetWeakPtr(), space_id));
}

void SetSpaceProfile(
    const std::string& space_id,
    const std::string& profile_id,
    bool confirmed,
    base::OnceCallback<void(base::expected<SetProfileResult, SpacesError>)>
        done) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry = spaces ? spaces->list().FindSpace(space_id)
                                   : nullptr;
  if (!entry || !spaces->list().FindProfile(profile_id)) {
    std::move(done).Run(base::unexpected(SpacesError::kNotFound));
    return;
  }
  if (entry->profile_id == profile_id) {
    std::move(done).Run(SetProfileResult());
    return;
  }
  // Refused before the tab-count confirmation too, so nobody confirms a move that cannot happen. The
  // check after the target model loads stays for a lock that comes meanwhile.
  if (spaces->IsProfileLocked(profile_id) &&
      std::ranges::any_of(AllWindows(), [&space_id](CluWindowState* window) {
        return window->space_id() == space_id && !window->is_private() &&
               !window->hidden_by_switch();
      })) {
    CluSpacesService::ShowLockedProfilePicker();
    std::move(done).Run(base::unexpected(SpacesError::kProfileLocked));
    return;
  }
  WithModel(
      entry->profile_id,
      base::BindOnce(
          [](std::string space_id, std::string profile_id, bool confirmed,
             base::OnceCallback<void(
                 base::expected<SetProfileResult, SpacesError>)> done,
             CluModelService* source) {
            const int tab_count = TabCount(source, space_id);
            if (tab_count > 0 && !confirmed) {
              std::move(done).Run(SetProfileResult{.needs_confirmation = true,
                                                   .tab_count = tab_count});
              return;
            }
            WithModel(
                profile_id,
                base::BindOnce(
                    [](std::string space_id, std::string profile_id,
                       base::WeakPtr<CluModelService> source,
                       base::OnceCallback<void(
                           base::expected<SetProfileResult, SpacesError>)>
                           done,
                       CluModelService* target) {
                      CluSpacesService* spaces = CluSpacesService::Get();
                      const SpaceEntry* entry =
                          spaces ? spaces->list().FindSpace(space_id)
                                 : nullptr;
                      if (!entry || !target) {
                        std::move(done).Run(
                            base::unexpected(SpacesError::kNotFound));
                        return;
                      }
                      // Windows that show the space follow it into the other profile.
                      std::vector<base::WeakPtr<CluWindowState>> showing;
                      for (CluWindowState* window : AllWindows()) {
                        if (window->space_id() == space_id &&
                            !window->is_private() &&
                            !window->hidden_by_switch()) {
                          window->set_switch_pending(true);
                          showing.push_back(window->GetWeakPtr());
                        }
                      }
                      // No window can follow it into a profile forced sign-in locked, so the space stays where
                      // it is before a row moves, and Chromium's Profile Picker opens.
                      if (!showing.empty() &&
                          spaces->IsProfileLocked(profile_id)) {
                        for (const auto& window : showing) {
                          window->set_switch_pending(false);
                        }
                        CluSpacesService::ShowLockedProfilePicker();
                        std::move(done).Run(
                            base::unexpected(SpacesError::kProfileLocked));
                        return;
                      }
                      CluModelService::MovedRows rows;
                      if (source) {
                        rows = source->TakeSpaceRows(space_id);
                      }
                      base::expected<void, SpacesError> moved =
                          spaces->SetSpaceProfile(space_id, profile_id);
                      if (!moved.has_value()) {
                        // The rows go back where they were, with their history.
                        if (source) {
                          source->ReturnSpaceRows(space_id, std::move(rows));
                        }
                        for (const auto& window : showing) {
                          if (window) {
                            window->set_switch_pending(false);
                          }
                        }
                        std::move(done).Run(base::unexpected(moved.error()));
                        return;
                      }
                      const int move_id = rows.move_id;
                      target->AddSpaceRows(space_id, std::move(rows));
                      CluModelService::SettleMove(source, move_id, *target);
                      for (const auto& window : showing) {
                        if (window) {
                          window->set_switch_pending(false);
                          SwitchWindowToSpace(window.get(), space_id,
                                              /*close_source=*/false);
                        }
                      }
                      std::move(done).Run(SetProfileResult());
                    },
                    space_id, profile_id,
                    source ? source->GetWeakPtr()
                           : base::WeakPtr<CluModelService>(),
                    std::move(done)));
          },
          space_id, profile_id, confirmed, std::move(done)));
}

namespace {

base::DictValue MoveToProfileConfirm(const std::string& profile_name) {
  return base::DictValue()
      .Set("title", base::StrCat({"Move to ", profile_name, "?"}))
      .Set("body",
           base::StrCat({"The page reloads in ", profile_name,
                         ", and its back and forward history is cleared. "
                         "You may need to sign in again."}))
      .Set("confirmLabel", "Move")
      .Set("cancelLabel", "Cancel");
}

// The window's pages. A Blank Window keeps a placeholder behind them, so its strip never empties and the window goes
// with its last page only when it is closed.
int PagesOf(CluWindowState* window) {
  TabStripModel* strip = window->browser()->GetTabStripModel();
  int pages = 0;
  for (int i = 0; i < strip->count(); ++i) {
    pages += !CluPlaceholder::Is(strip->GetWebContentsAt(i));
  }
  return pages;
}

}  // namespace

bool CanMoveActiveRowTo(CluWindowState* window, std::string_view space_id) {
  if (window->is_blank()) {
    return window->ActiveTab() && !window->ActiveRowId().empty() &&
           CluSpacesService::Get()->list().FindSpace(space_id);
  }
  if (window->is_private() || !window->model() ||
      !CluSpacesService::Get()->list().FindSpace(space_id)) {
    return false;
  }
  const std::string active = window->ActiveRowId();
  const TabNode* row =
      active.empty() ? nullptr : window->model()->tree().Get(active);
  return row && space_id !=
                    (row->space_id.empty() ? window->space_id() : row->space_id);
}

void MoveActiveRowTo(CluWindowState* window, const std::string& space_id) {
  if (!CanMoveActiveRowTo(window, space_id)) {
    return;
  }
  const std::string active = window->ActiveRowId();
  if (window->is_blank()) {
    MoveBlankTabs(window, {active}, space_id);
    return;
  }
  DropTarget target;
  if (window->model()->tree().Get(active)->section == Section::kToday) {
    target = DropTarget::Today(space_id, 0);
  } else {
    target = DropTarget::Pinned(space_id, std::string(), 0);
    target.index =
        IsCrossProfile(window, target)
            ? kEndOfList
            : static_cast<int>(window->model()->tree().Pinned(space_id).size());
  }
  MoveRows(window, {active}, std::move(target), /*confirmed=*/false,
           /*ask=*/true, base::DoNothing());
}

void MoveBlankTabs(CluWindowState* window,
                   std::vector<std::string> tab_ids,
                   const std::string& space_id) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* space =
      spaces && window ? spaces->list().FindSpace(space_id) : nullptr;
  const ProfileEntry* profile =
      space ? spaces->list().FindProfile(space->profile_id) : nullptr;
  if (!profile || !window->is_blank()) {
    return;
  }
  if (space->profile_id == spaces->ProfileIdOf(window->profile())) {
    // The live pages move, with their history.
    std::vector<std::unique_ptr<content::WebContents>> pages;
    TabStripModel* strip = window->browser()->GetTabStripModel();
    for (const std::string& id : tab_ids) {
      const std::optional<int> index = window->IndexOf(window->FindTab(id));
      if (index && !CluPlaceholder::Is(strip->GetWebContentsAt(*index))) {
        pages.push_back(strip->DetachWebContentsAtForInsertion(*index));
      }
    }
    if (!pages.empty()) {
      const base::WeakPtr<CluWindowState> blank = window->GetWeakPtr();
      mini_windows::AdoptAllIntoSpace(window->profile(), space_id,
                                      std::move(pages));
      if (blank && PagesOf(blank.get()) == 0) {
        blank->browser()->GetWindow()->Close();
      }
    }
    return;
  }
  if (spaces->IsProfileLocked(space->profile_id)) {
    CluSpacesService::ShowLockedProfilePicker();
    return;
  }
  // Another profile opens the addresses again, after a question.
  window->OpenConfirm(
      MoveToProfileConfirm(profile->name),
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window,
             std::vector<std::string> tab_ids, std::string space_id,
             bool confirmed) {
            if (!window || !confirmed) {
              return;
            }
            for (const std::string& id : tab_ids) {
              tabs::TabInterface* tab = window->FindTab(id);
              const GURL url =
                  tab ? tab->GetContents()->GetLastCommittedURL() : GURL();
              if (!url.SchemeIsHTTPOrHTTPS()) {
                continue;
              }
              // The tab here goes once its address is open there.
              mini_windows::OpenUrlInSpace(
                  space_id, url,
                  base::BindOnce(
                      [](base::WeakPtr<CluWindowState> window, std::string id,
                         bool opened) {
                        if (!window || !opened || !window->FindTab(id)) {
                          return;
                        }
                        if (PagesOf(window.get()) == 1) {
                          window->browser()->GetWindow()->Close();
                        } else {
                          window->CloseRowCommand(id);
                        }
                      },
                      window, id));
            }
          },
          window->GetWeakPtr(), std::move(tab_ids), space_id));
}

void MoveRows(
    CluWindowState* window,
    std::vector<std::string> ids,
    DropTarget target,
    bool confirmed,
    bool ask,
    base::OnceCallback<void(base::expected<MoveStatus, TreeError>)> done) {
  CluModelService* model = window ? window->model() : nullptr;
  if (!model || ids.empty()) {
    std::move(done).Run(base::unexpected(TreeError::kNotFound));
    return;
  }
  if (!IsCrossProfile(window, target)) {
    base::expected<void, TreeError> moved =
        window->MoveRows(ids, target, /*toast=*/ask);
    if (!moved.has_value()) {
      std::move(done).Run(base::unexpected(moved.error()));
      return;
    }
    std::move(done).Run(MoveStatus::kMoved);
    return;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry = spaces ? spaces->list().FindSpace(target.space_id)
                                   : nullptr;
  const ProfileEntry* profile =
      entry ? spaces->list().FindProfile(entry->profile_id) : nullptr;
  if (!entry || !profile) {
    std::move(done).Run(base::unexpected(TreeError::kBadTarget));
    return;
  }
  // A profile forced sign-in locked takes no page: no window of it can show one.
  if (spaces->IsProfileLocked(entry->profile_id)) {
    CluSpacesService::ShowLockedProfilePicker();
    std::move(done).Run(base::unexpected(TreeError::kBadTarget));
    return;
  }
  for (const std::string& id : ids) {
    if (!model->tree().Get(id)) {
      std::move(done).Run(base::unexpected(TreeError::kNotFound));
      return;
    }
  }
  const std::string profile_name = profile->name;
  auto run = base::BindOnce(
      [](base::WeakPtr<CluWindowState> window, std::vector<std::string> ids,
         DropTarget target, std::string profile_id, std::string profile_name,
         base::OnceCallback<void(base::expected<MoveStatus, TreeError>)> done) {
        if (!window || !window->model()) {
          std::move(done).Run(base::unexpected(TreeError::kNotFound));
          return;
        }
        base::WeakPtr<CluModelService> source = window->model()->GetWeakPtr();
        WithModel(
            profile_id,
            base::BindOnce(
                [](base::WeakPtr<CluWindowState> window,
                   base::WeakPtr<CluModelService> source,
                   std::vector<std::string> ids, DropTarget target,
                   std::string profile_name,
                   base::OnceCallback<void(
                       base::expected<MoveStatus, TreeError>)> done,
                   CluModelService* destination) {
                  if (!source || !destination) {
                    std::move(done).Run(
                        base::unexpected(TreeError::kBadTarget));
                    return;
                  }
                  bool any = false;
                  std::optional<TreeError> refused;
                  for (const std::string& id : ids) {
                    const CluModelService::MovedRows preview =
                        source->CopySubtree(id);
                    base::expected<void, TreeError> allowed =
                        destination->CanAddSubtree(preview, target);
                    if (!allowed.has_value()) {
                      refused = allowed.error();
                      continue;
                    }
                    // Windows showing a moving row show their next row first.
                    for (CluWindowState* other : AllWindows()) {
                      other->LeaveRow(id);
                    }
                    CluModelService::MovedRows rows = source->TakeSubtree(id);
                    const int move_id = rows.move_id;
                    std::ignore =
                        destination->AddSubtree(std::move(rows), target);
                    CluModelService::SettleMove(source, move_id, *destination);
                    ++target.index;
                    any = true;
                  }
                  if (!any) {
                    std::move(done).Run(base::unexpected(
                        refused.value_or(TreeError::kNotFound)));
                    return;
                  }
                  if (window) {
                    window->ShowToast(
                        base::StrCat({"Reloaded in ", profile_name}),
                        std::nullopt, base::Milliseconds(1500));
                  }
                  std::move(done).Run(MoveStatus::kMoved);
                },
                window, source, std::move(ids), std::move(target),
                std::move(profile_name), std::move(done)));
      },
      window->GetWeakPtr(), std::move(ids), target, entry->profile_id,
      profile_name);
  if (confirmed) {
    std::move(run).Run(std::move(done));
    return;
  }
  if (!ask) {
    std::move(done).Run(MoveStatus::kNeedsConfirmation);
    return;
  }
  // Moving into a space of another profile warns first.
  window->OpenConfirm(
      MoveToProfileConfirm(profile_name),
      base::BindOnce(
          [](decltype(run) run,
             base::OnceCallback<void(base::expected<MoveStatus, TreeError>)>
                 done,
             bool confirmed) {
            if (!confirmed) {
              std::move(done).Run(MoveStatus::kNeedsConfirmation);
              return;
            }
            std::move(run).Run(std::move(done));
          },
          std::move(run), std::move(done)));
}

void OpenPrivateWindow(Profile* profile) {
  if (!profile) {
    return;
  }
  chrome::NewIncognitoWindow(profile->GetOriginalProfile());
}

void OpenBlankWindow(Profile* profile) {
  Profile* own = profile ? profile->GetOriginalProfile() : nullptr;
  // Chromium opens no window for a locked profile (forced sign-in) and CHECKs.
  if (!own || !CluSpacesService::CanOpenWindow(*own)) {
    return;
  }
  BrowserWindowCreateParams params(*own, /*from_user_gesture=*/true);
  params.should_trigger_session_restore = false;
  BrowserWindowInterface* browser = nullptr;
  {
    CluShell::ScopedCreatingBlankWindow creating;
    browser = CreateBrowserWindow(std::move(params));
  }
  CluWindowState* window =
      browser ? CluWindowState::GetOrCreate(browser) : nullptr;
  if (!window) {
    return;
  }
  // The empty state, then OnPrivateWindowReady() puts the command bar over it.
  window->PrepareEmpty();
  browser->GetWindow()->Show();
}

}  // namespace space_actions

}  // namespace clu
