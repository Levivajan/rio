// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_WINDOW_STATE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_WINDOW_STATE_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/timer/wall_clock_timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/image_editor/screenshot_flow.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "clu/browser/capabilities/clu_downloads.h"
#include "clu/browser/capabilities/clu_screenshot_watcher.h"
#include "clu/browser/model/clu_archive_rules.h"
#include "clu/browser/model/clu_live_feed.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_switcher.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_live_preview.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_gmail_feed.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "clu/browser/ui/webui/clu_wheel_lift_watcher.h"
#include "clu/common/mojom/bridge.mojom.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents_observer.h"
#include "components/search_engines/template_url_service_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/events/event_observer.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"

class BrowserWindowInterface;
class GURL;
class Profile;
class SkBitmap;

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace ui {
class KeyEvent;
class MenuModel;
}  // namespace ui

namespace views {
class EventMonitor;
class MenuRunner;
}  // namespace views

namespace clu {

class CluAskPage;
class CluIconBackfill;
class CluKeyTap;
class CluSpaceMenu;
class CluTabGroupMirror;
class CluTabMenu;
class CluTabThumbnails;
class CluWindowAppState;
class CluFirstPaintWatch;
class CluFramedCapture;
struct PictureLook;
class CluFullPageCapture;
class CluPageTopDrag;
class CluWindowFade;
class CluWindowReading;
class CluWindowSite;
class CluWindowMultitask;
class CluWindowSidebarPeek;

// command.open modes (COMMAND_MODES in src/shared/ipc/command.ts). Split-add
// picks the page beside the one on screen, mini loads the Mini window's page
//.
// kAsk: on the assistant's own prompt.
enum class CommandBarMode { kNewTab, kEditUrl, kSplitAdd, kMini, kAsk };

// The copy toast's action: the overlay's toast shows it as a share button that calls siteControls.share.
inline constexpr char kShareToastAction[] = "siteControls.share";

// Runs `painted` once `contents` completes its first visually non-empty paint, or goes or crashes
// (CluWindowState::HoldPage()).
class CluFirstPaintWatch : public content::WebContentsObserver {
 public:
  CluFirstPaintWatch(content::WebContents* contents, base::OnceClosure painted);
  ~CluFirstPaintWatch() override;
  void DidFirstVisuallyNonEmptyPaint() override;
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus status) override;
  void WebContentsDestroyed() override;

 private:
  void Run();
  base::OnceClosure painted_;
};

// One window's Clu state for the bridge. With the profile's
// model (CluModelService) it shows the model's tree: favorites, the window's space with its pinned tree and Today,
// rows with and without pages, the archive revision and panel, toasts and the overlay surfaces. A row's page is a tab
// of this window's TabStripModel whose CluTabId is the row id. In a private window there is no model, and state shows
// the tab strip, so private tabs never reach tab_nodes.
//
// The window shows one space of its profile at a time. A window is one Chromium Browser,
// bound to one profile, so one Clu window is a group of sibling Browsers, one per profile it visited: switching to a
// space of another profile shows (or makes) the group's Browser of that profile at the same bounds and hides this
// one (CluSpaceActions). A private window shows the one unsaved "Private" space of its off-the-record profile.
//
// It streams StateMessages to every subscribed WebUI document: a snapshot on subscribe, then patches with rev + 1,
// coalesced per 16 ms. The window's CluShell owns it as its Client and destroys the WebUI documents before it, so the
// documents' handlers may hold a WeakPtr and never see it go mid-call.
class CluWindowState : public CluShell::Client,
                       public CluShell::Observer,
                       public TabStripModelObserver,
                       public CluModelService::Observer,
                       public CluModelService::WindowLink,
                       public CluSwitcher::Delegate,
                       public CluSpacesService::Observer,
                       public TemplateURLServiceObserver,
                       public ui::EventObserver {
 public:
  DECLARE_USER_DATA(CluWindowState);

  // The state of `browser`, created on first use. Null when `browser` has no Clu shell.
  static CluWindowState* GetOrCreate(BrowserWindowInterface* browser);

  CluWindowState(const CluWindowState&) = delete;
  CluWindowState& operator=(const CluWindowState&) = delete;
  ~CluWindowState() override;

  BrowserWindowInterface* browser() { return browser_; }
  Profile* profile();
  CluShell& shell() { return *shell_; }
  const std::string& window_id() const { return window_id_; }
  const std::string& space_id() const { return space_id_; }
  base::WeakPtr<CluWindowState> GetWeakPtr();
  // The profile's model once its rows are read; null in a private window and until then.
  CluModelService* model();

  // Adds a StateObserver and sends it the snapshot. `frame` is set for the frame WebUI's own document.
  void Subscribe(mojo::PendingRemote<mojom::StateObserver> observer,
                 bool frame);
  // The whole state as published now (state.get), with its rev.
  base::DictValue CurrentState();
  // Something in the window changed: publish on the next 16 ms batch.
  void MarkDirty();
  // Publish pending changes now.
  void Flush();

  // The page of row `tab_id` in this window, or null. Without a model, the tab whose CluTabId it is.
  tabs::TabInterface* FindTab(std::string_view tab_id);
  // The active tab, unless it is the placeholder.
  tabs::TabInterface* ActiveTab();
  // The id of the row the window shows, or empty.
  std::string ActiveRowId();
  // The tab strip index of `tab`, or nullopt.
  std::optional<int> IndexOf(tabs::TabInterface* tab);
  void FocusActivePage();
  // Gives the docked sidebar the keyboard, for a rename field that opens in it.
  void FocusFrame();

  // Page operations shared by the handlers and RunCommand(). Back and forward do nothing without history in that
  // direction.
  void ActivateTab(tabs::TabInterface* tab);
  void GoBack(tabs::TabInterface* tab);
  void GoForward(tabs::TabInterface* tab);
  // The same step in a copy of the page on screen, which opens as a new tab behind it or in front. A tab that is not
  // on screen does nothing.
  void GoInNewTab(tabs::TabInterface* tab, bool back, bool foreground);
  void Reload(tabs::TabInterface* tab, bool bypass_cache);
  void StopLoading(tabs::TabInterface* tab);

  // ---- rows ------------------------------------------------------------------------------

  // tabs.activate: shows the row, loading its page when it has none, moving it here when another window has it.
  // False for an unknown row.
  bool ActivateRow(const std::string& row_id);
  // tabs.create: a Today row at the top of the space's Today, shown unless `activate` is false. Returns the row id,
  // or the IpcError reason ("blocked-url", "not-found"). With no `container` given, the site's rule or the space's
  // default picks one; a private window has none.
  base::expected<std::string, std::string> CreateRow(
      const GURL& url,
      const std::optional<std::string>& space_id,
      bool activate,
      const std::optional<std::string>& container = std::nullopt);
  // Loads the page of the row `row_id` behind the one this window shows, for an agent: nothing
  // comes to the front and the window's space stays. True when the row has a page in some window afterwards.
  bool LoadRowInBackground(const std::string& row_id);
  // A page with no tab becomes a Today row at the top of `space_id`, behind the one this window shows. Null when the
  // rows refuse it: the page is gone then.
  std::optional<std::string> AdoptBackgroundPage(
      std::unique_ptr<content::WebContents> contents,
      const std::string& space_id);
  // tabs.close: a live page closes through the strip (a "Leave site?" prompt may keep it); a row without one
  // closes at once. With no row given and none shown, the window closes.
  void CloseRowCommand(const std::optional<std::string>& row_id);
  // tabs.duplicate: a Today tab below a Today source, else at the top of the window's space, with history;
  // shown unless `select` is false (a row without a page, as CreateRow() leaves one). Returns the new row id.
  std::optional<std::string> DuplicateRow(const std::string& row_id,
                                          bool select = true);

  // ---- containers ---------------------------------------------------------------

  // The container a link of `row_id`'s page opens in, or empty.
  std::string ContainerForLink(const std::string& row_id, const GURL& url);
  // The row is in `container` now and its page is made again there with this load. The guard's repair, and a site
  // rule for a tab that shows nothing yet.
  void ReloadRowIn(const std::string& row_id,
                   const std::string& container,
                   const content::NavigationController::LoadURLParams& load);
  // A site rule for a tab that shows another page: `url` opens in a new tab next to it (at the top of Today for a
  // pinned tab), in front when that tab is.
  void OpenBesideIn(const std::string& row_id,
                    const std::string& container,
                    const GURL& url);
  // A site rule for a Mini window that shows nothing yet: its page is made again in `container` with this load.
  void ReloadMiniPageIn(
      content::WebContents* page,
      const std::string& container,
      const content::NavigationController::LoadURLParams& load);
  // True while the archive is still asked which row a restored page was (CluModelService::ReclaimArchived()): `then`
  // runs once it answered. False, with `then` dropped, otherwise.
  bool WaitForReclaim(const std::string& row_id, base::OnceClosure then);
  void SetRowMuted(const std::string& row_id, bool muted);
  // ---- tab groups ---------------------------------------------------------------

  // Tidy: Today of a space in the order `ids`, with Undo in a toast.
  base::expected<void, TreeError> TidyRows(const std::vector<std::string>& ids,
                                           const std::string& space_id);
  // groups.create and New Group: see CluTabTree::CreateGroup(). With Undo in a toast.
  base::expected<std::string, TreeError> CreateGroup(
      const std::vector<std::string>& ids,
      const std::string& name,
      const std::string& color);
  // groups.move. Into a space of another profile the window asks first, and the group is made again there.
  base::expected<void, TreeError> MoveGroup(const std::string& group_id,
                                            const DropTarget& target);

  // tabs.move and the menus' Move To. A refused move answers its TreeError and, with `toast`, shows the toast.
  base::expected<void, TreeError> MoveRows(const std::vector<std::string>& ids,
                                           const DropTarget& target,
                                           bool toast);
  // tabs.move and a tabs.bulk move in a private window, which keeps no rows: its pages move within its one list, in
  // the given order, before the page now at `target.index` of the list without them (the tree's rule). Pinning stays
  // off (private windows stay flat), so only a Today target takes them.
  base::expected<void, TreeError> MovePrivatePages(
      const std::vector<std::string>& ids,
      const DropTarget& target);
  // Cmd+D: Today to the end of its space's pinned root, pinned to the top of Today, favorite to the end of the
  // window's space's pinned root.
  // Tidy Tab Titles: the model's answer (or the rules') becomes the pinned row's title unless it was renamed meanwhile.
  void ApplyTidyTitle(const std::string& row_id,
                      const std::string& title,
                      const std::string& url,
                      std::optional<std::string> answer);
  // The link under the pointer in `source` (clu_link_hover.h), for hover previews.
  static void OnLinkHover(content::WebContents* source, const GURL& url);
  void LinkHovered(const GURL& url);
  // Shift held this long while the pointer rests on a link opens it in Peek, whichever came first.
  static constexpr base::TimeDelta kHoverPreviewDelay = base::Milliseconds(400);
  // How often the Shift key is read while a link is under the pointer (no key event reaches Rio for a page's Shift).
  static constexpr base::TimeDelta kHoverShiftPoll = base::Milliseconds(50);
  // The tab hover card's fade out.
  static constexpr base::TimeDelta kHoverCardOut = base::Milliseconds(90);
  // Closes a hover preview when `cursor` (screen pt) has left the link at `origin` (HoverPreviewClosesAt,
  // kHoverLinkReach in clu_peek_rules.h), at once, with no close animation, so the page under it takes the next press
  // (the Shift+click aimed at the link); true when the watch is over. A Capture selecting on the Peek page holds it
  // open, and from then on the watch measures from the Peek card (HoverPreviewLeftCard).
  bool CloseHoverPreviewIfLeft(const gfx::Point& origin, const gfx::Point& cursor);
  // A Peek shows (clicked open, or the hover's own preview): a hover preview still waiting on Shift no longer opens,
  // and the cursor watch of the one it replaces ends.
  void StopHoverPreview();
  // A press (the left button or not, `shift` held, `other_keys` for Control, Option or Command, at `cursor` in screen
  // points, `on_close` over the rail's Close Peek) anywhere on the Peek view of a hover preview: a plain left Shift
  // press on the link it opened over is the Shift+click on the link, so the preview becomes the clicked Peek and stays
  // (KeepsHoverPreview). True when it did.
  bool KeepHoverPreview(bool left_button,
                        bool shift,
                        bool other_keys,
                        const gfx::Point& cursor,
                        bool on_close);
  // Tests: where the cursor was when the hover preview opened.
  void SetHoverPreviewOriginForTesting(const gfx::Point& origin) {
    hover_preview_origin_ = origin;
  }

  base::expected<void, TreeError> TogglePin(const std::string& row_id);
  // An anchored row's page navigates back to its pinned URL (a row without a page just reads as it).
  bool ResetToPinned(const std::string& row_id);
  // tabs.toNewWindow: a new window on the row's space shows it; this window falls back.
  bool MoveRowToNewWindow(const std::string& row_id);
  // Clear (Cmd+Shift+K) of this window's space, or of `space_id`.
  int ClearToday(const std::optional<std::string>& space_id);
  // Cmd+Shift+T.
  void ReopenClosed();
  // Cmd+1..9 (1-based), and the next or previous row for tabs.next and tabs.prev (no wrap).
  bool GotoRow(int number);
  bool StepRow(int direction);
  // The archive panel replaces the tab list in this window's sidebar.
  void SetArchivePanel(bool open);
  bool archive_panel() const { return archive_panel_; }
  // Whether the docked sidebar shows: Cmd+S and focus mode both hide it.
  bool DockedSidebarShown() const;
  // Brings the docked sidebar back from either: focus mode ends and a hidden sidebar shows.
  void ShowDockedSidebar();

  // ---- spaces ------------------------------------------------------

  // A private window: its profile is off the record, it keeps no rows and shows the "Private" space.
  bool is_private();
  // A Blank Window (window.newBlank): a normal window of its profile whose tabs are its own. No space, no rows, no
  // favorites; model() is null, as in a private window.
  bool is_blank() const;
  // The windows whose tabs belong to no space: private and Blank ones.
  bool has_own_tabs();
  // The windows one Clu window is made of share a group id, one window per profile.
  const std::string& group_id() const { return group_id_; }
  void SetGroup(const std::string& group_id);
  // The space a window opens on once its rows are read (a window a cross-profile switch made, or a new window).
  void SetInitialSpace(const std::string& space_id);
  // Switches this window to a space of its own profile: the space's last
  // active tab shows, else its first Today tab, else its first pinned tab, else the empty state. The frame WebUI
  // slides from the activeSpaceId patch; the page swaps at once. With the sidebar hidden a 1 s toast names the space.
  // False for a space the profile does not hold, or before the rows are read. With `page_after_frame` (a switch the
  // user asked for: spaces.switch, the keys, the command bar, a swipe's end) the frame WebUI hears of the new space
  // first and the page swaps in the next task (ShowSpacePage()), so the strip starts sliding while the browser swaps
  // the page view.
  bool ShowSpace(const std::string& space_id, bool page_after_frame = false);
  // spaces.swipe (src/main/spaces/swipe.ts): windows[id].swipe follows the drag; "end" switches to the space the strip shows.
  // "begin" starts the swipe's page cover until "settled" (the strip rests), the window hides for a
  // cross-profile switch, or kSwipeCoverCap passes. The page stays on screen; "fade" sets its
  // opacity per drag frame (dx, 0 to 1), and "end" holds the page it switches to until the cover ends and that page
  // has painted (HoldPage()).
  enum class SwipePhase { kBegin, kUpdate, kEnd, kCancel, kSettled, kFade };
  // "end" goes to `target` (the space the strip showed); without one it goes one space toward `dx`.
  void Swipe(SwipePhase phase,
             double dx,
             bool momentum,
             const std::optional<std::string>& target = std::nullopt);
  // The page area shows the window's color (windows[id].pageHeld, the page at
  // CluShell::kHiddenPageOpacity) until the page it shows has painted. A swipe's end holds it until the strip rests; a
  // cross-profile switch holds a target window's page that has not painted yet.
  void HoldPage();
  void RevealPageWhenPainted();
  // The page the window shows for its space, and the other panes of its split, load again at
  // once if Memory Saver discarded them. Chromium reloads a discarded tab only when it becomes the active tab of the
  // key window, so a switch the window is not key for (a swipe over a window behind another app, a cross-profile
  // window shown before it is key) left the page blank until a click made the window key. Other sleeping rows of the
  // space stay asleep until opened.
  void WakeSpacePage();
  // The page a held page area waits on: the active page, or none when the area shows no page (an empty space's
  // placeholder, onboarding) or the page's renderer crashed (its sad tab draws without a paint).
  content::WebContents* PageToPaint();
  // Whether a page switched to would show before it painted (CluWindowFade::Start()).
  bool PageWaitsForPaint();
  // A cap: a page that never paints (a hung renderer, a window off screen) shows after this long.
  static constexpr base::TimeDelta kPageHoldCap = base::Seconds(5);
  // How long a held page takes to fade in once it painted.
  static constexpr base::TimeDelta kPageRevealFade = base::Milliseconds(160);
  // A cross-profile switch hid this window; showing it again clears the mark. Closing a window that is not hidden
  // closes its hidden siblings.
  bool hidden_by_switch() const { return hidden_by_switch_; }
  void SetHiddenBySwitch(bool hidden);
  // A window the launch's session restore made: its place among its profile's windows, oldest first, as it was built
  // (space_actions::NoteLaunchWindow()). Unset for any other window.
  std::optional<int> launch_ordinal() const { return launch_ordinal_; }
  void set_launch_ordinal(int ordinal) { launch_ordinal_ = ordinal; }
  // The space it showed before the relaunch: it opens there while the space exists.
  void set_launch_space(std::string space_id) {
    launch_space_ = std::move(space_id);
  }
  // The launch closes this window again (a cross-profile switch had hidden it): its Recently Closed entry goes as it
  // is torn down (space_actions::ForgetClosedWindow()).
  void set_forget_when_closed() { forget_when_closed_ = true; }
  // Runs `callback` once the frame WebUI has subscribed and the window shows its space (at once when it does): a
  // window a cross-profile switch made fades in only then, so it never shows an empty frame.
  void WhenFrameReady(base::OnceClosure callback);
  // A window made by a cross-profile switch has no tab yet: it gets the placeholder page before it shows.
  void PrepareEmpty();
  // Leaves `row_id` if this window shows it: the window's next row shows (a row about to move to another profile).
  void LeaveRow(const std::string& row_id);
  // The fade a cross-profile switch runs into this window; it ends when either window goes.
  void SetFade(std::unique_ptr<CluWindowFade> fade);
  // Drops `fade` if it is still this window's fade.
  void ClearFade(CluWindowFade* fade);
  // A cross-profile switch away from this window is loading its profile: the window does not settle on a space of
  // its own meanwhile.
  void set_switch_pending(bool pending) {
    switch_pending_ = pending;
    switch_marks_ += pending;
  }
  bool switch_pending() const { return switch_pending_; }
  // How many cross-profile switches started from this window, hid or showed it, or faded into it (set_switch_pending,
  // SetHiddenBySwitch, SetFade): the launch's rejoins see a switch the user made and undid while they waited.
  int switch_marks() const { return switch_marks_; }
  // A cross-profile fade into this window is still running.
  bool FadeRunning() const;
  // Ends that fade now, so a newer switch starts from a settled window.
  void FinishFade();
  // Tests: the frame WebUI has subscribed and the window shows its space.
  bool frame_ready_for_testing() { return frame_subscribed_ && rows_ready(); }

  // A confirm dialog in the top overlay (the "confirm" surface). `done(true)` on its confirm button; false on Cancel,
  // Esc, a prompt that replaced it or the window closing.
  void OpenConfirm(base::DictValue props, base::OnceCallback<void(bool)> done);
  // overlay.respond: answers the prompt `instance_id` with `result`. False when no such prompt is open.
  bool RespondOverlay(std::string_view instance_id, const base::Value& result);
  // Whether a prompt (a dialog, the space editor) is open in the top overlay; it has the keyboard.
  bool HasPrompt() const { return !prompts_.empty(); }
  // spaces.openEditor: the space editor (a new space without `space_id`), or its profile manager view.
  void OpenSpaceEditor(const std::optional<std::string>& space_id,
                       const std::string& view);
  // spaces.openIconMenu and spaces.openOverflow: native menus at `anchor` (frame WebUI coordinates).
  CluSpaceMenu& space_menu() { return *space_menu_; }
  // The chrome set of the WebUI that asked for the next sidebar menu (tabs.openMenu and spaces.openIconMenu `light`):
  // the native menu draws light on a light space. Unset keeps the window's own appearance.
  void set_menu_light(std::optional<bool> light) { menu_light_ = light; }
  std::optional<bool> menu_light() const { return menu_light_; }
  // The window profile's downloads.
  CluDownloads& downloads() { return *downloads_; }
  // Ask this page in the find bar (beta.askOnPage).
  CluAskPage& ask_page() { return *ask_page_; }
  CluTabGroupMirror* group_mirror() { return group_mirror_.get(); }

  // ---- overlay surfaces ------------------------------------------------------------------------------------------

  // The command bar: open sets windows[id].command
  // and opens the bar's overlay surface; the same mode again closes it, the other mode switches the session in place.
  void OpenCommandBar(CommandBarMode mode);
  // New Tab in Group: a fresh new-tab bar whose page joins `group_id`.
  void OpenCommandBarForGroup(const std::string& group_id);
  // The Developer Mode strip's split menu (Add Right Split, ...): the bar in split-add mode, whose page lands on
  // `edge` of the page on screen. An open split-add bar stays open and takes the new edge.
  void OpenSplitAddBar(SplitEdge edge);
  void CloseCommandBar();
  // Cmd+W: closes the open prompt, else the open command bar. False when neither is open.
  bool CloseTopOverlay();
  // A result of the bar ran (CluCommandHandler::Execute): closes the bar as CloseCommandBar does, and a notch session
  // hears that something opened.
  void CloseCommandBarForResult();
  // The notch's command bar (clu/browser/notch, beta.notchCommandBar): a new-tab session that the notch panel shows
  // instead of this window's overlay ("host": "notch" in the surface's props), which it never shows, activates or
  // covers. `closed` runs once, in a task after the session ends, with whether a result ran.
  void OpenCommandBarInNotch(base::OnceCallback<void(bool ran_result)> closed);
  bool command_in_notch() const { return command_in_notch_; }
  const std::optional<CommandSessionSnapshot>& command_session() const {
    return command_;
  }
  // A modal prompt in the top overlay (tabs.pinnedUrl, tabs.setIcon).
  // `modality` is "modal" (the window dims under it) or "light-dismiss" (a click outside closes it, nothing dims).
  void OpenPrompt(const std::string& surface,
                  base::DictValue props,
                  std::string modality = "modal");
  // A light-dismiss surface at `rect` (frame coordinates) that answers with a value, as the "…" and "+" popovers do
  // with the picked item's id. `done` hears false when it closes without one, or when another prompt replaces it.
  void OpenAnchoredPrompt(const std::string& surface,
                          const gfx::Rect& rect,
                          base::DictValue props,
                          base::OnceCallback<void(base::Value)> done);
  // Ask this page (beta.askOnPage): its row at `rect` (window coordinates, the row itself) in the hover card's passive
  // slot. It takes clicks but never focus, so the find bar keeps typing, and it leaves an open command bar or prompt
  // alone. HideAskRow closes it; AskRowOpen is false once it closed (Esc, Show on page, a tab hover card).
  void ShowAskRow(const gfx::Rect& rect, base::DictValue props);
  void HideAskRow();
  // Return in the find bar: the open row asks its question.
  void AskRowGo();
  bool AskRowOpen() const;
  // overlay.close: closes the surface with `instance_id`. False when no such surface is open.
  bool CloseOverlayInstance(std::string_view instance_id);
  // A toast; with `undo_command`, an action button that runs it ("Undo", or the share button for kShareToastAction).
  void ShowToast(const std::string& text,
                 const std::optional<std::string>& action_command,
                 base::TimeDelta duration);
  // tabs.hover: the card for `row_id` beside the row at `anchor` (window coordinates); nullopt hides it, with `fade` a
  // title pill over kHoverCardOut (the pointer left the row), otherwise at once.
  void Hover(const std::optional<std::string>& row_id,
             const std::optional<gfx::Rect>& anchor,
             bool fade = false);
  // tabs.hover held: the pointer is on `row_id`'s Gmail card, so the tile's leave keeps it open; false
  // fades it out as the leave does. A card for another row, or no card, ignores it.
  void HoldHover(const std::string& row_id, bool held);
  // tabs.hover growing: `row_id`'s open preview card started its grow, so its live page lands once grown.
  // A card for another row, or no card, ignores it.
  void HoverCardGrowing(const std::string& row_id);
  // A kept day page became ready or gave up (CluShell::SetOnLivePreviewChange()), or an account's events
  // changed (OnCalendarDayEvents()). The window redraws (an asleep Calendar row's line), and the open Calendar card is
  // redrawn in a later task, so it reads a page that just got ready and shows the events it has.
  void OnLivePreviewChange();
  // tabs.openMail: a message row of `row_id`'s Gmail card opens `url` (a mail.google.com page) in that
  // row's own tab, waking it if it is asleep, and the card closes. False for a row that is not a Gmail row or a URL
  // that is not Gmail's.
  bool OpenMail(const std::string& row_id, const std::string& url);
  // shell.tooltip: the frame's tooltip pill at `rect` (window coordinates, the pill plus its shadow margin) in the hover
  // card's passive slot, so it draws above the page card. An empty label, a missing rect, or the tab hover
  // card or folder popover holding the slot leave it hidden.
  void Tooltip(const std::string& label,
               const std::string& chip,
               const std::string& detail,
               std::vector<std::string> keys,
               const std::optional<gfx::Rect>& rect,
               bool above,
               bool closing);
  // folders.peek: the collapsed-folder popover in the hover card's passive slot. `rect` opens it for `folder_id`
  // (clamped to the window); `held` records whether the pointer is over it (false closes it); no folder closes it
  // unless it is held. False when the folder does not exist.
  bool FolderPeek(const std::optional<std::string>& folder_id,
                  const std::optional<gfx::Rect>& rect,
                  std::optional<bool> held);
  // switcher.respond and the Ctrl+Tab keys.
  CluSwitcher& switcher() { return *switcher_; }
  // tabs.openMenu: the native menu for a row, a selection, the empty area or the + button. `done` gets the row the
  // sidebar puts into inline rename, if any.
  void OpenMenu(const std::string& menu,
                const std::optional<std::string>& node_id,
                const std::vector<std::string>& tab_ids,
                const gfx::Rect& anchor,
                base::OnceCallback<void(std::optional<std::string>)> done);
  CluTabMenu& tab_menu() { return *tab_menu_; }

  // Copy URL: the stripped URL of row `tab_id`'s page, or of the page the window shows, goes to the
  // clipboard as is or as a Markdown link, with a toast. Pages with nothing to share leave the clipboard alone and
  // toast "No URL to copy". Returns what was copied.
  // siteControls.share: macOS's share picker for the active page's URL at `anchor` (frame
  // coordinates), or at the toast without one. A page with nothing to share says so in a toast.
  void ShareUrl(const std::optional<gfx::Rect>& anchor);
  // archive.shareRio, the Library rail's share button: macOS's share picker for
  // Rio's download link at `anchor` (frame coordinates). A picker that can't show says so in a toast.
  void ShareRio(const gfx::Rect& anchor);
  // siteControls.screenshot, File ▸ Capture… ⇧⌘2 and the command bar's Capture: Chromium's region capture
  // (image_editor::ScreenshotFlow) on the active page, run and kept by the window. The page dims, a drag picks the
  // area, and Chromium's Screenshot bubble shows it, copied to the clipboard, with Download. With a screen reader on,
  // the visible page is captured without a selection. Running it again restarts the selection. False, with a toast, when the window shows no page, Chromium has the command off or policy turns
  // screenshots off. `whole_page` (the Developer Mode strip's capture-window button) captures the visible page at once,
  // without a selection, the way the screen reader path does.
  // `framed` opens the Capture with Background dialog on that picture (clu_framed_capture.h), which copies it.
  bool TakeScreenshot(bool whole_page = false, bool framed = false);
  // File ▸ Capture Full Page: the page down to its end, to the clipboard and Chromium's Screenshot bubble as the other
  // captures. A second run while one is drawing does nothing. False, with a toast, as TakeScreenshot.
  bool CaptureFullPage();
  // The page menu's Capture Image: the image at `point` of `contents` as the page shows it (its styles, what lies over
  // it), cut to what is on screen; to the clipboard and the bubble as the other captures. Where no image is found (one
  // in another site's frame), the region selection starts instead.
  void CaptureImageAt(content::WebContents* contents, const gfx::Point& point);
  // The open Capture with Background dialog's capture, null without one (capture.*).
  CluFramedCapture* framed_capture() { return framed_capture_.get(); }
  // The dialog's Copy: the framed picture to the clipboard and the bubble as any capture, and the dialog closes. False
  // without an open one.
  bool CopyFramed(const PictureLook& look, bool mark);
  bool IsCapturingFullPage() const { return !!full_page_capture_; }
  // Whether the capture's region selection is up.
  bool IsCapturingScreenshot();
  // Whether that selection is up on `contents` (the open Peek's page keeps its Peek while it is).
  bool IsCapturingScreenshotOn(const content::WebContents* contents);
  // The page the last capture selects on: the open Peek's page, else the active tab's (for clu_browsertests).
  content::WebContents* ScreenshotContentsForTesting() { return screenshot_contents_.get(); }
  // Ends the selection as leaving the page does (for clu_browsertests).
  void CancelScreenshotForTesting() {
    if (screenshot_flow_) {
      screenshot_flow_->CancelCapture();
    }
  }
  // The capture's result (public for clu_browsertests): the bubble for an area, a toast when the area's snapshot
  // came back empty, nothing for Esc or a navigation.
  void OnScreenshotCaptured(base::WeakPtr<content::WebContents> contents,
                            const image_editor::ScreenshotCaptureResult& result);
  // siteControls.captureText: Chromium's region selection on the active page; macOS reads the text in the
  // region, which goes to the clipboard with a toast. False, with a toast, when the window shows no web page.
  bool CaptureText();
  // Whether Capture text's region selection is up.
  bool IsCapturingText();
  // The selected region (public for clu_browsertests): reads its text and copies it, or toasts "No text found".
  void OnTextCaptured(const image_editor::ScreenshotCaptureResult& result);
  std::optional<std::string> CopyUrl(const std::optional<std::string>& tab_id,
                                     bool markdown);
  // Notify Me of Changes (page.watch, clu_page_watch.h) for the tab on screen: starts or stops with `run`; false where
  // it cannot run. And whether that page is watched now.
  bool WatchPage(bool run);
  bool WatchesPage();
  // A page's link as `[text](url)` on the clipboard (the link menu's Copy Link as Markdown).
  void CopyLinkAsMarkdown(const GURL& link, const std::u16string& text);
  // The title the main menu shows for command `id` now (the space names of Ctrl+1..9), nullopt for the table's, or
  // empty for a space that isn't there (the Spaces menu hides its row).
  std::optional<std::u16string> CommandTitle(std::string_view id);
  // Whether the main menu checks command `id` now (View ▸ Appearance ▸ the mode in use), nullopt for no check.
  std::optional<bool> CommandChecked(std::string_view id);
  // The icon the main menu draws at `id`'s row now: spaces.gotoN's space, as the sidebar shows it. Empty for the rest.
  gfx::Image CommandIcon(std::string_view id);
  // The sidebar's last ask from a main menu command (Tabs ▸ New Folder…, Reveal Tab in Sidebar), for tests.
  const std::optional<SidebarRequestSnapshot>& sidebar_request_for_testing()
      const {
    return sidebar_request_;
  }

  // ---- split view, Peek, the media card and the Mini window -----------------------------------

  CluWindowMultitask& multitask() { return *multitask_; }
  bool has_multitask() const { return multitask_ != nullptr; }

  // The hover peek of a hidden sidebar.
  CluWindowSidebarPeek& sidebar_peek() { return *sidebar_peek_; }

  // CluShell::Client (clu_window_commands.cc):
  bool RunCommand(std::string_view id) override;
  bool RunKeyCommand(std::string_view id) override;
  bool CanRunCommand(std::string_view id) override;
  bool ReloadsWithoutCache() override;
  std::optional<bool> PeekPageCommand(std::string_view id, bool run) override;
  void OpenSiteControls(const gfx::Rect& anchor) override;
  bool PreHandlePeekChromeMouseEvent(
      const blink::WebMouseEvent& event) override;

  // CluShell::Observer:
  void OnShellChanged(bool urgent) override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabChangedAt(tabs::TabInterface* tab,
                      TabChangeType change_type) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;

  // CluModelService::Observer:
  void OnModelChanged() override;

  // CluModelService::WindowLink:
  const std::string& LinkWindowId() override;
  std::string LinkSpaceId() override;
  std::string LinkActiveNodeId() override;
  std::vector<std::string> LinkMru() override;
  content::WebContents* LinkContents(std::string_view node_id) override;
  void LinkEachContents(
      base::FunctionRef<void(std::string_view node_id,
                             content::WebContents* contents)> each) override;
  void LinkActivate(const std::optional<std::string>& node_id) override;
  void LinkDropPage(const std::string& node_id) override;
  void LinkReloadRow(const std::string& node_id) override;
  void LinkContainerRemoved(const std::string& container_id) override;
  void LinkRowsRemoved(const std::vector<std::string>& ids) override;
  void LinkToast(const std::string& text,
                 const std::optional<std::string>& undo_command) override;
  void LinkDataNotice(const std::string& text) override;
  bool LinkUserPresent() override;
  void LinkNotice(const std::string& text) override;
  void LinkDropToasts(const std::string& command) override;
  void LinkShowSpace(const std::string& space_id) override;

  // CluSpacesService::Observer:
  void OnSpacesChanged() override;

  // TemplateURLServiceObserver: the profile's default engine is in state (settings and the bar's search label).
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  // CluSwitcher::Delegate:
  std::vector<std::string> RecentTabs() override;
  std::string CurrentTabId() override;
  void ShowSwitcher(const SwitcherView& view) override;
  void HideSwitcher() override;
  void CommitSwitch(const std::string& tab_id) override;
  void CloseTab(const std::string& tab_id) override;

  // ui::EventObserver: a press on the page beside the tweak editor (page_click_monitor_).
  void OnEvent(const ui::Event& event) override;

  // The app-wide part of the window's state (appearance, onboarding, settings, themes, import) and its accent.
  CluWindowAppState& app_state() { return *app_state_; }
  // The internal page `url` (chrome://history, Clu's settings) in this window's space: an existing row of it shows,
  // else it opens as a Today row at the top. With `fragment`, the page shows that section. False without a model.
  bool OpenInternalPage(const GURL& url);
  // The app settings window at `tab` (empty: the tab it shows), bound to this
  // window, or to the last main window when this is a Mini window.
  bool OpenAppSettings(std::string_view tab);
  // A page of Chromium's own settings or Password Manager (`url`, BrowserPageUrl()) as a row of this window's space,
  // and this window comes to the front. A private window keeps no rows: Chromium opens the page in a regular window,
  // as it does for its own Settings item.
  bool OpenBrowserSettings(const GURL& url);
  // settings.openProfilesHelp: Rio's page about spaces and profiles on riobrowser.app as a new Today row of
  // this window's space, and this window comes to the front. False in a private window or when the row can't be made.
  bool OpenProfilesHelp();
  // The theme picker for `space_id` in the top overlay, at `anchor` (frame WebUI coordinates; the top of the sidebar
  // without one). Closing it without a commit puts back the space's committed theme. `after_menu` (the
  // space menu's Edit Theme Color…) holds the opening until that menu has faded.
  void OpenThemePicker(const std::string& space_id,
                       const std::optional<gfx::Rect>& anchor,
                       bool after_menu = false);
  // The back or forward history menu of the active page at `anchor` (frame WebUI coordinates): Chromium's own
  // BackForwardMenuModel, so picking an entry, Cmd-clicking it and "Show Full History" behave as in Chrome.
  void OpenNavHistory(bool back, const gfx::Rect& anchor);
  // The menu OpenNavHistory() shows (tests run its items without the native menu's nested loop).
  std::unique_ptr<ui::MenuModel> NavHistoryModel(bool back);
  // The profile id state shows for this window (profiles[id], the clear-data dialog's default).
  const std::string& state_profile_id() const { return profile_id_; }
  // The page shows while the window shows a row and first-run onboarding, which fills the window, is not up.
  void UpdatePageShown();

  // ---- site, blocker, Site tweaks, extensions (clu_window_site.h) --------------------------------------------

  CluWindowSite& site() { return *site_; }
  // Reader and page translation (clu_window_reading.h).
  CluWindowReading& reading() { return *reading_; }

  // `contents` already shows a row of this profile: it came in from another strip (Move to New Window, a duplicate
  // of a row), so it is never a window's opening page.
  bool IsRowPage(content::WebContents* contents) const;

  // Tests: the recent list, and whether the window keeps a placeholder page.
  const TabMru& mru_for_testing() const { return mru_; }
  bool HasPlaceholderForTesting();
  // Tests: the rows are not read yet (false), then read (true), as at launch before the model loads.
  void SetModelReadyForTesting(bool ready);
  // A key of the app while the switcher runs, as its key tap hands it over.
  bool OnSwitcherKeyForTesting(const ui::KeyEvent& key) {
    return OnSwitcherKey(key);
  }
  // Tests: `contents` reaches the rows as one of the window's opening pages (opening_pages_), as at a slow launch.
  void AdoptOpeningPageForTesting(content::WebContents* contents) {
    AdoptPage(contents, /*opening=*/true);
  }
  // Tests: the Gmail feed answers read so far are stale.
  void ExpireGmailFeedForTesting() {
    gmail_feed_.AgeForTesting(kGmailFeedFresh);
  }
  // Tests: whether a Gmail feed read is running.
  bool GmailFeedReadingForTesting() const {
    return gmail_feed_.ReadingForTesting();
  }
  // Tests: the failed reads in a row counted against `feed`, which set the tile's next retry.
  int GmailFeedMissesForTesting(const GURL& feed);
  // Tests: whether a Gmail recheck is armed, and running it now, as it runs when its answer goes stale.
  bool GmailRecheckArmedForTesting() const {
    return gmail_recheck_timer_.IsRunning();
  }
  void FireGmailRecheckForTesting() { gmail_recheck_timer_.FireNow(); }
  // Tests: the date-change timer for Google Calendar rows.
  bool calendar_day_timer_running_for_testing() const {
    return calendar_day_timer_.IsRunning();
  }
  // Tests: the delay of the pending Calendar re-read, and the window after a page's load with 5 s re-reads.
  std::optional<base::TimeDelta> calendar_read_delay_for_testing() const {
    return calendar_read_timer_.IsRunning()
               ? std::optional(calendar_read_timer_.GetCurrentDelay())
               : std::nullopt;
  }
  void set_calendar_retry_window_for_testing(base::TimeDelta window) {
    calendar_retry_window_ = window;
  }
  // Tests: whether `live_url`'s account has its events for today (CalendarDays), as its card would show them.
  bool calendar_day_known_for_testing(std::string_view live_url) const {
    return calendar_days_.Find(LivePreviewPageKey(live_url),
                               base::Time::Now()) != nullptr;
  }
  void FireCalendarDayForTesting() {
    calendar_day_timer_.Stop();
    OnCalendarDay();
  }
  base::Time CalendarDayRunTimeForTesting() const {
    return calendar_day_timer_.desired_run_time();
  }
  CluIconBackfill* icon_backfill_for_testing() { return icon_backfill_.get(); }
  base::TimeDelta GmailRecheckDelayForTesting() const {
    return gmail_recheck_timer_.GetCurrentDelay();
  }
  // The frame's trackpad lift watcher, so tests can report a native lift.
  CluWheelLiftWatcher* wheel_watcher_for_testing() {
    return wheel_watcher_.get();
  }
  CluWheelLiftWatcher* peek_wheel_watcher_for_testing() {
    return peek_wheel_watcher_.get();
  }
  // The window's screenshot watcher is off under a test run; tests point it at a temp folder.
  void WatchScreenshotsForTesting(const base::FilePath& folder);
  const CluScreenshotWatcher& screenshots_for_testing() const {
    return *screenshots_;
  }
  // The page a space switch made visible a frame before the swap, if any.
  content::WebContents* pre_shown_page_for_testing() { return pre_shown_.get(); }

 private:
  // Capture text's read: the text to the clipboard with a toast, or "No text found".
  void CopyCapturedText(std::u16string text);
  // Hides the hover slot's card, tooltip or folder popover now, ending a hover card's fade.
  void HideHoverNow();
  // The page the captures take: the open Peek's page, else the active tab's. Null, with a toast, when there is none,
  // Chromium has the command off or policy turns screenshots off.
  content::WebContents* PageToCapture();
  // Opens the Capture with Background dialog on the picture.
  void OnPictureToFrame(base::WeakPtr<content::WebContents> contents,
                        const image_editor::ScreenshotCaptureResult& result);
  void OnImageFound(base::WeakPtr<content::WebContents> contents,
                    base::Value bounds);
  void OnFullPageCaptured(base::WeakPtr<content::WebContents> contents,
                          const SkBitmap& bitmap);
  // A picture Rio drew itself, empty when it could not: as OnScreenshotCaptured, with its own toast.
  void OnPictureMade(base::WeakPtr<content::WebContents> contents,
                     const SkBitmap& bitmap);
  // A Gmail feed has answered. The tiles' unread dots redraw, and the card `row_id` waits for opens (or
  // redraws) while that row is hovered.
  void OnGmailFeed(const std::string& row_id);
  // The last good answer of `feed` read in `context` when it is for the account of the Gmail row on `url` titled
  // `title`; null otherwise. The row's card and its tile's unread dot both draw from it. After a failed read the kept
  // last good answer counts only with `keep_after_failure`.
  const GmailUnread* GmailAnswer(content::BrowserContext* context,
                                 const GURL& feed,
                                 std::string_view url,
                                 std::string_view title,
                                 bool keep_after_failure = false) const;
  // A Gmail row's last inbox title count, GmailTitleUnread of `contents`' URL and title, kept while the page lives on
  // the same account (nullopt without a live page or before an inbox title), and when that count last changed. The
  // row's tile dot and its card both read it here.
  struct GmailTitleSeen {
    std::optional<int> count;
    base::TimeTicks at;
    // The account the count was read on: the address the row is signed in as (GmailRowAccount) and the URL's account
    // selector (GoogleAccount), each nullopt when the page did not name it. Addresses decide when both pages name one,
    // since a selector may be an index ("0") on one page and an address on the next.
    std::optional<std::string> address;
    std::optional<std::string> selector;
  };
  GmailTitleSeen SeeGmailTitle(const std::string& row_id,
                               content::WebContents* contents);
  // Opens its popovers and the tweak editor among the window's prompts.
  friend class CluWindowSite;

  // What a page that closed left behind, read while it was still alive.
  struct ClosedPage {
    ClosedPage();
    ClosedPage(const ClosedPage&);
    ClosedPage& operator=(const ClosedPage&);
    ~ClosedPage();

    std::string row_id;
    CluModelService::PageCapture capture;
    // The window showed it: it activates the next active row, not the strip's neighbor.
    bool was_active = false;
  };

  // The multitask parts reach the window's rows and pages (clu_window_multitask.cc).
  friend class CluWindowMultitask;
  // The hover peek publishes its surface and reads the window's surfaces.
  friend class CluWindowSidebarPeek;

  CluWindowState(BrowserWindowInterface* browser, CluShell& shell);

  // RunCommand() with `run`, CanRunCommand() without: one place decides both, so the main menu, the key table and
  // the command bar never disagree about a command.
  // `from_key`: the chord of the key table runs it (RunKeyCommand()).
  bool DispatchCommand(std::string_view id, bool run, bool from_key);

  WindowSnapshot TakeSnapshot();
  void FillModelSnapshot(WindowSnapshot& s);
  // spacePreviews for the window's neighbours in another profile whose model is loaded, read only.
  void FillSpacePreviews(WindowSnapshot& s);
  TabSnapshot PreviewTab(CluModelService& model, const TabNode* node);
  // A swipe's begin loads the neighbours' profiles and rows once, so their previews draw mid-drag.
  void LoadNeighbourModels();
  TabSnapshot PageSnapshot(content::WebContents* contents);
  // The window's icon backfill (icon_backfill_), made on first use.
  CluIconBackfill& IconBackfill();
  // A Google Calendar pinned row's event line ("Event began 73m ago", "Event at 4:30 PM"), read from its tab's own
  // page or, while it sleeps, its account's day page (CalendarLineSourceOf()), in an isolated world at most every
  // kCalendarReadInterval, never by reloading it. `drawn`: the day page, read only once its day grid drew
  // (CalendarReadState).
  void ReadCalendarSubtitle(const std::string& row_id,
                            content::WebContents* contents,
                            bool drawn);
  void OnCalendarSubtitle(const std::string& row_id,
                          int64_t page,
                          bool settled,
                          base::Value value);
  // Reads today's events on `live_url`'s day page in `context` (CluShell::DrawnLivePreviewPage()), in an
  // isolated world, unless that document was read less than `every` ago. Nothing for an account whose page is not
  // drawn yet. The answer goes to calendar_days_, and redraws the open Calendar card when the account's events changed.
  void ReadCalendarDay(content::BrowserContext* context,
                       const std::string& live_url,
                       base::TimeDelta every);
  // `asked_on`: the local midnight of the day the read was sent; an answer that lands on another day is dropped.
  void OnCalendarDayEvents(const std::string& key,
                           int64_t page,
                           bool grid,
                           base::Time asked_on,
                           base::Value value);
  // While a Calendar card is open, its account's day page is read again every kCalendarCardReread, so
  // chips Google draws late, a meeting added and the empty day's wait (kCalendarDayEmptyWait) show without a new hover.
  void ReadOpenCalendarCard();
  // The date changed: a new icon backfill looks again (a Calendar row's icon is today's), the next events are read
  // again, and the rows republish.
  void OnCalendarDay();
  void Publish();
  // Brings back the sidebar a menu ask goes to: the floating sidebar when it is open over a hidden sidebar (it stays,
  // with the Library closed), otherwise the docked sidebar. Then puts a "rename" or "reveal" ask for `node_id` in the
  // window's state, naming that sidebar.
  void AskSidebar(std::string_view kind, const std::string& node_id);
  void OnActiveChanged(BrowserWindowInterface* browser);

  // The model's rows are read: adopt the pages the strip already has, and in the first window show the space's
  // restored tab (only that one loads).
  void OnModelLoaded();
  // A page entered the strip: its row, or a new Today row at the top for a page Clu did not open. `opening` is true
  // for the new-tab pages the window opened with (opening_pages_): those are placeholders. Any other new-tab page is a
  // tab an extension made (chrome.tabs.create without a URL) and becomes a row, so its tab id stays findable.
  void AdoptPage(content::WebContents* contents, bool opening = false);
  // A page of this profile other than `except` shows the row `row_id`, in any window.
  bool RowShowsElsewhere(const std::string& row_id,
                         content::WebContents* except);
  // Once the strip settles: when Chromium shows the restored page `contents`, the window shows its row (and its
  // space). Otherwise, with `unload_hidden` (the launch's session restore), the page goes and the row stays unloaded.
  void ShowRestoredRowSoon(content::WebContents* contents,
                           bool unload_hidden = false);
  // A restored page the window does not show (not its active tab, nor the other pane of its split) goes, and
  // its row stays, unloaded until clicked.
  void UnloadRestoredPage(content::WebContents* contents);
  // A page Chromium restored for a row that already showed: the row's own page shows in its place, and the copy goes.
  void DropRestoredCopy(content::WebContents* copy, const std::string& row_id);
  void NoteActivation(content::WebContents* old_contents,
                      content::WebContents* new_contents);
  // Writes a live page's URL, title and (Today rows) history into its row.
  void SyncRowFromPage(content::WebContents* contents, bool with_history);
  // Pages that closed by themselves (window.close(), an extension, the strip's own close) follow the close rules.
  void HandleClosedPages(std::vector<ClosedPage> pages);
  // Makes the page for `row_id`: restored history for a Today row, the pinned URL for an anchored one.
  // With `background` it stays behind the page the window shows.
  void LoadRowPage(const TabNode& row, bool background = false);
  // A page for `row` that will show `url`: in the row's container, or in the profile's own data for a page that never
  // uses one.
  std::unique_ptr<content::WebContents> CreateRowPage(const TabNode& row,
                                                      const GURL& url,
                                                      bool initially_hidden);
  // Swaps the row's page in this window for a new one, in place. `load` is what it loads; without it, the row's
  // history or URL.
  void ReplaceRowPage(
      const std::string& row_id,
      const content::NavigationController::LoadURLParams* load);
  // The container of the row a page Chromium made becomes.
  std::string ContainerForNewPage(content::WebContents* contents);
  // The placeholder page keeps the strip from emptying. It stays in the background while a row shows, so a page that
  // leaves on its own (window.close(), an extension's chrome.tabs.remove) never takes the strip, and with it the
  // window, to zero tabs: Browser::TabStripEmpty() would close the window before the close rules run.
  tabs::TabInterface* EnsurePlaceholder();
  // Placeholders beyond the one kept in the background go (a new-tab page Chromium opened becomes one).
  void RemovePlaceholderIfUnused();
  // The window is on `space_id` now: the last space in Local State, and with the sidebar hidden the space toast when
  // it changed. True when it changed. Callers check the space exists.
  bool EnterSpace(const std::string& space_id);
  // The row order: the sidebar's, or a private window's pages in strip order.
  std::vector<std::string> RowOrder();
  void ShowEmpty();
  // No row shows (startup's new-tab page took the window, or a window opened empty): the space's restored row in the
  // first window of the run, else this window's most recent row, else the empty state.
  void RestoreOrEmpty();
  // The row this window falls back to when `row_id` leaves its sidebar (moved away, taken by another window): its
  // most recent row in its space, else the first Today row, else the first pinned one.
  std::optional<std::string> NextRowAfter(const std::string& row_id);
  // The next active row when this window closes `row_id`, which it shows.
  std::optional<std::string> NextRowAfterClose(const std::string& row_id);
  // Activates `row_id` in this window from another window's strip.
  bool TakePageFrom(content::WebContents* contents);
  // The space this window shows once its rows are read: the initial space it was given, the space of the row it
  // shows, the app's last space, else the profile's first. A profile with no space left sends the window to the first
  // space of another profile.
  void SettleSpace();
  // Shows the space's target row (its last active tab, else the first Today, else the first pinned), else the empty
  // state.
  void ActivateSpaceTarget();
  // The row ActivateSpaceTarget() shows, if any.
  std::optional<std::string> SpaceTarget();
  // Whether the page half of a switch from `before` shows the space's target: no row of the new space shows yet.
  bool SpacePageMoves(const std::string& before);
  // The first page half of ShowSpace(page_after_frame), at once: the incoming page (already in this window's
  // tab strip) becomes visible, so ShowSpacePage() a frame later only swaps the view and hides the old page.
  void PrepareSpacePage(const std::string& space_id, const std::string& before);
  // The page PrepareSpacePage() showed goes back to hidden unless it is the window's page now.
  void HidePreShownPage();
  // The page half of ShowSpace(page_after_frame): shows `space_id`'s page unless the window moved on since. `before`
  // is the row that showed when the switch began.
  void ShowSpacePage(const std::string& space_id, const std::string& before);
  // The space the window shows is gone (deleted, moved to another profile): it settles on another.
  void ValidateSpace();
  void OnPrivateWindowReady();
  // Rows are known: a model's, or a private window's strip.
  bool rows_ready();
  void NotifyFrameReady();
  void ClearSwipe();
  // The page area shows again after a swipe, once the page it switched to has painted.
  void EndSwipeCover();
  // The held page's renderer painted: it shows once the window's compositor has put a frame on screen.
  void OnHeldPagePainted();
  void WhenHeldPagePresented();
  // Fades the held page in; windows[id].pageHeld clears once it is in.
  void RevealPage();
  // The held page shows at once (the window hides, a new drag begins).
  void ReleasePage();
  std::unique_ptr<CluWheelLiftWatcher> WatchWheels(
      content::WebContents* contents);
  // A wheel event on the frame WebUI or the floating sidebar: `phased` when it had a real trackpad phase (false for a mouse), `lifted` when the
  // fingers left.
  void OnWheelPhase(bool phased, bool lifted);
  void OnWheelTouch();
  void FailPrompts();
  void UpdateToastSurface();
  void ExpireToasts();
  void UpdateEventMonitor();
  // A key of the app while the switcher runs; true when the switcher took it, so no window gets it.
  bool OnSwitcherKey(const ui::KeyEvent& key);
  // What a switcher card shows of one row: its title, host, icon and page preview.
  base::DictValue SwitcherCard(const std::string& row_id);
  std::vector<OverlaySurfaceSnapshot> Surfaces();
  // The part of the window the top overlay covers for the open prompts, or none for all of it
  // (PassiveTopOverlayRect(): the tweak editor leaves the page beside it clickable).
  std::optional<gfx::Rect> TopOverlayRect();
  void UpdateTopOverlay();

  const raw_ptr<BrowserWindowInterface> browser_;
  const raw_ptr<CluShell> shell_;
  const std::string window_id_;
  // Without a model: one profile id and one space per window.
  std::string profile_id_;
  std::string space_id_;
  // The page PrepareSpacePage() made visible ahead of its switch's ShowSpacePage().
  base::WeakPtr<content::WebContents> pre_shown_;
  // ShowSpacePage() tasks posted and not run yet.
  int pending_space_pages_ = 0;
  raw_ptr<CluModelService> model_ = nullptr;
  bool model_ready_ = false;
  // The new-tab pages the window opened with, taken once it is built (before the rows are read, and before a new-tab
  // override can send its page on): only these become placeholders, whatever an extension does to them later. A page
  // an extension made (CluExtensionTab) is never one of them.
  std::vector<base::WeakPtr<content::WebContents>> opening_pages_;
  bool private_ready_ = false;

  std::string group_id_;
  std::optional<std::string> initial_space_;
  bool hidden_by_switch_ = false;
  std::optional<int> launch_ordinal_;
  std::optional<std::string> launch_space_;
  // The space the launch brought the window back on, once its rows are read. Unset when the launch knew none.
  std::optional<std::string> launched_on_;
  bool forget_when_closed_ = false;
  // windows[id].spaceJump (EnterSpace()).
  bool space_jump_ = false;
  bool switch_pending_ = false;
  int switch_marks_ = 0;
  // windows[id].switchTurns (SetHiddenBySwitch()).
  int switch_turns_ = 0;
  bool frame_subscribed_ = false;
  std::vector<base::OnceClosure> on_frame_ready_;
  std::unique_ptr<CluWindowFade> fade_;
  std::optional<SwipeState> swipe_;
  base::OneShotTimer swipe_stale_timer_;
  // A swipe's page cover, from its first frame until the strip rests; the frame fades the page meanwhile.
  bool swipe_cover_ = false;
  base::OneShotTimer swipe_cover_timer_;
  // windows[id].pageHeld (HoldPage()): the page waits out of sight for its first paint, then fades in.
  bool page_held_ = false;
  // The page the hold waits on, and its first non-empty paint when it had none yet.
  base::WeakPtr<content::WebContents> held_contents_;
  std::unique_ptr<CluFirstPaintWatch> held_paint_watch_;
  base::OneShotTimer page_hold_cap_;
  // Runs while the held page fades in; pageHeld clears at its end.
  base::OneShotTimer page_reveal_timer_;
  // windows[id].wheel: the frame's trackpad phases, so the sidebar swipe ends when the fingers lift.
  std::unique_ptr<CluWheelLiftWatcher> wheel_watcher_;
  // The floating sidebar's, whose widget gets its own wheels; both report into the same windows[id].wheel.
  std::unique_ptr<CluWheelLiftWatcher> peek_wheel_watcher_;
#if BUILDFLAG(IS_MAC)
  std::unique_ptr<CluPageTopDrag> page_top_drag_;
#endif
  bool wheel_phased_ = false;
  int wheel_lifts_ = 0;
  int wheel_touches_ = 0;
  std::map<std::string, base::OnceCallback<void(base::Value)>, std::less<>>
      prompt_callbacks_;
  std::unique_ptr<CluSpaceMenu> space_menu_;
  std::unique_ptr<CluDownloads> downloads_;
  std::unique_ptr<CluAskPage> ask_page_;
  std::unique_ptr<CluScreenshotWatcher> screenshots_;
  std::unique_ptr<image_editor::ScreenshotFlow> capture_text_flow_;
  std::unique_ptr<image_editor::ScreenshotFlow> screenshot_flow_;
  std::unique_ptr<CluFullPageCapture> full_page_capture_;
  std::unique_ptr<CluFramedCapture> framed_capture_;
  std::string framed_instance_id_;
  base::WeakPtr<content::WebContents> screenshot_contents_;

  base::DictValue published_;
  // The tab snapshots published_ holds the values of, so a publish rebuilds only the tabs that changed.
  PublishedTabs published_tabs_;
  // Set while TakeSnapshot runs: FindTab answers from one pass over the tab strip instead of a search per row.
  raw_ptr<const std::map<std::string, raw_ptr<tabs::TabInterface>, std::less<>>>
      tab_index_ = nullptr;
  int rev_ = 0;
  bool dirty_ = false;
  base::OneShotTimer publish_timer_;
  mojo::RemoteSet<mojom::StateObserver> observers_;

  std::optional<CommandSessionSnapshot> command_;
  // windows[id].sidebarRequest: AskSidebar() sets it, with the next seq.
  std::optional<SidebarRequestSnapshot> sidebar_request_;
  std::string command_instance_id_;
  // The open session shows in the notch panel; `command_notch_closed_` hears its end.
  bool command_in_notch_ = false;
  bool command_ran_result_ = false;
  base::OnceCallback<void(bool)> command_notch_closed_;
  std::vector<OverlaySurfaceSnapshot> prompts_;
  std::vector<ToastSnapshot> toasts_;
  std::string toast_instance_id_;
  // The content size the passive overlays were placed for: a resize places them again.
  gfx::Size passive_content_size_;
  // The page card the toast was placed in: toolbar mode or the sidebar moves the card without a resize.
  gfx::Rect passive_page_rect_;
  base::OneShotTimer toast_timer_;
  // While a link is under the pointer: the link, and since when Shift has been held (null while it is up).
  // After a hover opens a preview, hover_preview_timer_ reads the cursor until it leaves the link. Its own
  // timer: the page's next target URL (the Peek covering the link) restarts hover_link_timer_.
  void WatchHoverPreview(const gfx::Point& origin);
  base::RepeatingTimer hover_preview_timer_;
  // A Capture has selected on the hover preview: the drag moved the cursor onto the card, so the watch measures from
  // the card rather than the link.
  bool hover_preview_on_card_ = false;
  // Where the cursor was when the hover preview opened.
  gfx::Point hover_preview_origin_;
  base::RepeatingTimer hover_link_timer_;
  GURL hover_link_url_;
  base::TimeTicks hover_shift_since_;
  std::optional<OverlaySurfaceSnapshot> switcher_surface_;
  std::optional<OverlaySurfaceSnapshot> hover_surface_;
  std::string hover_row_id_;
  // Runs while the tab hover card fades out (kHoverCardOut); HideHoverNow ends it.
  base::OneShotTimer hover_close_timer_;
  // Where the tab hover card hangs from, so a title change while it shows redraws it there.
  gfx::Rect hover_anchor_;
  // Gmail rows' unread mail, and the row (and where its card hangs from) whose card waits for its feed.
  CluGmailFeed gmail_feed_;
  std::string gmail_wait_row_id_;
  gfx::Rect gmail_wait_anchor_;
  // Set while the card a row waited for draws the answer to its read (GmailHoverRereads).
  bool gmail_hover_answered_ = false;
  // Draws the snapshot again when the soonest Gmail answer a row shows or re-reads goes stale.
  base::OneShotTimer gmail_recheck_timer_;
  // Each live Gmail row's title count and when it last changed, by row id (SeeGmailTitle).
  std::map<std::string, GmailTitleSeen> gmail_titles_;
  // The pointer is over the folder popover that hover_surface_ shows.
  bool folder_peek_held_ = false;
  // The pointer is over the Gmail card that hover_surface_ shows.
  bool mail_card_held_ = false;
  std::optional<bool> menu_light_;
  bool archive_panel_ = false;

  TabMru mru_;
  std::unique_ptr<CluSwitcher> switcher_;
  // The strip's groups for extensions; null in a private and a Mini window, which have no tab groups.
  std::unique_ptr<CluTabGroupMirror> group_mirror_;
  // The app's keys while the switcher runs.
  std::unique_ptr<CluKeyTap> switcher_keys_;
  // The switcher cards' page previews.
  std::unique_ptr<CluTabThumbnails> thumbnails_;
  // Presses on the browser window while the top overlay covers only its own surfaces (the tweak editor).
  std::unique_ptr<views::EventMonitor> page_click_monitor_;
  std::unique_ptr<CluTabMenu> tab_menu_;
  std::unique_ptr<CluWindowAppState> app_state_;
  std::unique_ptr<ui::MenuModel> nav_menu_model_;
  std::unique_ptr<views::MenuRunner> nav_menu_runner_;
  std::unique_ptr<CluWindowSite> site_;
  std::unique_ptr<CluWindowReading> reading_;
  // Rows whose page this window is closing itself: their removal from the strip is no close.
  std::set<std::string> dropping_;
  // Rows of restored pages the archive is asked about, and what waits for the answer.
  std::map<std::string, std::vector<base::OnceClosure>> reclaiming_;
  // Profiles whose model this window loaded for a neighbour's preview (LoadNeighbourModels()).
  std::set<std::string> preview_loads_;
  // OnModelLoaded() is adopting the pages of a window the launch's session restore made.
  bool adopting_launch_restore_ = false;
  // Without a model: when each tab was last active (epoch ms), by Clu tab id.
  std::map<std::string, double, std::less<>> last_active_at_;

  std::unique_ptr<CluWindowMultitask> multitask_;
  std::unique_ptr<CluWindowSidebarPeek> sidebar_peek_;

  std::vector<base::CallbackListSubscription> subscriptions_;
  base::ScopedObservation<CluShell, CluShell::Observer> shell_observation_{
      this};
  base::ScopedObservation<CluModelService, CluModelService::Observer>
      model_observation_{this};
  base::ScopedObservation<CluSpacesService, CluSpacesService::Observer>
      spaces_observation_{this};
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      engines_observation_{this};
  ui::ScopedUnownedUserData<CluWindowState> scoped_unowned_user_data_;
  // Icons for favorites and pinned rows never opened in this profile, and the stored icons' colors, made on first use.
  std::unique_ptr<CluIconBackfill> icon_backfill_;
  // Each Calendar row's line and its pages (CalendarLines), and the page (its document's navigation id) last read and
  // when.
  CalendarLines calendar_lines_;
  std::map<std::string, std::pair<int64_t, base::TimeTicks>> calendar_read_at_;
  // Draws the state again when a Calendar row's next read is due (ReadCalendarSubtitle()).
  base::OneShotTimer calendar_read_timer_;
  // Row id to the page (its document's navigation id) and when it was first read: an empty page is read every 5 s
  // only for calendar_retry_window_ after that.
  std::map<std::string, std::pair<int64_t, base::TimeTicks>> calendar_page_seen_;
  base::TimeDelta calendar_retry_window_ = base::Seconds(60);
  // Runs at the next local midnight while a Google Calendar row shows; the date changed, so the rows' icons
  // (Google's icon per day) and next events are read again.
  base::WallClockTimer calendar_day_timer_;
  // Each Calendar account's events for today (CalendarDays), and for each account (LivePreviewPageKey())
  // the day page's document (its navigation id) last read and when (ReadCalendarDay()).
  CalendarDays calendar_days_;
  std::map<std::string, std::pair<int64_t, base::TimeTicks>> calendar_day_read_at_;
  // The open Calendar card's day page and the timer that reads it again (ReadOpenCalendarCard()).
  std::string calendar_card_live_;
  base::OneShotTimer calendar_card_timer_;
  base::WeakPtrFactory<CluWindowState> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_WINDOW_STATE_H_
