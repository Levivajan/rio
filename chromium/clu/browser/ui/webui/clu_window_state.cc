// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_window_state.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "content/public/browser/render_widget_host_view.h"
#include "base/version_info/version_info.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "clu/browser/ai/clu_link_hover.h"
#include "clu/browser/capabilities/clu_keep_live.h"
#include "clu/browser/capabilities/clu_tab_sleep.h"
#include "clu/browser/data/clu_browsing_data.h"
#include "clu/browser/model/clu_live_feed.h"
#include "clu/browser/model/clu_nav_state.h"
#include "clu/browser/model/clu_page_state.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/ui/views/frame/clu_live_preview.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/clu_ask_page.h"
#include "clu/browser/ui/webui/clu_command_bar.h"
#include "clu/browser/ui/webui/clu_crash_notice.h"
#include "clu/browser/agent/clu_agent_controller.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/system/clu_open_at_login.h"
#include "clu/browser/ui/webui/clu_default_browser.h"
#include "clu/browser/ui/webui/clu_framed_capture.h"
#include "clu/browser/ui/webui/clu_full_page_capture.h"
#include "clu/browser/ui/webui/clu_page_watch.h"
#include "clu/browser/ui/webui/clu_icon_backfill.h"
#include "clu/browser/ui/webui/clu_key_tap.h"
#include "clu/browser/ui/webui/clu_overlay_rects.h"
#include "clu/browser/ui/webui/clu_page_top_drag.h"
#include "clu/browser/ui/webui/clu_platform_handler.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_space_history_guard.h"
#include "clu/browser/ui/webui/clu_space_menu.h"
#include "clu/browser/ui/webui/clu_tab_group_mirror.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_switcher_keys.h"
#include "clu/browser/ui/webui/clu_tab_menu.h"
#include "clu/browser/ui/webui/clu_tab_thumbnails.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/updater/clu_update_service.h"
#include "clu/browser/ui/webui/clu_window_app_state.h"
#include "clu/browser/system/clu_focus_state.h"
#include "clu/browser/ui/webui/clu_window_reading.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_sidebar_peek.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/event_monitor.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace clu {

CluFirstPaintWatch::CluFirstPaintWatch(content::WebContents* contents, base::OnceClosure painted)
    : content::WebContentsObserver(contents), painted_(std::move(painted)) {}

CluFirstPaintWatch::~CluFirstPaintWatch() = default;

void CluFirstPaintWatch::DidFirstVisuallyNonEmptyPaint() {
  Run();
}

void CluFirstPaintWatch::PrimaryMainFrameRenderProcessGone(base::TerminationStatus /*status*/) {
  Run();
}

void CluFirstPaintWatch::WebContentsDestroyed() {
  Run();
}

void CluFirstPaintWatch::Run() {
  if (painted_) {
    std::move(painted_).Run();
  }
}

namespace {

// The 16 ms batch of the state contract (src/shared/state.ts).
constexpr base::TimeDelta kPublishDelay = base::Milliseconds(16);

// A live page's icon. favicon2 answers a page URL from Chromium's favicon database, and the WebUI caches each answer
// by URL, so an icon asked for before Chromium stored it would stay the default globe. The URL carries a hash of the
// icon Chromium shows now: once the icon arrives (or changes), the URL changes and the frame asks again.
// Google Calendar's icon carries today's date. favicon2 answers from the favicon database, which can still
// map the page to yesterday's dated icon when the frame asks (the row showed 11 while the page showed 12), so a
// Calendar page's row takes the icon the tab shows now, as a data: URL (the frame's CSP allows data: images). Encoded
// once per icon URL; nullopt for an empty or oversized image, which falls back to favicon2.
std::optional<std::string> LiveIconDataUrl(const content::FaviconStatus& favicon) {
  if (!favicon.valid || favicon.image.IsEmpty()) {
    return std::nullopt;
  }
  static base::NoDestructor<base::flat_map<std::string, std::string>> urls;
  const std::string& icon = favicon.url.spec();
  if (auto it = urls->find(icon); it != urls->end()) {
    return it->second;
  }
  const SkBitmap bitmap =
      favicon.image.AsImageSkia().GetRepresentation(2.0f).GetBitmap();
  if (bitmap.drawsNothing() || bitmap.width() > 64 || bitmap.height() > 64) {
    return std::nullopt;
  }
  const std::optional<std::vector<uint8_t>> png =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                        /*discard_transparency=*/false);
  if (!png) {
    return std::nullopt;
  }
  if (urls->size() >= 64) {
    urls->clear();
  }
  std::string data_url =
      base::StrCat({"data:image/png;base64,", base::Base64Encode(*png)});
  urls->insert_or_assign(icon, data_url);
  return data_url;
}

std::optional<std::string> PageFaviconUrl(content::WebContents* contents) {
  const GURL& url = contents->GetVisibleURL();
  content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  if (!entry || !entry->GetFavicon().valid) {
    return FaviconUrlFor(url);
  }
  // Only the committed Calendar page's own icon: while a navigation to Calendar is pending, the visible URL is
  // Calendar but the entry's icon is still the previous site's.
  const GURL& committed = entry->GetURL();
  if (entry == contents->GetController().GetVisibleEntry() &&
      committed.SchemeIs(url::kHttpsScheme) &&
      committed.host() == "calendar.google.com") {
    if (std::optional<std::string> live = LiveIconDataUrl(entry->GetFavicon())) {
      return live;
    }
  }
  return FaviconUrlFor(url, base::NumberToString(base::PersistentHash(
                                entry->GetFavicon().url.spec())));
}

// The dominant color of the icon Chromium shows for the page, as #rrggbb, or nullopt without one: the selected
// favorite's ring takes it. The k-means pass runs once per icon URL (IconColor()), not on every publish.
std::optional<std::string> PageIconColor(content::WebContents* contents) {
  content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  if (!entry || !entry->GetFavicon().valid ||
      entry->GetFavicon().image.IsEmpty()) {
    return std::nullopt;
  }
  const GURL& icon = entry->GetFavicon().url;
  if (std::optional<std::string> cached = CachedIconColor(icon)) {
    return cached;
  }
  return IconColor(icon, entry->GetFavicon().image.AsBitmap());
}
constexpr int kToastSlot = 0;
constexpr int kSwitcherSlot = 1;
constexpr int kHoverSlot = 2;
// Ask this page's row (CluAskPage) in the hover slot, under the find bar.
constexpr char kAskRowSurface[] = "ask-page";

// `text` cut at `max` bytes on a UTF-8 boundary (a base::Value string must be valid UTF-8).
std::string CappedText(const std::string& text, size_t max) {
  std::string capped;
  base::TruncateUTF8ToByteSize(text, max, &capped);
  return capped;
}

std::string NewId() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

double NowMs() {
  return static_cast<double>(base::Time::Now().InMillisecondsSinceUnixEpoch());
}

const char* ModeName(CommandBarMode mode) {
  switch (mode) {
    case CommandBarMode::kEditUrl:
      return "edit-url";
    case CommandBarMode::kSplitAdd:
      return "split-add";
    case CommandBarMode::kMini:
      return "mini";
    case CommandBarMode::kAsk:
      return "ask";
    case CommandBarMode::kNewTab:
      return "new-tab";
  }
  return "new-tab";
}

}  // namespace

CluWindowState::ClosedPage::ClosedPage() = default;
CluWindowState::ClosedPage::ClosedPage(const ClosedPage&) = default;
CluWindowState::ClosedPage& CluWindowState::ClosedPage::operator=(
    const ClosedPage&) = default;
CluWindowState::ClosedPage::~ClosedPage() = default;

DEFINE_USER_DATA(CluWindowState);

// static
CluWindowState* CluWindowState::GetOrCreate(BrowserWindowInterface* browser) {
  CluShell* shell = CluShell::From(browser);
  if (!shell) {
    return nullptr;
  }
  if (CluWindowState* state = Get(browser->GetUnownedUserDataHost())) {
    return state;
  }
  // The shell owns the state as its client (see the class comment).
  auto state = base::WrapUnique(new CluWindowState(browser, *shell));
  CluWindowState* raw = state.get();
  shell->SetClient(std::move(state));
  return raw;
}

CluWindowState::CluWindowState(BrowserWindowInterface* browser,
                               CluShell& shell)
    : browser_(browser),
      shell_(&shell),
      window_id_(NewId()),
      profile_id_(NewId()),
      space_id_(NewId()),
      group_id_(window_id_),
      scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {
  SetLinkHoverHandler(&CluWindowState::OnLinkHover);
  gmail_feed_.SetOnlineCallback(base::BindRepeating(
      &CluWindowState::MarkDirty, base::Unretained(this)));
  // A day page whose day grid drew gives a sleeping Calendar row its line at once, and one whose
  // checks gave up is asked for again, which retries it (CluShell::KeepLivePreviewPage()).
  shell.SetOnLivePreviewChange(base::BindRepeating(
      &CluWindowState::OnLivePreviewChange, weak_ptr_factory_.GetWeakPtr()));
  switcher_ = std::make_unique<CluSwitcher>(*this, nullptr);
  tab_menu_ = std::make_unique<CluTabMenu>(*this);
  space_menu_ = std::make_unique<CluSpaceMenu>(*this);
  // The sidebar's downloads button reads the profile's downloads from state; Memory Saver learns Clu's
  // exemptions once the first window exists.
  downloads_ = std::make_unique<CluDownloads>(
      profile(), base::BindRepeating(&CluWindowState::MarkDirty,
                                     base::Unretained(this)));
  ask_page_ = std::make_unique<CluAskPage>(*this);
  // A screenshot landing in the screenshot folder shows as a card above the sidebar's bottom bar.
  screenshots_ = std::make_unique<CluScreenshotWatcher>(base::BindRepeating(
      &CluWindowState::MarkDirty, base::Unretained(this)));
#if BUILDFLAG(IS_MAC)
  // A Mini window's bar is always there to drag it by.
  if (!shell.is_mini()) {
    page_top_drag_ = std::make_unique<CluPageTopDrag>(base::BindRepeating(
        [](CluWindowState* window) {
          return window->has_multitask() ? window->multitask().ShownPages()
                                         : std::vector<content::WebContents*>();
        },
        base::Unretained(this)));
  }
#endif
  CluKeepLive::Start();
  // The profile's watched pages are looked at from its first window on.
  CluPageWatch::Get(profile());
  // A tab an agent holds stays awake: Rio's tab sleep would end the hold as a close does.
  CluTabSleep::Get()->SetAgentHolds(
      base::BindRepeating([](content::WebContents* contents) {
        return CluTabId::Has(contents) &&
               CluAgentSessions::Get().IsHeld(CluTabId::Get(contents));
      }));
  // Every pane a window shows stays awake: Rio's split of 3 or 4 is no Chromium split, so the sleep rule asks the window.
  CluTabSleep::Get()->SetShownPages(
      base::BindRepeating([](BrowserWindowInterface* browser) {
        CluWindowState* window =
            CluWindowState::Get(browser->GetUnownedUserDataHost());
        return window && window->has_multitask()
                   ? window->multitask().ShownPages()
                   : std::vector<content::WebContents*>();
      }));
  // Chromium's Delete browsing data drops an import's staged site storage too, as Rio's dialog does.
  ClearStagedSiteStorageWithBrowsingData(profile());
  app_state_ = std::make_unique<CluWindowAppState>(*this, profile());
  // A new window starts with the sidebar the last window left (shell.lastSidebarWidth); a private window with
  // the defaults, and a Mini window none.
  if (CluAppSettings* settings = CluAppSettings::Get();
      settings && !profile()->IsOffTheRecord() && !shell.is_mini()) {
    shell.RestoreSidebar(settings->last_sidebar_width(),
                         settings->last_sidebar_hidden());
    shell.SetToolbar(settings->last_toolbar());
  }
  site_ = std::make_unique<CluWindowSite>(*this);
  reading_ = std::make_unique<CluWindowReading>(*this);
  if (CluSpacesService* spaces = CluSpacesService::Get()) {
    spaces_observation_.Observe(spaces);
  }
  shell_observation_.Observe(&shell);
  if (TemplateURLService* engines =
          TemplateURLServiceFactory::GetForProfile(profile())) {
    engines_observation_.Observe(engines);
    // Nothing else loads the engines of a profile first opened by a space switch; the bar's engine rows and the
    // session's engine name need them. OnTemplateURLServiceChanged() republishes once they are in.
    engines->Load();
  }
  thumbnails_ = std::make_unique<CluTabThumbnails>(browser_->GetTabStripModel());
  browser_->GetTabStripModel()->AddObserver(this);
  multitask_ = std::make_unique<CluWindowMultitask>(*this);
  sidebar_peek_ = std::make_unique<CluWindowSidebarPeek>(*this);
  subscriptions_.push_back(browser_->RegisterDidBecomeActive(
      base::BindRepeating(&CluWindowState::OnActiveChanged,
                          base::Unretained(this))));
  // Another app or window comes forward: the last second's titles and URLs, and the space list, go to disk now, so a
  // crash or a power cut in the background loses nothing.
  subscriptions_.push_back(browser_->RegisterDidBecomeInactive(
      base::BindRepeating([](BrowserWindowInterface*) {
        if (CluSpacesService* spaces = CluSpacesService::Get()) {
          spaces->FlushToDisk();
        }
      })));
  subscriptions_.push_back(browser_->RegisterDidBecomeInactive(
      base::BindRepeating(&CluWindowState::OnActiveChanged,
                          base::Unretained(this))));
  // Updates are the app's, not the window's: every window shows app.update. Started after the
  // window is built, so Sparkle's first check never runs inside it.
  subscriptions_.push_back(CluUpdateService::Get().AddObserver(
      base::BindRepeating(&CluWindowState::MarkDirty, base::Unretained(this))));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&EnsureUpdatesStarted));
  // A window opening means every window is no longer closing (ProfileManager::OnBrowserOpened() does the same),
  // as after "close all windows" that kept the app running.
  SetClosingAllWindows(false);
  // So is app.defaultBrowser; each window checks it once when it opens, and again whenever it becomes active.
  // The crash card shows in every window of a profile that quit unexpectedly; Dismiss hides it in all of them.
  subscriptions_.push_back(CluCrashNotice::Get().AddObserver(
      base::BindRepeating(&CluWindowState::MarkDirty, base::Unretained(this))));
  subscriptions_.push_back(CluDefaultBrowser::Get().AddObserver(
      base::BindRepeating(&CluWindowState::MarkDirty, base::Unretained(this))));
  subscriptions_.push_back(CluOpenAtLogin::Get().AddObserver(
      base::BindRepeating(&CluWindowState::MarkDirty, base::Unretained(this))));
  // Let agents use Rio (beta.agentControl): the socket follows the switch; agents' holds and requests show here.
  CluAgentController::Get().Watch();
  CluAgentController::Get().LoadAlways(browser_->GetProfile());
  subscriptions_.push_back(CluAgentSessions::Get().AddObserver(
      base::BindRepeating(&CluWindowState::MarkDirty, base::Unretained(this))));
  CluDefaultBrowser::Get().Refresh();
  CluOpenAtLogin::Get().Refresh();
  if (tabs::TabInterface* tab = browser_->GetActiveTabInterface()) {
    last_active_at_.insert_or_assign(CluTabId::Get(tab->GetContents()),
                                     NowMs());
  }
  // A Blank Window comes back as one after a relaunch.
  if (space_actions::ComesBackBlank(this)) {
    shell.MarkBlank();
  }
  // Private and guest windows have no model: their tabs never reach tab_nodes. A Blank Window's belong to no space.
  // A Mini window's one page is no row either.
  CluModelService* model =
      shell.is_mini() || shell.is_blank() ? nullptr
                                          : CluModelService::Get(profile());
  if (model) {
    model_ = model;
    model_observation_.Observe(model);
    model->AddWindow(this);
    group_mirror_ = std::make_unique<CluTabGroupMirror>(*this);
    // Posted: the shell (and this state) are made while the window is built, and the strip must not change then.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<CluWindowState> self) {
              if (self && self->model_) {
                TabStripModel* strip = self->browser_->GetTabStripModel();
                for (int i = 0; i < strip->count(); ++i) {
                  content::WebContents* page = strip->GetWebContentsAt(i);
                  // Only new-tab pages the window was built with: not an extension's, and not a row's page
                  // moved in from another strip.
                  if (!CluExtensionTab::Is(page) && !self->IsRowPage(page) &&
                      IsNewTabPageContents(page)) {
                    self->opening_pages_.push_back(page->GetWeakPtr());
                  }
                }
                self->model_->WhenLoaded(base::BindOnce(
                    &CluWindowState::OnModelLoaded, self->GetWeakPtr()));
              }
            },
            weak_ptr_factory_.GetWeakPtr()));
  } else if (has_own_tabs()) {
    // A private or Blank window keeps no rows: its strip is ready once the window is built.
    if (CluSpacesService* spaces = CluSpacesService::Get();
        spaces && is_blank()) {
      profile_id_ = spaces->ProfileIdOf(profile());
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CluWindowState::OnPrivateWindowReady,
                                  weak_ptr_factory_.GetWeakPtr()));
  }
  // A window the launch's session restore brings back keeps its place among its profile's windows, and one the quit
  // left hidden by a cross-profile switch closes again.
  space_actions::NoteLaunchWindow(this);
}

CluWindowState::~CluWindowState() {
  // Prompts answer nothing now: their documents are already gone with the shell's views. A theme picker still open
  // ends its preview, which other windows on that space would keep showing.
  if (CluAppSettings* settings = CluAppSettings::Get()) {
    for (const OverlaySurfaceSnapshot& prompt : prompts_) {
      if (prompt.surface == "theme-picker") {
        if (const std::string* space = prompt.props.FindString("spaceId")) {
          settings->RevertPreview(*space);
        }
      }
    }
  }
  prompt_callbacks_.clear();
  // After the close made the entry (UnloadController::OnWindowClosing(), at once or after beforeunload handlers ran).
  if (forget_when_closed_) {
    space_actions::ForgetClosedWindow(profile(), browser_->GetSessionID());
  }
  // A fade must not reach into this window while it is torn down.
  weak_ptr_factory_.InvalidateWeakPtrs();
  fade_.reset();
  sidebar_peek_.reset();
  // The Peek's page and the media observers go while the strip is still there.
  multitask_.reset();
  group_mirror_.reset();
  if (model_) {
    model_->RemoveWindow(this);
  }
  browser_->GetTabStripModel()->RemoveObserver(this);
  if (!IsClosingAllWindows()) {
    // The windows after it move one place down in the session.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&space_actions::SaveWindowSpaces));
  }
  thumbnails_.reset();
  // A Clu window on screen that closes takes the siblings a cross-profile switch hid along, but
  // not while every window closes; the quit closes them itself.
  if (!hidden_by_switch_ && !profile()->IsOffTheRecord() &&
      !IsClosingAllWindows()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](std::string group_id) {
                         // Another window of the group still on screen (a fade that closed its source) keeps them.
                         for (CluWindowState* window :
                              space_actions::AllWindows()) {
                           if (window->group_id() == group_id &&
                               !window->hidden_by_switch() &&
                               !window->browser()->IsDeleteScheduled()) {
                             return;
                           }
                         }
                         for (CluWindowState* window :
                              space_actions::AllWindows()) {
                           if (window->group_id() == group_id &&
                               window->hidden_by_switch() &&
                               !window->browser()->IsDeleteScheduled()) {
                             window->browser()->GetWindow()->Close();
                           }
                         }
                       },
                       group_id_));
  }
}

Profile* CluWindowState::profile() {
  return browser_->GetProfile();
}

base::WeakPtr<CluWindowState> CluWindowState::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

CluModelService* CluWindowState::model() {
  return model_ready_ ? model_.get() : nullptr;
}

void CluWindowState::Subscribe(
    mojo::PendingRemote<mojom::StateObserver> observer,
    bool frame) {
  Flush();
  const mojo::RemoteSetElementId id = observers_.Add(std::move(observer));
  observers_.Get(id)->OnState(SnapshotMessage(published_, rev_));
  if (frame) {
    frame_subscribed_ = true;
    // The frame document (re)subscribed: watch its widget's trackpad phases.
    wheel_watcher_ = WatchWheels(shell_->frame_contents());
    NotifyFrameReady();
  } else if (content::WebContents* contents =
                 shell_->passive_contents(CluWindowSidebarPeek::kPeekSlot)) {
    // An overlay document (re)subscribed, maybe the floating sidebar's: watch the widget it has now. The others'
    // subscriptions leave a watcher of the same widget alone, so a gesture under way keeps its phases.
    content::RenderWidgetHost* host =
        contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
    if (!peek_wheel_watcher_ || !peek_wheel_watcher_->Watches(host)) {
      peek_wheel_watcher_ = WatchWheels(contents);
    }
  }
}

std::unique_ptr<CluWheelLiftWatcher> CluWindowState::WatchWheels(
    content::WebContents* contents) {
  return std::make_unique<CluWheelLiftWatcher>(
      contents ? contents->GetPrimaryMainFrame()->GetRenderWidgetHost()
               : nullptr,
      base::BindRepeating(&CluWindowState::OnWheelPhase,
                          base::Unretained(this)),
      base::BindRepeating(&CluWindowState::OnWheelTouch,
                          base::Unretained(this)));
}

base::DictValue CluWindowState::CurrentState() {
  Flush();
  base::DictValue state = published_.Clone();
  state.Set("rev", rev_);
  return state;
}

void CluWindowState::MarkDirty() {
  dirty_ = true;
  if (!publish_timer_.IsRunning()) {
    publish_timer_.Start(FROM_HERE, kPublishDelay,
                         base::BindOnce(&CluWindowState::Publish,
                                        base::Unretained(this)));
  }
}

void CluWindowState::Flush() {
  if (rev_ == 0 || dirty_) {
    Publish();
  }
}

tabs::TabInterface* CluWindowState::FindTab(std::string_view tab_id) {
  if (tab_index_) {
    const auto it = tab_index_->find(tab_id);
    return it == tab_index_->end() ? nullptr : it->second.get();
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* contents = strip->GetWebContentsAt(i);
    if (!CluPlaceholder::Is(contents) && CluTabId::Has(contents) &&
        CluTabId::Get(contents) == tab_id) {
      return strip->GetTabAtIndex(i);
    }
  }
  return nullptr;
}

tabs::TabInterface* CluWindowState::ActiveTab() {
  tabs::TabInterface* tab = browser_->GetActiveTabInterface();
  return tab && !CluPlaceholder::Is(tab->GetContents()) ? tab : nullptr;
}

std::string CluWindowState::ActiveRowId() {
  tabs::TabInterface* tab = ActiveTab();
  return tab ? CluTabId::Get(tab->GetContents()) : std::string();
}

std::optional<int> CluWindowState::IndexOf(tabs::TabInterface* tab) {
  if (!tab) {
    return std::nullopt;
  }
  const int index = browser_->GetTabStripModel()->GetIndexOfTab(tab);
  if (index == TabStripModel::kNoTab) {
    return std::nullopt;
  }
  return index;
}

void CluWindowState::FocusActivePage() {
  if (tabs::TabInterface* tab = ActiveTab()) {
    tab->GetContents()->Focus();
  }
}

void CluWindowState::FocusFrame() {
  if (views::WebView* frame = shell_->frame_view()) {
    frame->RequestFocus();
    if (content::WebContents* contents = frame->web_contents()) {
      contents->Focus();
    }
  }
}

void CluWindowState::ActivateTab(tabs::TabInterface* tab) {
  if (const std::optional<int> index = IndexOf(tab)) {
    browser_->GetTabStripModel()->ActivateTabAt(
        *index, TabStripUserGestureDetails(
                    TabStripUserGestureDetails::GestureType::kOther));
  }
}

void CluWindowState::GoBack(tabs::TabInterface* tab) {
  content::NavigationController& controller =
      tab->GetContents()->GetController();
  if (controller.CanGoBack()) {
    controller.GoBack();
  }
}

void CluWindowState::GoForward(tabs::TabInterface* tab) {
  content::NavigationController& controller =
      tab->GetContents()->GetController();
  if (controller.CanGoForward()) {
    controller.GoForward();
  }
}

void CluWindowState::GoInNewTab(tabs::TabInterface* tab,
                                bool back,
                                bool foreground) {
  // Chromium copies the active tab.
  if (tab != ActiveTab()) {
    return;
  }
  content::NavigationController& controller =
      tab->GetContents()->GetController();
  if (back ? !controller.CanGoBack() : !controller.CanGoForward()) {
    return;
  }
  const ui::mojom::WindowOpenDisposition disposition =
      foreground ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
                 : ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  if (back) {
    chrome::GoBack(browser_, disposition);
  } else {
    chrome::GoForward(browser_, disposition);
  }
}

void CluWindowState::Reload(tabs::TabInterface* tab, bool bypass_cache) {
  // Refresh Without Cache makes every reload of the site a hard one.
  bypass_cache = bypass_cache || site_->ReloadsWithoutCache(tab->GetContents());
  tab->GetContents()->GetController().Reload(
      bypass_cache ? content::ReloadType::BYPASSING_CACHE
                   : content::ReloadType::NORMAL,
      /*check_for_repost=*/true);
}

void CluWindowState::StopLoading(tabs::TabInterface* tab) {
  tab->GetContents()->Stop();
}

// Command bar and overlay surfaces ---------------------------------------------------------------------------------

void CluWindowState::OpenSplitAddBar(SplitEdge edge) {
  if (!command_ || command_->mode != ModeName(CommandBarMode::kSplitAdd)) {
    OpenCommandBar(CommandBarMode::kSplitAdd);
  }
  if (command_) {
    command_->split_edge = edge;
  }
}

void CluWindowState::OpenCommandBar(CommandBarMode requested) {
  // The URL pill shows an open Peek's host, so edit-url edits the Peek's URL, not the tab under it. A hover preview
  // goes with the pointer, so the tab is what the click means there.
  const bool edit_peek = requested == CommandBarMode::kEditUrl && multitask_ &&
                         multitask_->has_peek() &&
                         !multitask_->peek().from_hover() &&
                         multitask_->peek().page();
  // edit-url without a page to edit falls back to new-tab.
  tabs::TabInterface* target =
      requested == CommandBarMode::kEditUrl && !edit_peek ? ActiveTab()
                                                          : nullptr;
  const CommandBarMode mode =
      requested == CommandBarMode::kEditUrl
          ? (target || edit_peek ? CommandBarMode::kEditUrl
                                 : CommandBarMode::kNewTab)
          : requested;
  std::optional<std::string> target_tab_id;
  std::optional<std::string> peek_row_id;
  std::string initial_text;
  if (edit_peek) {
    peek_row_id = multitask_->peek().source_row_id();
    initial_text = StateUrl(multitask_->peek().page()->GetVisibleURL());
  }
  if (target) {
    target_tab_id = CluTabId::Get(target->GetContents());
    const GURL& url = target->GetContents()->GetVisibleURL();
    initial_text = url.IsAboutBlank() ? std::string() : StateUrl(url);
  }

  if (command_) {
    // The same mode again closes the bar; the other mode switches the open session in place.
    if (command_->mode == ModeName(mode)) {
      CloseCommandBar();
      return;
    }
    command_->mode = ModeName(mode);
    command_->split_edge.reset();
    command_->group_id.clear();
    command_->peek_row_id = std::move(peek_row_id);
    command_->target_tab_id = std::move(target_tab_id);
    command_->initial_text = std::move(initial_text);
    MarkDirty();
    Flush();
    return;
  }

  CommandSessionSnapshot session;
  session.session_id = NewId();
  session.mode = ModeName(mode);
  session.target_tab_id = std::move(target_tab_id);
  session.peek_row_id = std::move(peek_row_id);
  session.initial_text = std::move(initial_text);
  session.engine_name = DefaultSearchEngine(profile()).name;
  command_ = std::move(session);
  command_instance_id_ = NewId();
  Hover(std::nullopt, std::nullopt);
  // The command bar closes any open Peek, a clicked one as well as a link's hover preview.
  if (multitask_ && multitask_->has_peek()) {
    multitask_->peek().Close();
  }
  // The overlay renders the bar from this state, so it goes out before the overlay shows.
  MarkDirty();
  Flush();
  // The notch panel shows its own session; this window's overlay stays as it was.
  if (!command_in_notch_) {
    UpdateTopOverlay();
  }
}

void CluWindowState::OpenCommandBarForGroup(const std::string& group_id) {
  // The same mode again would close the bar.
  CloseCommandBar();
  OpenCommandBar(CommandBarMode::kNewTab);
  if (command_) {
    command_->group_id = group_id;
  }
}

void CluWindowState::CloseCommandBar() {
  if (!command_) {
    return;
  }
  command_.reset();
  command_instance_id_.clear();
  const bool in_notch = std::exchange(command_in_notch_, false);
  const bool ran_result = std::exchange(command_ran_result_, false);
  base::OnceCallback<void(bool)> notch_closed =
      std::move(command_notch_closed_);
  MarkDirty();
  Flush();
  // The notch session never showed this window's overlay, so closing it neither activates the window nor focuses its
  // page: the notch hands focus on.
  if (!in_notch) {
    UpdateTopOverlay();
    FocusActivePage();
  }
  if (notch_closed) {
    // A result closes the bar before it acts (CluCommandHandler::Execute), so the notch hears the end after it.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(notch_closed), ran_result));
  }
}

bool CluWindowState::CloseTopOverlay() {
  if (!prompts_.empty()) {
    CloseOverlayInstance(prompts_.back().instance_id);
    return true;
  }
  if (command_) {
    CloseCommandBar();
    return true;
  }
  return false;
}

void CluWindowState::CloseCommandBarForResult() {
  if (command_) {
    command_ran_result_ = true;
  }
  CloseCommandBar();
}

void CluWindowState::OpenCommandBarInNotch(
    base::OnceCallback<void(bool ran_result)> closed) {
  // A bar open in the window gives way, so the chord always opens a fresh session in the notch.
  CloseCommandBar();
  command_in_notch_ = true;
  command_notch_closed_ = std::move(closed);
  OpenCommandBar(CommandBarMode::kNewTab);
}

void CluWindowState::OpenPrompt(const std::string& surface,
                                base::DictValue props,
                                std::string modality) {
  OverlaySurfaceSnapshot prompt;
  prompt.instance_id = NewId();
  prompt.surface = surface;
  prompt.modality = std::move(modality);
  prompt.props = std::move(props);
  // One prompt at a time: a new one replaces the last, whose caller hears "cancelled".
  FailPrompts();
  prompts_.clear();
  prompts_.push_back(std::move(prompt));
  Hover(std::nullopt, std::nullopt);
  MarkDirty();
  Flush();
  UpdateTopOverlay();
}

void CluWindowState::OpenAnchoredPrompt(
    const std::string& surface,
    const gfx::Rect& rect,
    base::DictValue props,
    base::OnceCallback<void(base::Value)> done) {
  OverlaySurfaceSnapshot prompt;
  prompt.instance_id = NewId();
  prompt.surface = surface;
  prompt.modality = "light-dismiss";
  prompt.rect = rect;
  prompt.props = std::move(props);
  const std::string instance_id = prompt.instance_id;
  FailPrompts();
  prompts_.clear();
  prompts_.push_back(std::move(prompt));
  prompt_callbacks_[instance_id] = std::move(done);
  Hover(std::nullopt, std::nullopt);
  MarkDirty();
  Flush();
  UpdateTopOverlay();
}

bool CluWindowState::CloseOverlayInstance(std::string_view instance_id) {
  if (command_ && instance_id == command_instance_id_) {
    CloseCommandBar();
    return true;
  }
  // Closing a prompt (Esc, Cancel) answers a confirm with false.
  if (RespondOverlay(instance_id, base::Value(false))) {
    return true;
  }
  if (switcher_surface_ && instance_id == switcher_surface_->instance_id) {
    switcher_->Cancel();
    return true;
  }
  if (AskRowOpen() && instance_id == hover_surface_->instance_id) {
    HideHoverNow();
    return true;
  }
  if (hover_surface_ && instance_id == hover_surface_->instance_id) {
    Hover(std::nullopt, std::nullopt);
    return true;
  }
  return false;
}

void CluWindowState::ShowAskRow(const gfx::Rect& rect, base::DictValue props) {
  // The command bar or a prompt keeps the window; the row never replaces or cancels them.
  if (command_ || !prompts_.empty()) {
    return;
  }
  gfx::Rect bounds = rect;
  bounds.Intersect(gfx::Rect(shell_->layout().content_size));
  if (bounds.IsEmpty()) {
    return;
  }
  HideHoverNow();
  OverlaySurfaceSnapshot surface;
  surface.instance_id = NewId();
  surface.surface = kAskRowSurface;
  surface.layer = "passive";
  surface.modality = "passive";
  // The find bar keeps the keyboard: the row takes clicks, never focus.
  surface.focus = false;
  surface.slot = kHoverSlot;
  surface.rect = bounds;
  surface.props = std::move(props);
  hover_surface_ = std::move(surface);
  MarkDirty();
  Flush();
  shell_->ShowPassive(kHoverSlot, bounds, /*click_through=*/false,
                      /*focus=*/false);
}

void CluWindowState::HideAskRow() {
  if (AskRowOpen()) {
    HideHoverNow();
  }
}

void CluWindowState::AskRowGo() {
  if (!AskRowOpen()) {
    return;
  }
  // The row asks when "go" changes (AskPage.tsx).
  hover_surface_->props.Set("go",
                            hover_surface_->props.FindInt("go").value_or(0) + 1);
  MarkDirty();
  Flush();
}

bool CluWindowState::AskRowOpen() const {
  return hover_surface_ && hover_surface_->surface == kAskRowSurface;
}

std::optional<gfx::Rect> CluWindowState::TopOverlayRect() {
  if ((command_ && !command_in_notch_) || prompts_.empty()) {
    return std::nullopt;
  }
  return PassiveTopOverlayRect(shell_->layout().content_size, prompts_);
}

void CluWindowState::UpdateTopOverlay() {
  const std::optional<gfx::Rect> top_rect = TopOverlayRect();
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      browser_->GetWindow()->GetNativeWindow());
  if (!top_rect || !widget) {
    page_click_monitor_.reset();
  } else if (!page_click_monitor_) {
    page_click_monitor_ = views::EventMonitor::CreateWindowMonitor(
        this, widget->GetNativeWindow(), {ui::EventType::kMousePressed});
  }
  if ((command_ && !command_in_notch_) || !prompts_.empty()) {
    // Another overlay opening (the command bar, a menu, the theme editor) closes the tab hover card and a link's hover
    // preview.
    if (hover_surface_ && hover_surface_->surface == "tab-hover") {
      Hover(std::nullopt, std::nullopt);
    }
    if (multitask_ && multitask_->has_peek() && multitask_->peek().from_hover()) {
      multitask_->peek().Close();
    }
    shell_->ShowOverlay(/*focus=*/true, top_rect);
  } else if (multitask_ && multitask_->WantsTopOverlay()) {
    // The split drop preview: shown over the page without taking focus from the
    // sidebar's drag.
    shell_->ShowOverlay(/*focus=*/false);
  } else {
    shell_->HideOverlay();
  }
}

void CluWindowState::ShowToast(const std::string& text,
                               const std::optional<std::string>& action_command,
                               base::TimeDelta duration) {
  ToastSnapshot toast;
  toast.id = NewId();
  base::TruncateUTF8ToByteSize(text, 200, &toast.text);
  if (action_command) {
    toast.action_label =
        *action_command == kShareToastAction ? "Share" : "Undo";
    toast.action_command = *action_command;
  }
  toast.until = NowMs() + duration.InMillisecondsF();
  // A new toast replaces the one showing.
  toasts_.push_back(std::move(toast));
  while (toasts_.size() > kMaxToasts) {
    toasts_.erase(toasts_.begin());
  }
  UpdateToastSurface();
}

void CluWindowState::ExpireToasts() {
  const double now = NowMs();
  std::erase_if(toasts_,
                [&](const ToastSnapshot& toast) { return toast.until <= now; });
  UpdateToastSurface();
}

void CluWindowState::UpdateToastSurface() {
  toast_timer_.Stop();
  if (toasts_.empty()) {
    toast_instance_id_.clear();
    shell_->HidePassive(kToastSlot);
    MarkDirty();
    return;
  }
  if (toast_instance_id_.empty()) {
    toast_instance_id_ = NewId();
  }
  double next = toasts_.front().until;
  for (const ToastSnapshot& toast : toasts_) {
    next = std::min(next, toast.until);
  }
  toast_timer_.Start(
      FROM_HERE, base::Milliseconds(std::max(1.0, next - NowMs())),
      base::BindOnce(&CluWindowState::ExpireToasts, base::Unretained(this)));
  MarkDirty();
  Flush();
  shell_->ShowPassive(kToastSlot,
                      ToastRect(shell_->layout().page_rect, toasts_.size()));
}

void CluWindowState::HideHoverNow() {
  hover_close_timer_.Stop();
  calendar_card_timer_.Stop();
  calendar_card_live_.clear();
  shell_->HideLivePreview();
  if (hover_surface_) {
    hover_surface_.reset();
    hover_row_id_.clear();
    folder_peek_held_ = false;
    mail_card_held_ = false;
    shell_->HidePassive(kHoverSlot);
    MarkDirty();
    if (sidebar_peek_) {
      sidebar_peek_->SetHoverCard(false);
    }
  }
}

void CluWindowState::Hover(const std::optional<std::string>& row_id,
                           const std::optional<gfx::Rect>& anchor,
                           bool fade) {
  // The pointer left the tile for the Gmail card it opened, which holds it open (HoldHover).
  if (!row_id && fade && mail_card_held_ && hover_surface_ &&
      hover_surface_->surface == "tab-hover" && !command_ &&
      prompts_.empty()) {
    return;
  }
  // The pointer leaving a sidebar row leaves the find bar's Ask this page row alone.
  if (!row_id && AskRowOpen()) {
    return;
  }
  // A newer hover or the pointer leaving drops the card a Gmail row was waiting to open.
  gmail_wait_row_id_.clear();
  // A window a cross-profile switch hid opens no card (a row's hover timer that ran out after the switch).
  if (!row_id || !anchor || command_ || !prompts_.empty() ||
      hidden_by_switch_) {
    // The pointer leaving the row fades the title pill out over kHoverCardOut: it stays marked closing for the
    // overlay's fade, then goes. A preview or mail card, a closing one, and a command bar or prompt opening hide it
    // at once.
    const std::string* kind =
        hover_surface_ ? hover_surface_->props.FindString("kind") : nullptr;
    if (fade && hover_surface_ && hover_surface_->surface == "tab-hover" &&
        !hover_close_timer_.IsRunning() && !command_ && prompts_.empty() &&
        !(kind && *kind == "preview")) {
      hover_surface_->props.Set("closing", true);
      hover_row_id_.clear();
      MarkDirty();
      hover_close_timer_.Start(FROM_HERE, kHoverCardOut,
                               base::BindOnce(&CluWindowState::HideHoverNow,
                                              base::Unretained(this)));
      return;
    }
    HideHoverNow();
    return;
  }
  hover_close_timer_.Stop();
  HoverCardInput input;
  content::WebContents* contents = nullptr;
  // The mail and day cards read the account with the profile's own cookies, which a row in a container is not signed
  // in with: its card is the plain one.
  bool in_container = false;
  if (CluModelService* m = model()) {
    const TabNode* node = m->tree().Get(*row_id);
    if (!node || !node->is_tab()) {
      Hover(std::nullopt, std::nullopt);
      return;
    }
    contents = m->FindContents(*row_id);
    in_container = !node->container_id.empty();
    input.title = node->title;
    input.title_override = node->title_override.value_or(std::string());
    input.url = node->url;
    input.pinned_url = DisplayUrl(node->pinned_url.value_or(std::string()));
    input.off_pinned = IsOffPinned(
        contents ? PageUrl(contents) : node->url, node->pinned_url);
    input.muted = node->muted;
    input.lifecycle = contents ? "live" : "unloaded";
  } else if (tabs::TabInterface* tab = FindTab(*row_id)) {
    contents = tab->GetContents();
    input.title = base::UTF16ToUTF8(contents->GetTitle());
    input.url = contents->GetVisibleURL().spec();
    input.muted = contents->IsAudioMuted();
  } else {
    Hover(std::nullopt, std::nullopt);
    return;
  }
  if (contents) {
    input.url = PageUrl(contents);
    input.title = base::UTF16ToUTF8(contents->GetTitle());
    input.audible = contents->IsCurrentlyAudible();
    if (contents->WasDiscarded()) {
      input.lifecycle = "unloaded";
    }
  }
  // A Gmail page's live title count, the same one the row's tile dot reads, whether or not its feed can be read.
  if (const GURL page(input.url);
      page.SchemeIsHTTPOrHTTPS() && PreviewSite(page.host()) == "Gmail") {
    const GmailTitleSeen title = SeeGmailTitle(*row_id, contents);
    input.title_unread = title.count;
    input.title_at = title.at;
  }
  // A Gmail row's card is drawn from its account's unread mail, read from the account's feed with the row's
  // own profile and cookies (the Gmail page is never loaded). Until the first answer nothing shows, so the card never
  // shows a guess and then changes kind; a fresh answer shows at once, and a stale one is no answer: the card waits
  // for the new read rather than show a count or messages the account may no longer have.
  if (const std::optional<GURL> feed =
          in_container ? std::nullopt : GmailFeedUrl(input.url)) {
    content::BrowserContext* context =
        contents ? contents->GetBrowserContext() : profile();
    const CluGmailFeed::Result* result = gmail_feed_.Find(context, *feed);
    // The row's open card after a failed read (OnGmailFeed()) draws from the live title now: the tile's dot schedules
    // the next read (CluGmailFeed::RetryDelay), so a lost connection never turns into a read per redraw.
    // Only an open mail card drawn from a feed answer this result once gave; any other open card waits
    // for the next read as before.
    const std::string* open_kind =
        hover_surface_ ? hover_surface_->props.FindString("kind") : nullptr;
    const std::string* open_source =
        hover_surface_ ? hover_surface_->props.FindString("mailSource")
                       : nullptr;
    const bool open_after_failure =
        result && !result->ok && result->had_answer && hover_surface_ &&
        hover_row_id_ == *row_id && open_kind && *open_kind == "mail" &&
        open_source && *open_source == "feed";
    if (!result ||
        (gmail_feed_.Stale(context, *feed) && !open_after_failure)) {
      gmail_wait_row_id_ = *row_id;
      gmail_wait_anchor_ = *anchor;
      gmail_feed_.Fetch(context, *feed,
                        base::BindOnce(&CluWindowState::OnGmailFeed,
                                       weak_ptr_factory_.GetWeakPtr(),
                                       *row_id));
      // Another row's card closes now; this one opens when the feed answers.
      if (hover_surface_ && hover_row_id_ != *row_id) {
        HideHoverNow();
      }
      return;
    }
    // A card that opens on a failed answer, however young, reads the feed again now instead of waiting
    // out the tile's retry, and fills in with the mail when the read answers (OnGmailFeed()). It shows the title's
    // count meanwhile; with no count it opens with the answer, as a card with no answer does.
    if (GmailHoverRereads(result->ok,
                          hover_surface_ && hover_row_id_ == *row_id,
                          gmail_hover_answered_)) {
      gmail_wait_row_id_ = *row_id;
      gmail_wait_anchor_ = *anchor;
      gmail_feed_.Fetch(context, *feed,
                        base::BindOnce(&CluWindowState::OnGmailFeed,
                                       weak_ptr_factory_.GetWeakPtr(),
                                       *row_id),
                        CluGmailFeed::ReadFor::kHoverRetry);
      if (!input.title_unread || *input.title_unread <= 0) {
        if (hover_surface_) {
          HideHoverNow();
        }
        return;
      }
    }
    // The open card's redraws after a failed read (a title change, a tab change) keep its last good mail
    // unless the live title count moved off it, the rule OnGmailFeed() follows.
    const bool keep_after_failure =
        open_after_failure &&
        (!input.title_unread ||
         *input.title_unread == std::max(result->unread.count, 0));
    if (const GmailUnread* mail = GmailAnswer(
            context, *feed, input.url, input.title, keep_after_failure)) {
      input.mail = *mail;
      input.mail_at = result->at;
    }
    // The live title changed after the feed answered and disagrees: the card shows the title's count now and redraws
    // when the feed answers again.
    if (GmailUnreadShown(input.mail ? std::optional<int>(input.mail->count)
                                    : std::nullopt,
                         input.mail_at, input.title_unread, input.title_at)
            .ask_feed &&
        result->at < input.title_at) {
      gmail_wait_row_id_ = *row_id;
      gmail_wait_anchor_ = *anchor;
      gmail_feed_.Fetch(context, *feed,
                        base::BindOnce(&CluWindowState::OnGmailFeed,
                                       weak_ptr_factory_.GetWeakPtr(),
                                       *row_id));
    }
  }
  // A Calendar row's card is Rio's own day view of its account's events for today, read on the account's
  // hidden day page; until an answer counts it is the plain card (icon and title), from the first frame of the first
  // hover, never a bare frame.
  const std::string live =
      in_container ? std::string() : LivePreviewUrl(input.url);
  content::BrowserContext* live_context =
      contents ? contents->GetBrowserContext() : profile();
  const base::DictValue* open_props =
      hover_surface_ && hover_surface_->surface == "tab-hover" &&
              hover_row_id_ == *row_id
          ? &hover_surface_->props
          : nullptr;
  // An account whose day page Google sent elsewhere (signed out, cookies cleared, redirected) forgets
  // the day it knew, so its card is plain until the page answers again. Offline keeps it (an error page may pass).
  if (!live.empty() && shell_->LivePreviewPageElsewhere(live_context, live)) {
    calendar_days_.Forget(LivePreviewPageKey(live));
  }
  if (!live.empty()) {
    if (const std::vector<CalendarDayEvent>* day =
            calendar_days_.Find(LivePreviewPageKey(live), base::Time::Now())) {
      input.day_events = *day;
    }
  }
  // The card shows Rio's own pages as rio:// URLs, as the URL pill does.
  input.url = DisplayUrl(input.url);
  const HoverCardModel card = BuildHoverCard(input);
  const gfx::Rect rect =
      HoverCardRect(shell_->layout().content_size, *anchor, card);
  base::ListValue chips;
  for (const std::string& chip : card.chips) {
    chips.Append(chip);
  }
  base::ListValue mail_items;
  for (const GmailUnreadItem& item : card.mail_items) {
    mail_items.Append(base::DictValue()
                          .Set("author", item.author)
                          .Set("title", item.title)
                          .Set("issued", item.issued)
                          .Set("url", item.url));
  }
  OverlaySurfaceSnapshot surface;
  surface.instance_id =
      hover_surface_ ? hover_surface_->instance_id : NewId();
  surface.surface = "tab-hover";
  surface.layer = "passive";
  surface.modality = "passive";
  surface.focus = false;
  surface.slot = kHoverSlot;
  surface.rect = rect;
  // With the sidebar hidden the rows are the hover peek's: the card is its child and holds it open.
  if (sidebar_peek_ && sidebar_peek_->is_open()) {
    surface.opened_from = sidebar_peek_->instance_id();
  }
  surface.props = base::DictValue()
                      .Set("tabId", *row_id)
                      .Set("title", card.title)
                      .Set("titleLines", card.title_lines)
                      .Set("location", card.location)
                      .Set("pinned", card.pinned.empty()
                                         ? base::Value()
                                         : base::Value(card.pinned))
                      .Set("chips", std::move(chips))
                      .Set("width", card.width)
                      .Set("height", card.height)
                      .Set("kind", card.kind)
                      .Set("unread", card.unread)
                      .Set("site", card.site.empty() ? base::Value()
                                                     : base::Value(card.site));
  if (card.kind == "mail") {
    surface.props.Set("mailSource", card.mail_source);
    surface.props.Set("mailItems", std::move(mail_items));
  }
  if (card.icon) {
    surface.props.Set("icon", true);
  }
  if (card.kind == "preview") {
    base::ListValue events;
    for (const CalendarDayEvent& event : card.day_events) {
      events.Append(base::DictValue()
                        .Set("start", event.start)
                        .Set("end", event.end)
                        .Set("title", event.title)
                        .Set("allDay", event.all_day));
    }
    surface.props.Set("events", std::move(events));
    if (const std::optional<int> offset =
            calendar_days_.ZoneOffset(LivePreviewPageKey(live))) {
      surface.props.Set("nowOffset", *offset);
    }
  }
  // The plain card turning into the day view changes in place: the day view does not grow in. It stays grown
  // through the open card's redraws.
  const bool grown =
      card.kind == "preview" && open_props &&
      (open_props->FindBool("icon").value_or(false) ||
       open_props->FindBool("grown").value_or(false));
  if (grown) {
    surface.props.Set("grown", true);
  }
  // A Calendar card gets its account's day page ready when it opens (built, loaded again on a new day or after a failed
  // load, checked again, or kept), not on a redraw of an open card (OnLivePreviewChange()), so a page that just gave up
  // is not loaded again at once.
  const bool was_open = hover_surface_ && hover_row_id_ == *row_id;
  const bool from_peek = surface.opened_from.has_value();
  // The card only shows a title: a click where it is, or where it just was, reaches the row under it. Gmail's message
  // list takes the pointer inside its own rect: its rows highlight and open their message.
  const bool mail_list = card.kind == "mail" && !card.mail_items.empty();
  // An open card that grows (the plain card turning into the day view) gets its bigger view before its
  // new props are published, so the overlay never paints the day view clipped to the plain card's height.
  if (was_open && hover_surface_->rect &&
      (rect.width() > hover_surface_->rect->width() ||
       rect.height() > hover_surface_->rect->height())) {
    shell_->ShowPassive(kHoverSlot, rect, /*click_through=*/!mail_list);
  }
  if (hover_row_id_ != *row_id) {
    mail_card_held_ = false;
  }
  hover_surface_ = std::move(surface);
  hover_row_id_ = *row_id;
  hover_anchor_ = *anchor;
  MarkDirty();
  if (from_peek) {
    sidebar_peek_->SetHoverCard(true);
  }
  Flush();
  // The publish may have closed the peek (a newer surface was waiting), and the peek's card with it.
  if (!hover_surface_) {
    shell_->HideLivePreview();
    return;
  }
  shell_->ShowPassive(kHoverSlot, rect, /*click_through=*/!mail_list);
  // No page ever shows in the card. A Calendar card reads its account's day page, its own hidden page in
  // the tab's profile (so the tab's sign-in applies); the tab itself is never navigated, reloaded or woken. An asleep
  // row has no page; its rows are this window's profile's (model()), so the day page loads there.
  shell_->HideLivePreview();
  const bool calendar = !live.empty() && (card.kind == "preview" || card.icon);
  calendar_card_live_ = calendar ? live : std::string();
  calendar_card_timer_.Stop();
  if (!calendar) {
    return;
  }
  if (!was_open) {
    shell_->PrepareLivePreview(live_context, GURL(live),
                               LivePreviewCardViewport(live));
  }
  ReadCalendarDay(live_context, live, kCalendarCardReread);
  calendar_card_timer_.Start(
      FROM_HERE, kCalendarCardReread,
      base::BindOnce(&CluWindowState::ReadOpenCalendarCard,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CluWindowState::ReadOpenCalendarCard() {
  if (calendar_card_live_.empty() || !hover_surface_ ||
      hover_surface_->surface != "tab-hover" || hover_row_id_.empty()) {
    return;
  }
  // The card's rows are this window's profile's, as Hover() reads them: a row's tab is in it too.
  ReadCalendarDay(profile(), calendar_card_live_, kCalendarCardReread);
  calendar_card_timer_.Start(
      FROM_HERE, kCalendarCardReread,
      base::BindOnce(&CluWindowState::ReadOpenCalendarCard,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CluWindowState::ReadCalendarDay(content::BrowserContext* context,
                                     const std::string& live_url,
                                     base::TimeDelta every) {
  bool grid = false;
  content::WebContents* page =
      shell_->DrawnLivePreviewPage(context, live_url, &grid);
  if (!page) {
    return;
  }
  const std::string key = LivePreviewPageKey(live_url);
  const int64_t document = page->GetPrimaryMainFrame()->GetNavigationId();
  const base::TimeTicks now = base::TimeTicks::Now();
  // A new document is read at once; the same one again after `every`, which also keeps a read on its way from being
  // asked twice (an answer that never comes, the page gone, only delays the next read).
  if (const auto it = calendar_day_read_at_.find(key);
      it != calendar_day_read_at_.end() && it->second.first == document &&
      now - it->second.second < every) {
    return;
  }
  calendar_day_read_at_[key] = std::make_pair(document, now);
  page->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      kCalendarDayEventsScript,
      base::BindOnce(&CluWindowState::OnCalendarDayEvents,
                     weak_ptr_factory_.GetWeakPtr(), key, document, grid,
                     base::Time::Now().LocalMidnight()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluWindowState::OnCalendarDayEvents(const std::string& key,
                                         int64_t page,
                                         bool grid,
                                         base::Time asked_on,
                                         base::Value value) {
  // A read sent before midnight that answers after it is yesterday's day, never today's.
  const base::Time now = base::Time::Now();
  if (now.LocalMidnight() != asked_on) {
    return;
  }
  // Anything but the script's answer (a page that broke it, junk) is no answer: the card keeps what it showed.
  const base::DictValue* answer = value.GetIfDict();
  // A page showing another day than the account's today (it loaded before the account's midnight, or
  // every chip on it was another day's) gives no day: it loads again, and the card keeps what it showed meanwhile.
  if (answer && answer->FindBool("stale").value_or(false)) {
    shell_->ReloadStaleLivePreview(key, page);
    return;
  }
  const base::Value* list = answer ? answer->Find("events") : nullptr;
  std::optional<std::vector<CalendarDayEvent>> events =
      list ? ParseCalendarDay(*list) : std::nullopt;
  if (!events) {
    return;
  }
  // The account's zone, which the card's hour rows and now line follow.
  const std::optional<int> offset =
      ParseCalendarZoneOffset(answer->Find("offset"));
  const bool zone_moved = calendar_days_.ZoneOffset(key) != offset;
  calendar_days_.SetZoneOffset(key, offset);
  if (!calendar_days_.OnAnswer(key, page, grid, now, std::move(*events)) &&
      !zone_moved) {
    return;
  }
  OnLivePreviewChange();
}

void CluWindowState::OnLivePreviewChange() {
  MarkDirty();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<CluWindowState> state) {
                       if (!state || !state->hover_surface_ ||
                           state->hover_surface_->surface != "tab-hover" ||
                           state->hover_row_id_.empty()) {
                         return;
                       }
                       const base::DictValue& props =
                           state->hover_surface_->props;
                       const std::string* kind = props.FindString("kind");
                       if (props.FindBool("icon").value_or(false) ||
                           (kind && *kind == "preview")) {
                         state->Hover(std::string(state->hover_row_id_),
                                      state->hover_anchor_);
                       }
                     },
                     weak_ptr_factory_.GetWeakPtr()));
}

void CluWindowState::HoldHover(const std::string& row_id, bool held) {
  if (!hover_surface_ || hover_surface_->surface != "tab-hover" ||
      hover_row_id_.empty() || hover_row_id_ != row_id) {
    return;
  }
  mail_card_held_ = held;
  if (!held) {
    Hover(std::nullopt, std::nullopt, /*fade=*/true);
  }
}

void CluWindowState::HoverCardGrowing(const std::string& row_id) {
  if (!hover_surface_ || hover_surface_->surface != "tab-hover" ||
      hover_row_id_.empty() || hover_row_id_ != row_id) {
    return;
  }
  shell_->OnLivePreviewCardGrow();
}

bool CluWindowState::OpenMail(const std::string& row_id,
                              const std::string& url) {
  // Only a Gmail page, and only into a Gmail row: the card's links come from the feed, never from the page.
  const GURL target(url);
  if (!target.is_valid() || !target.SchemeIs(url::kHttpsScheme) ||
      target.host() != "mail.google.com") {
    return false;
  }
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node || !node->is_tab()) {
    return false;
  }
  content::WebContents* contents = m->FindContents(row_id);
  if (!GmailFeedUrl(contents ? PageUrl(contents) : node->url)) {
    return false;
  }
  HideHoverNow();
  if (contents) {
    // A live or discarded page loads the message in place; a discarded one wakes with it.
    content::NavigationController::LoadURLParams params(target);
    params.transition_type = ui::PAGE_TRANSITION_LINK;
    contents->GetController().LoadURLWithParams(params);
  } else {
    // An asleep row has no page: it wakes on the message when it activates (LoadRowPage), with the message as a new
    // entry on top of its saved history, so Back returns to where the row was. A pending reopen would wake it on its
    // old page instead, so it goes, and its history is the one the message lands on.
    TabNode* asleep = m->mutable_tree().Mutable(row_id);
    std::optional<std::string> history = asleep->nav_state;
    if (auto reopen = m->TakeReopenOverride(row_id)) {
      history = std::move(reopen->second);
    }
    asleep->url = target.spec();
    asleep->nav_state =
        history ? PushNavEntry(*history, target.spec()) : std::nullopt;
    m->Commit();
  }
  return ActivateRow(row_id);
}

int CluWindowState::GmailFeedMissesForTesting(const GURL& feed) {
  const CluGmailFeed::Result* result = gmail_feed_.Find(profile(), feed);
  return result ? result->misses : 0;
}

void CluWindowState::OnGmailFeed(const std::string& row_id) {
  MarkDirty();
  // The card this row waits for opens with the answer to the read it asked for, ok or not, and asks for no other.
  if (!row_id.empty() && row_id == gmail_wait_row_id_) {
    const base::AutoReset<bool> answered(&gmail_hover_answered_, true);
    Hover(row_id, gmail_wait_anchor_);
    return;
  }
  // Any other read (the minute's refresh, a tile's retry, a title whose count changed, another row on the
  // account) redraws the open Gmail card with the new answer, so the card follows new mail while it is open. A card
  // another row is waiting to open is left to that row's own read.
  if (!hover_surface_ || hover_surface_->surface != "tab-hover" ||
      hover_row_id_.empty() || !gmail_wait_row_id_.empty() ||
      hover_surface_->props.FindBool("closing").value_or(false)) {
    return;
  }
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(hover_row_id_) : nullptr;
  content::WebContents* contents = nullptr;
  if (m) {
    contents = node ? m->FindContents(hover_row_id_) : nullptr;
  } else if (tabs::TabInterface* tab = FindTab(hover_row_id_)) {
    contents = tab->GetContents();
  }
  const std::optional<GURL> feed = GmailFeedUrl(
      contents ? PageUrl(contents) : node ? node->url : std::string());
  const CluGmailFeed::Result* result =
      feed ? gmail_feed_.Find(
                 contents ? contents->GetBrowserContext() : profile(), *feed)
           : nullptr;
  // A failed read (no connection, a sign-in redirect) keeps the open card's last good mail rather than
  // turn it into the title-count card under the pointer, while the live title still agrees with that mail. A title
  // count that moved off it (new mail) shows on the card as on the tile's dot (GmailUnreadShown).
  const std::optional<int> title =
      result && !result->ok ? SeeGmailTitle(hover_row_id_, contents).count
                            : std::nullopt;
  const std::string* kind = hover_surface_->props.FindString("kind");
  if (GmailAnswerRedrawsCard(
          kind && *kind == "mail", result != nullptr, result && result->ok,
          result && result->had_answer,
          result && title && *title != std::max(result->unread.count, 0))) {
    Hover(std::string(hover_row_id_), hover_anchor_);
  }
}

const GmailUnread* CluWindowState::GmailAnswer(content::BrowserContext* context,
                                               const GURL& feed,
                                               std::string_view url,
                                               std::string_view title,
                                               bool keep_after_failure) const {
  const CluGmailFeed::Result* result = gmail_feed_.Find(context, feed);
  if (!result ||
      (!result->ok && (!keep_after_failure || !result->had_answer))) {
    return nullptr;
  }
  // /mail/u/N/ is whoever is account N now: an answer for another address than the row's is no answer.
  const std::optional<std::string> account = GmailRowAccount(url, title);
  if (!result->unread.account.empty() && account &&
      *account != result->unread.account) {
    return nullptr;
  }
  return &result->unread;
}

CluWindowState::GmailTitleSeen CluWindowState::SeeGmailTitle(
    const std::string& row_id,
    content::WebContents* contents) {
  if (!contents || contents->WasDiscarded()) {
    gmail_titles_.erase(row_id);
    return GmailTitleSeen();
  }
  // The last inbox count stands while the page lives on the same account, through a message, search or settings view
  // and a title in another form, and its time moves only when the count changes. A page that names another address
  // than the count was read on drops it, and so does another account selector when either page names no address.
  const std::string url = PageUrl(contents);
  const std::string title = base::UTF16ToUTF8(contents->GetTitle());
  const std::optional<int> count = GmailTitleUnread(url, title);
  const std::optional<std::string> address = GmailRowAccount(url, title);
  const std::optional<std::string> selector = GoogleAccount(GURL(url));
  auto it = gmail_titles_.find(row_id);
  if (it != gmail_titles_.end() &&
      (address && it->second.address
           ? *address != *it->second.address
           : selector && it->second.selector &&
                 *selector != *it->second.selector)) {
    gmail_titles_.erase(it);
    it = gmail_titles_.end();
  }
  if (!count) {
    return it == gmail_titles_.end() ? GmailTitleSeen() : it->second;
  }
  if (it == gmail_titles_.end()) {
    return gmail_titles_
        .emplace(row_id, GmailTitleSeen{count, base::TimeTicks::Now(), address,
                                        selector})
        .first->second;
  }
  if (it->second.count != count) {
    it->second.count = count;
    it->second.at = base::TimeTicks::Now();
  }
  it->second.address = address;
  it->second.selector = selector;
  return it->second;
}

void CluWindowState::Tooltip(const std::string& label,
                             const std::string& chip,
                             const std::string& detail,
                             std::vector<std::string> keys,
                             const std::optional<gfx::Rect>& rect,
                             bool above,
                             bool closing) {
  constexpr char kTooltipSurface[] = "tooltip";
  // A hover card fading out gives the slot up at once, so the pill neither waits for it nor goes with it.
  if (hover_close_timer_.IsRunning()) {
    HideHoverNow();
  }
  const bool open =
      hover_surface_ && hover_surface_->surface == kTooltipSurface;
  // A tab's hover card or a folder popover keeps the slot: the pointer is on a row, not on a button.
  if (hover_surface_ && !open) {
    return;
  }
  // A command took the pill away (DispatchCommand()); the frame's late fade must not bring it back.
  if (closing && !open) {
    return;
  }
  // The pill stays inside the window, as the frame placed it.
  gfx::Rect at = rect.value_or(gfx::Rect());
  at.AdjustToFit(gfx::Rect(shell_->layout().content_size));
  if (label.empty() || at.IsEmpty() || command_ || !prompts_.empty()) {
    if (open) {
      Hover(std::nullopt, std::nullopt);
    }
    return;
  }
  base::ListValue caps;
  for (std::string& key : keys) {
    caps.Append(std::move(key));
  }
  OverlaySurfaceSnapshot surface;
  surface.instance_id = open ? hover_surface_->instance_id : NewId();
  surface.surface = kTooltipSurface;
  surface.layer = "passive";
  surface.modality = "passive";
  surface.focus = false;
  surface.slot = kHoverSlot;
  surface.rect = at;
  surface.props = base::DictValue()
                      .Set("label", label)
                      .Set("keys", std::move(caps))
                      .Set("chip", chip)
                      .Set("detail", detail)
                      .Set("above", above)
                      .Set("closing", closing);
  hover_surface_ = std::move(surface);
  hover_row_id_.clear();
  MarkDirty();
  Flush();
  if (!hover_surface_) {
    return;
  }
  // A tooltip takes no clicks: the button under it gets them.
  shell_->ShowPassive(kHoverSlot, at, /*click_through=*/true);
}

bool CluWindowState::FolderPeek(const std::optional<std::string>& folder_id,
                                const std::optional<gfx::Rect>& rect,
                                std::optional<bool> held) {
  constexpr char kFolderPeekSurface[] = "folder-peek";
  // A hover card fading out gives the slot up at once, so its timer never hides the popover.
  if (hover_close_timer_.IsRunning()) {
    HideHoverNow();
  }
  const bool open = hover_surface_ && hover_surface_->surface == kFolderPeekSurface;
  if (!folder_id) {
    if (open && !folder_peek_held_) {
      Hover(std::nullopt, std::nullopt);
    }
    return true;
  }
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(*folder_id) : nullptr;
  if (!node || !node->is_folder()) {
    return false;
  }
  if (held) {
    if (open && hover_row_id_ == *folder_id) {
      folder_peek_held_ = *held;
      if (!*held) {
        Hover(std::nullopt, std::nullopt);
      }
    }
    return true;
  }
  if (!rect || command_ || !prompts_.empty()) {
    return true;
  }
  // The frame computed the popover beside its sidebar; keep it inside the window.
  gfx::Rect bounds = *rect;
  bounds.Intersect(gfx::Rect(shell_->layout().content_size));
  if (bounds.IsEmpty()) {
    return true;
  }
  // Another folder's popover is a new instance, so its search and highlight start fresh.
  OverlaySurfaceSnapshot surface;
  surface.instance_id = open && hover_row_id_ == *folder_id
                            ? hover_surface_->instance_id
                            : NewId();
  surface.surface = kFolderPeekSurface;
  surface.layer = "passive";
  surface.modality = "passive";
  // Its search field takes typing at once.
  surface.focus = true;
  surface.slot = kHoverSlot;
  surface.rect = bounds;
  surface.props = base::DictValue().Set("folderId", *folder_id);
  hover_surface_ = std::move(surface);
  hover_row_id_ = *folder_id;
  folder_peek_held_ = false;
  MarkDirty();
  Flush();
  if (!hover_surface_) {
    return true;
  }
  shell_->ShowPassive(kHoverSlot, bounds, /*click_through=*/false,
                      /*focus=*/true);
  return true;
}

std::vector<OverlaySurfaceSnapshot> CluWindowState::Surfaces() {
  std::vector<OverlaySurfaceSnapshot> surfaces;
  if (command_) {
    OverlaySurfaceSnapshot surface;
    surface.instance_id = command_instance_id_;
    surface.surface = "command";
    surface.props.Set("sessionId", command_->session_id);
    if (command_in_notch_) {
      surface.props.Set("host", "notch");
    }
    surfaces.push_back(std::move(surface));
  }
  for (const OverlaySurfaceSnapshot& prompt : prompts_) {
    surfaces.push_back(prompt);
  }
  if (!toasts_.empty()) {
    OverlaySurfaceSnapshot surface;
    surface.instance_id = toast_instance_id_;
    surface.surface = "toast";
    surface.layer = "passive";
    surface.modality = "passive";
    surface.focus = false;
    surface.slot = kToastSlot;
    surface.rect = ToastRect(shell_->layout().page_rect, toasts_.size());
    surfaces.push_back(std::move(surface));
  }
  if (switcher_surface_) {
    surfaces.push_back(*switcher_surface_);
  }
  if (hover_surface_) {
    surfaces.push_back(*hover_surface_);
  }
  if (multitask_) {
    multitask_->AddSurfaces(surfaces);
  }
  if (sidebar_peek_) {
    sidebar_peek_->AddSurface(surfaces);
  }
  return surfaces;
}

// Switcher -------------------------------------------------------------------------------------------

namespace {

const SplitRow* SplitOfRow(const CluModelService& m, const std::string& id) {
  const TabNode* node = m.tree().Get(id);
  if (!node || !node->split_id) {
    return nullptr;
  }
  const auto it = m.splits().find(*node->split_id);
  return it == m.splits().end() ? nullptr : &it->second;
}

}  // namespace

std::vector<std::string> CluWindowState::RecentTabs() {
  std::vector<std::string> recent;
  // A split counts once, as the pane used last.
  std::set<std::string> splits;
  for (const std::string& id : mru_.list()) {
    // A recent tab that left the tree (or, without a model, the strip) is not offered.
    if (CluModelService* m = model()) {
      const TabNode* node = m->tree().Get(id);
      if (!node || !node->is_tab() || m->pending_clear().contains(id)) {
        continue;
      }
      const SplitRow* split = SplitOfRow(*m, id);
      if (!split || splits.insert(split->id).second) {
        recent.push_back(id);
      }
    } else if (FindTab(id)) {
      recent.push_back(id);
    }
  }
  return recent;
}

std::string CluWindowState::CurrentTabId() {
  return ActiveRowId();
}

base::DictValue CluWindowState::SwitcherCard(const std::string& row_id) {
  std::string title;
  std::string url;
  std::optional<std::string> favicon;
  if (CluModelService* m = model()) {
    if (const TabNode* node = m->tree().Get(row_id)) {
      title = node->title_override.value_or(node->title);
      url = node->url;
    }
    if (content::WebContents* contents = m->FindContents(row_id)) {
      title = base::UTF16ToUTF8(contents->GetTitle());
      url = PageUrl(contents);
      favicon = PageFaviconUrl(contents);
    }
  } else if (tabs::TabInterface* tab = FindTab(row_id)) {
    title = base::UTF16ToUTF8(tab->GetContents()->GetTitle());
    url = tab->GetContents()->GetVisibleURL().spec();
    favicon = PageFaviconUrl(tab->GetContents());
  }
  if (!favicon) {
    favicon = FaviconUrlFor(GURL(url));
  }
  const std::optional<std::string> thumb =
      thumbnails_->DataUrl(FindTab(row_id));
  return base::DictValue()
      .Set("tabId", row_id)
      .Set("title", CappedText(title, 300))
      .Set("host", DisplayHost(url))
      .Set("favicon", favicon ? base::Value(*favicon) : base::Value())
      .Set("thumb", thumb ? base::Value(*thumb) : base::Value());
}

void CluWindowState::ShowSwitcher(const SwitcherView& view) {
  CluModelService* m = model();
  base::ListValue cards;
  for (const std::string& id : view.tab_ids) {
    base::DictValue card = SwitcherCard(id);
    // A split is one card with its panes as they stand on screen.
    if (const SplitRow* split = m ? SplitOfRow(*m, id) : nullptr) {
      const std::vector<double> shares =
          split->tab_ids.size() == 2
              ? std::vector<double>{split->ratio, 1 - split->ratio}
              : PaneShares(split->sizes, split->tab_ids.size());
      base::ListValue panes;
      for (size_t i = 0; i < split->tab_ids.size(); ++i) {
        panes.Append(SwitcherCard(split->tab_ids[i]).Set("share", shares[i]));
      }
      card.Set("panes", std::move(panes));
      card.Set("dir", split->dir == SplitDir::kRow ? "row" : "col");
    }
    cards.Append(std::move(card));
  }
  const gfx::Rect rect =
      SwitcherRect(shell_->layout().content_size, view.tab_ids.size());
  OverlaySurfaceSnapshot surface;
  surface.instance_id =
      switcher_surface_ ? switcher_surface_->instance_id : NewId();
  surface.surface = "tab-switcher";
  surface.layer = "passive";
  surface.modality = "passive";
  surface.focus = false;
  surface.slot = kSwitcherSlot;
  surface.rect = rect;
  surface.props = base::DictValue()
                      .Set("cards", std::move(cards))
                      .Set("selected", view.selected);
  switcher_surface_ = std::move(surface);
  MarkDirty();
  Flush();
  shell_->ShowPassive(kSwitcherSlot, rect);
}

void CluWindowState::HideSwitcher() {
  switcher_surface_.reset();
  shell_->HidePassive(kSwitcherSlot);
  MarkDirty();
  UpdateEventMonitor();
}

void CluWindowState::CommitSwitch(const std::string& tab_id) {
  if (model()) {
    ActivateRow(tab_id);
  } else if (tabs::TabInterface* tab = FindTab(tab_id)) {
    ActivateTab(tab);
  }
  UpdateEventMonitor();
}

void CluWindowState::CloseTab(const std::string& tab_id) {
  CloseRowCommand(tab_id);
}

void CluWindowState::OnEvent(const ui::Event& event) {
  if (event.type() == ui::EventType::kMousePressed) {
    // A press on the page beside the tweak editor. The editor's window is key, and AppKit would spend a press on
    // another window making that window key; the browser window becomes key first, so the press reaches the page.
    // The editor stays open.
    views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
        browser_->GetWindow()->GetNativeWindow());
    if (widget && !widget->IsActive() && TopOverlayRect()) {
      widget->Activate();
    }
    return;
  }
}

bool CluWindowState::OnSwitcherKey(const ui::KeyEvent& key) {
  if (!switcher_->active()) {
    return false;
  }
  bool taken = true;
  switch (SwitcherKeyFor(key)) {
    case SwitcherKey::kForward:
      switcher_->Move(1);
      break;
    case SwitcherKey::kBack:
      switcher_->Move(-1);
      break;
    case SwitcherKey::kCommit:
      switcher_->ControlReleased();
      break;
    case SwitcherKey::kCancel:
      switcher_->Cancel();
      break;
    case SwitcherKey::kClose:
      switcher_->CloseSelected();
      break;
    case SwitcherKey::kNone:
      taken = IsSwitcherCloseRepeat(key);
      // The Control key going up commits; so does any key without Control held, which covers a lost key-up. A Control
      // key-down is no release: Mac redispatches the flagsChanged of a press the page left alone, so it can arrive
      // after the Tab that started the session.
      if ((key.type() == ui::EventType::kKeyReleased &&
           key.key_code() == ui::VKEY_CONTROL) ||
          !key.IsControlDown()) {
        switcher_->ControlReleased();
      }
      break;
  }
  UpdateEventMonitor();
  return taken;
}

void CluWindowState::UpdateEventMonitor() {
  if (!switcher_->active()) {
    switcher_keys_.reset();
    return;
  }
  if (switcher_keys_) {
    return;
  }
  // The tab on screen has no picture of itself as it is now; the cards show after the hold.
  thumbnails_->Capture(ActiveTab());
  CluModelService* m = model();
  if (const SplitRow* split = m ? SplitOfRow(*m, ActiveRowId()) : nullptr) {
    for (const std::string& pane : split->tab_ids) {
      if (pane != ActiveRowId()) {
        thumbnails_->Capture(FindTab(pane));
      }
    }
  }
  // The whole app's keys, not only the browser window's: with the command bar open the key window is the top
  // overlay's, and the Control release must still commit. Another window becoming key ends the session (Blur).
  switcher_keys_ = std::make_unique<CluKeyTap>(base::BindRepeating(
      &CluWindowState::OnSwitcherKey, base::Unretained(this)));
}

void CluWindowState::OnShellChanged(bool urgent) {
  // The toast sits in the page card's corner and the switcher at a rect computed from the content size: after a
  // resize, full screen or a moved card they move with it, as the published state does. The hover card's anchor row
  // may have moved, so it goes.
  const bool card_moved = shell_->layout().page_rect != passive_page_rect_;
  passive_page_rect_ = shell_->layout().page_rect;
  if (card_moved && !toasts_.empty()) {
    UpdateToastSurface();
  }
  if (shell_->layout().content_size != passive_content_size_) {
    passive_content_size_ = shell_->layout().content_size;
    if (const std::optional<SwitcherView> view = switcher_->view()) {
      ShowSwitcher(*view);
    }
    Hover(std::nullopt, std::nullopt);
  }
  if (multitask_) {
    multitask_->OnShellChanged();
  }
  if (sidebar_peek_) {
    sidebar_peek_->OnShellChanged();
  }
  MarkDirty();
  // The frame WebUI starts its slide from the patch that carries the tween.
  if (urgent) {
    Flush();
  }
}

void CluWindowState::OnModelChanged() {
  // A new row or a row moved to another space: Keep no history follows the row's space (beta.spacePrivacy).
  CluSpaceHistoryGuard::ApplyToPages(browser_);
  if (group_mirror_) {
    group_mirror_->RowsChanged();
  }
  MarkDirty();
}

void CluWindowState::OnTemplateURLServiceChanged() {
  MarkDirty();
}

void CluWindowState::OnTemplateURLServiceShuttingDown() {
  engines_observation_.Reset();
}

void CluWindowState::OnActiveChanged(BrowserWindowInterface* browser) {
  if (!browser_->IsActive()) {
    // Window blur cancels the switcher; hover cards go with it, and so does the hover peek.
    switcher_->Blur();
    Hover(std::nullopt, std::nullopt);
    // A held peek took the keyboard into its own widget, which takes activation from the window: it stays.
    if (sidebar_peek_ && !sidebar_peek_->held()) {
      VLOG(1) << "clu-peek window blur";
      sidebar_peek_->Close();
    }
  } else {
    // A click on the page while the floating sidebar holds its Library. The window also counts as active while a
    // child widget has the keyboard, so the peek's own widget taking it for the hold lands here too: with the pointer
    // off the panel that closed the Library, or the peek under New Folder's rename, as it opened.
    views::Widget* peek_widget =
        shell_->passive_widget(CluWindowSidebarPeek::kPeekSlot);
    if (sidebar_peek_ && !(peek_widget && peek_widget->IsActive())) {
      sidebar_peek_->WindowActivated();
    }
    // The user may have answered macOS's default browser prompt, or changed it in System Settings, while away.
    CluDefaultBrowser::Get().Refresh();
    CluOpenAtLogin::Get().Refresh();
  }
  MarkDirty();
}

// State --------------------------------------------------------------------------------------------------------------

namespace {

// A Calendar row's page is read again every 30 s once it showed an event, every 5 s while it shows none during the
// first calendar_retry_window_ of a page (Calendar draws its events a while after the page loads), then
// every 30 s, so an empty evening or weekend never wakes the window every 5 s (CalendarReadInterval()).
constexpr size_t kMaxCalendarSubtitleLength = 32;

}  // namespace

void CluWindowState::ReadCalendarSubtitle(const std::string& row_id,
                                          content::WebContents* contents,
                                          bool drawn) {
  // A new document (another navigation, a reload) is read at once; the same document again after
  // kCalendarReadInterval. The key is the navigation that made the document, not the committed entry,
  // which a reload keeps, so a reloaded page no longer inherits the old document's answer and its spent retry window.
  const int64_t page = contents->GetPrimaryMainFrame()->GetNavigationId();
  const base::TimeTicks now = base::TimeTicks::Now();
  auto [seen, new_page] =
      calendar_page_seen_.try_emplace(row_id, std::make_pair(page, now));
  if (!new_page && seen->second.first != page) {
    seen->second = std::make_pair(page, now);
  }
  // An answer from a page the row no longer reads is dropped (CalendarLines::OnAnswer()).
  calendar_lines_.Read(row_id, page);
  CalendarReadState read;
  read.answered = calendar_lines_.Answered(row_id, page);
  read.window_over = now - seen->second.second >= calendar_retry_window_;
  read.drawn = drawn;
  const bool settled = CalendarReadSettled(read);
  const base::TimeDelta interval = CalendarReadInterval(read);
  const auto [it, first] =
      calendar_read_at_.try_emplace(row_id, std::make_pair(page, now));
  const bool due =
      first || it->second.first != page || now - it->second.second >= interval;
  // The state is drawn again when the next read is due, so the line follows the page without other changes.
  // One timer serves every Calendar row: the row that needs the soonest read sets it (a row's 5 s retry
  // is never held back by another row's 30 s read). A row read too recently is due an interval after its last read,
  // not after this snapshot, so a woken row's retry never waits up to twice its interval.
  const base::TimeDelta next =
      due ? interval : it->second.second + interval - now;
  if (!calendar_read_timer_.IsRunning() ||
      calendar_read_timer_.desired_run_time() - now > next) {
    calendar_read_timer_.Start(FROM_HERE, next,
                               base::BindOnce(&CluWindowState::MarkDirty,
                                              weak_ptr_factory_.GetWeakPtr()));
  }
  if (!due) {
    return;
  }
  it->second = std::make_pair(page, now);
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      kCalendarNextEventScript,
      base::BindOnce(&CluWindowState::OnCalendarSubtitle,
                     weak_ptr_factory_.GetWeakPtr(), row_id, page, settled),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluWindowState::OnCalendarSubtitle(const std::string& row_id,
                                        int64_t page,
                                        bool settled,
                                        base::Value value) {
  // Only the one shape the script makes; anything else (a page that broke the script, junk) clears it.
  std::string subtitle;
  if (value.is_string() &&
      value.GetString().size() <= kMaxCalendarSubtitleLength &&
      (value.GetString().starts_with("Event at ") ||
       value.GetString().starts_with("Event began "))) {
    subtitle = value.GetString();
  }
  // A page that has not drawn its events yet (a waking row's tab) keeps the line the row showed
  // until it answers one or its retry window ends (CalendarReadSettled()).
  if (calendar_lines_.OnAnswer(row_id, page, settled, std::move(subtitle))) {
    MarkDirty();
  }
}

void CluWindowState::OnCalendarDay() {
  icon_backfill_.reset();
  calendar_lines_.Clear();
  calendar_days_.Clear();
  calendar_day_read_at_.clear();
  calendar_read_at_.clear();
  calendar_page_seen_.clear();
  // The hover card's kept Calendar pages load today's page again, behind the card.
  shell_->RefreshLivePreviews();
  MarkDirty();
}

CluIconBackfill& CluWindowState::IconBackfill() {
  if (!icon_backfill_) {
    icon_backfill_ = std::make_unique<CluIconBackfill>(
        profile(), base::BindRepeating(&CluWindowState::MarkDirty,
                                       weak_ptr_factory_.GetWeakPtr()));
  }
  return *icon_backfill_;
}

TabSnapshot CluWindowState::PageSnapshot(content::WebContents* contents) {
  content::NavigationController& controller = contents->GetController();
  const GURL& url = contents->GetVisibleURL();
  TabSnapshot tab;
  tab.id = CluTabId::Get(contents);
  tab.url = StateUrl(url);
  if (content::NavigationEntry* pending = controller.GetPendingEntry()) {
    tab.pending_url = StateUrl(pending->GetURL());
  }
  tab.title = contents->GetTitle();
  tab.favicon = PageFaviconUrl(contents);
  // A Calendar tab open or asleep since an earlier day keeps that day's icon. Its row shows today's, fetched once the
  // tab's icon is another day's (DatedIconUrl()), and the tab's own
  // icon again once it is today's.
  if (content::NavigationEntry* entry = controller.GetLastCommittedEntry();
      entry && entry->GetFavicon().valid &&
      entry->GetURL().host() == "calendar.google.com") {
    if (const std::string_view version = IconBackfill().DatedVersion(
            entry->GetURL(), entry->GetFavicon().url);
        !version.empty()) {
      tab.favicon = FaviconUrlFor(entry->GetURL(), version);
    }
  }
  tab.icon_color = PageIconColor(contents);
  // The row keeps its live icon's color for when the page sleeps; until the page's own icon arrives (a woken or
  // relaunched favorite) it takes the color kept or stored for that page, never a sibling page's on the site, so the
  // ring keeps one color instead of flashing the accent or another icon's hue.
  if (tab.icon_color) {
    IconBackfill().KeepColor(contents->GetLastCommittedURL(), *tab.icon_color);
  } else {
    tab.icon_color = IconBackfill().Color(url);
  }
  tab.loading = contents->IsLoading();
  tab.progress = tab.loading ? contents->GetLoadProgress() : 0;
  tab.can_go_back = controller.CanGoBack();
  tab.can_go_forward = controller.CanGoForward();
  tab.audible = contents->IsCurrentlyAudible();
  tab.muted = contents->IsAudioMuted();
  tab.discarded = contents->WasDiscarded();
  tab.secure = url.SchemeIsCryptographic();
  if (auto* zoom = zoom::ZoomController::FromWebContents(contents)) {
    tab.zoom_factor = zoom->GetZoomPercent() / 100.0;
  }
  return tab;
}

WindowSnapshot CluWindowState::TakeSnapshot() {
  // A snapshot looks up the page of every row of the profile (FindTab, FindContents), each a search of the tab
  // strips: answer them from one pass instead. Nothing here changes a tab strip.
  std::map<std::string, raw_ptr<tabs::TabInterface>, std::less<>> tab_index;
  TabStripModel* index_strip = browser_->GetTabStripModel();
  for (int i = 0; i < index_strip->count(); ++i) {
    content::WebContents* contents = index_strip->GetWebContentsAt(i);
    if (!CluPlaceholder::Is(contents) && CluTabId::Has(contents)) {
      tab_index.try_emplace(CluTabId::Get(contents), index_strip->GetTabAtIndex(i));
    }
  }
  const base::AutoReset<raw_ptr<const std::map<
      std::string, raw_ptr<tabs::TabInterface>, std::less<>>>>
      tab_index_scope(&tab_index_, &tab_index);
  std::optional<CluModelService::ContentsIndexScope> contents_index;
  if (CluModelService* m = model()) {
    contents_index.emplace(*m);
  }

  WindowSnapshot s;
  s.version = std::string(version_info::GetVersionNumber());
  s.window_id = window_id_;
  s.profile_id = profile_id_;
  s.space_id = space_id_;
  s.space_jump = space_jump_;
  s.switch_turns = switch_turns_;
  s.page_held = page_held_;
  s.off_the_record = profile()->IsOffTheRecord();
  s.blank = is_blank();
  s.profile_name = s.off_the_record ? kPrivateSpaceName : kDefaultProfileName;
  if (swipe_) {
    s.swipe = SwipeSnapshot{.fraction = swipe_->fraction,
                            .target_space_id = swipe_->target_space_id};
  }
  s.wheel = WheelSnapshot{.phased = wheel_phased_,
                          .lifts = wheel_lifts_,
                          .touches = wheel_touches_};
  // A held floating sidebar has the keyboard in its own widget: the window still counts as focused.
  s.focused = browser_->IsActive() || (sidebar_peek_ && sidebar_peek_->held());
  // A window in another window's full screen counts as full screen too (the floating sidebar draws no window
  // buttons there); the shell's layout still follows chrome_state().
  s.fullscreen = shell_->chrome_state().fullscreen ||
                 FullScreenHostOf(views::Widget::GetWidgetForNativeWindow(
                     browser_->GetWindow()->GetNativeWindow())) != nullptr;
  s.dark = ui::NativeTheme::GetInstanceForNativeUi()->preferred_color_scheme() ==
           ui::NativeTheme::PreferredColorScheme::kDark;
  s.reduce_motion = gfx::Animation::PrefersReducedMotion();

  if (model()) {
    FillModelSnapshot(s);
  } else {
    std::map<std::string, double, std::less<>> last_active_at;
    TabStripModel* strip = browser_->GetTabStripModel();
    for (int i = 0; i < strip->count(); ++i) {
      content::WebContents* contents = strip->GetWebContentsAt(i);
      if (CluPlaceholder::Is(contents)) {
        continue;
      }
      TabSnapshot tab = PageSnapshot(contents);
      tab.title_override = CluPageName::Get(contents);
      if (const auto it = last_active_at_.find(tab.id);
          it != last_active_at_.end()) {
        tab.last_active_at = it->second;
        last_active_at.insert(*it);
      }
      s.tabs.push_back(std::move(tab));
    }
    // Closed tabs drop out of the activity map.
    last_active_at_ = std::move(last_active_at);
  }

  const std::string active = ActiveRowId();
  if (!active.empty()) {
    s.active_tab_id = active;
  }
  s.sidebar_request = sidebar_request_;
  s.chrome = shell_->chrome_state();
  s.layout = shell_->layout();
  s.anim = shell_->sidebar_anim();
  s.peeking = sidebar_peek_ && sidebar_peek_->is_open();
  s.titlebar_reveal = shell_->titlebar_reveal();
  s.titlebar_cover = shell_->titlebar_cover();
  s.command = command_;
  s.surfaces = Surfaces();
  s.top_overlay_rect = TopOverlayRect();
  s.toasts = toasts_;
  s.archive_panel = archive_panel_;
  s.search_engine_id = DefaultSearchEngine(profile()).id;
  s.update = CluUpdateService::Get().Snapshot();
  s.default_browser = std::string(CluDefaultBrowser::Get().state_name());
  s.open_at_login = std::string(CluOpenAtLogin::Get().state_name());
  s.crash_notice = CluCrashNotice::Get().Shows(profile());
  s.crash_report = CluCrashNotice::Get().report().has_value();
  s.downloads = downloads_->Facts();
  s.screenshot_arrivals = screenshots_->arrivals();
  s.agent = AgentStateSnapshot(CluAgentController::StateFor(this));
  app_state_->Fill(s);
  site_->Fill(s);
  reading_->Fill(s);
  if (multitask_) {
    multitask_->FillSnapshot(s);
  }
  return s;
}

void CluWindowState::FillModelSnapshot(WindowSnapshot& s) {
  CluModelService& m = *model_;
  const CluTabTree& tree = m.tree();
  s.has_model = true;
  s.persistent = m.persistent();
  s.recovered = m.recovered();
  s.archive_revision = m.archive_revision();
  s.archive_after_hours = m.archive_after_hours();
  const std::set<std::string>& pending = m.pending_clear();

  auto refs = [&](const std::vector<std::string>& ids) {
    std::vector<NodeRefSnapshot> out;
    for (const std::string& id : ids) {
      if (const TabNode* node = tree.Get(id)) {
        out.push_back({.folder = node->is_folder(), .id = id});
      }
    }
    return out;
  };

  auto own_lists = [&](SpaceSnapshot& space) {
    space.pinned = refs(tree.Pinned(space.id));
    for (const std::string& id : tree.Today(space.id)) {
      // A pending Clear's rows are off the list until it commits or is undone.
      if (!pending.contains(id)) {
        space.today.push_back(id);
      }
    }
    space.pinned_collapsed = tree.SpaceState(space.id).pinned_collapsed;
  };
  auto optional_id = [](std::string id) {
    return id.empty() ? std::nullopt
                      : std::optional<std::string>(std::move(id));
  };
  auto add_containers = [&](const CluModelService& model) {
    ProfileContainersSnapshot& profile = s.containers.emplace_back();
    profile.profile_id = model.profile_id();
    profile.containers = model.containers().list();
    profile.sites = model.containers().sites();
  };
  if (CluSpacesService* service = CluSpacesService::Get()) {
    // Every space across profiles, in switcher order; only this profile's spaces carry their lists.
    const CluSpaceList& list = service->list();
    for (const ProfileEntry& profile : list.profiles()) {
      s.profiles.push_back(ProfileSnapshot());
      s.profiles.back().id = profile.id;
      s.profiles.back().name = profile.name;
      s.profiles.back().is_default = profile.is_default;
      if (profile.id == m.profile_id()) {
        s.profile_name = profile.name;
      }
      if (const CluModelService* loaded = service->LoadedModel(profile.id)) {
        add_containers(*loaded);
      }
    }
    for (const SpaceEntry& entry : list.spaces()) {
      // A Focus filter with "Hide other spaces" (beta.focusFilters) leaves the other spaces out of the switcher.
      if (system::HiddenByFocus(system::ActiveFocusFilter(), entry.id, space_id_)) {
        continue;
      }
      SpaceSnapshot space;
      space.id = entry.id;
      space.name = entry.name;
      space.icon_kind = entry.icon_kind;
      space.icon_value = entry.icon_value;
      space.color = entry.color;
      space.profile_id = entry.profile_id;
      if (!entry.privacy.is_default()) {
        space.privacy = entry.privacy;
      }
      if (entry.profile_id == m.profile_id() && m.FindSpace(entry.id)) {
        own_lists(space);
      }
      if (const CluModelService* loaded =
              service->LoadedModel(entry.profile_id)) {
        space.container_id =
            optional_id(loaded->containers().SpaceDefault(entry.id));
      }
      s.spaces.push_back(std::move(space));
    }
  } else {
    add_containers(m);
    for (const SpaceRow& row : m.spaces()) {
      SpaceSnapshot space;
      space.id = row.id;
      space.name = row.name;
      space.icon_kind = row.icon_kind;
      space.icon_value = row.icon_value;
      space.color = row.color;
      own_lists(space);
      space.container_id = optional_id(m.containers().SpaceDefault(row.id));
      s.spaces.push_back(std::move(space));
    }
  }
  s.favorites = tree.Favorites();
  for (const TabGroup* group : tree.Groups()) {
    s.groups.push_back(*group);
  }

  const base::TimeTicks now = base::TimeTicks::Now();
  // The soonest a Gmail answer a row shows or re-reads goes stale.
  std::optional<base::TimeDelta> gmail_recheck;
  // The Gmail rows drawn now; a row that left keeps no title count.
  std::set<std::string> gmail_rows;
  for (const TabNode* node : tree.All()) {
    if (node->is_folder()) {
      FolderSnapshot folder;
      folder.id = node->id;
      folder.space_id = node->space_id;
      folder.name = node->title_override.value_or(kDefaultFolderName);
      folder.icon = node->custom_icon;
      folder.collapsed = node->collapsed;
      folder.children = refs(tree.Children(node->id));
      s.folders.push_back(std::move(folder));
      continue;
    }
    content::WebContents* contents = m.FindContents(node->id);
    TabSnapshot tab;
    if (contents) {
      tab = PageSnapshot(contents);
    } else {
      tab.id = node->id;
      tab.url = node->url;
      tab.title = base::UTF8ToUTF16(node->title);
      // A favorite, pinned or Today row never opened here gets its site's icon fetched once.
      const GURL page_url(node->url);
      tab.favicon = FaviconUrlFor(page_url, IconBackfill().Version(page_url));
      // An asleep favorite rings in its stored icon's color, as when it was live.
      tab.icon_color = IconBackfill().AsleepColor(page_url);
      tab.muted = node->muted;
      tab.live = false;
    }
    tab.id = node->id;
    tab.section = std::string(SectionName(node->section));
    tab.unread_badge = node->section != Section::kFavorite ||
                       m.UnreadBadgeShown(node->id);
    // A Gmail row carries its two sources, the one rule (GmailUnreadShown) the tile's dot and the card share: its
    // account's feed count while that answer is fresh, with when it arrived, and the live page's own title count
    // (contents->GetTitle(), whatever title the row shows), with when it last changed. A favorite that shows its dot
    // reads its feed when it has no answer (every favorite after a relaunch) or a stale one, and the recheck timer
    // draws the snapshot again when an answer goes stale, so the dot drops or refreshes without a hover. A failed
    // answer stands CluGmailFeed::RetryDelay before the next read. A title that changed after the feed's last read and
    // disagrees with it reads the feed again once.
    const std::string row_url = contents ? PageUrl(contents) : node->url;
    const GURL row_page(row_url);
    GmailTitleSeen title;
    if (row_page.SchemeIsHTTPOrHTTPS() &&
        PreviewSite(row_page.host()) == "Gmail") {
      title = SeeGmailTitle(node->id, contents);
      gmail_rows.insert(node->id);
      tab.title_unread = title.count;
      if (title.count) {
        tab.title_at = title.at;
      }
    }
    // The feed reads with the profile's own cookies, which a row in a container is not signed in with.
    if (const std::optional<GURL> feed = node->container_id.empty()
                                             ? GmailFeedUrl(row_url)
                                             : std::nullopt) {
      content::BrowserContext* context =
          contents ? contents->GetBrowserContext() : profile();
      const std::string row_title =
          contents ? base::UTF16ToUTF8(contents->GetTitle()) : node->title;
      const CluGmailFeed::Result* result = gmail_feed_.Find(context, *feed);
      const GmailUnread* mail =
          GmailAnswer(context, *feed, row_url, row_title);
      const bool fetching = gmail_feed_.Fetching(context, *feed);
      const GmailDotPlan plan = PlanGmailDot(
          result ? std::optional<base::TimeDelta>(now - result->at)
                 : std::nullopt,
          mail ? std::optional<int>(mail->count) : std::nullopt, fetching,
          // A pinned Gmail row and the row whose card is open keep their answer fresh too, so a hover
          // opens the card with the mail at once instead of waiting on a cold read through Google's sign-in redirects.
          (node->section == Section::kFavorite && tab.unread_badge) ||
              node->section == Section::kPinned ||
              (!hover_row_id_.empty() && hover_row_id_ == node->id),
          result ? CluGmailFeed::RetryDelay(*result) : kGmailFeedFresh);
      tab.mail_unread = plan.unread;
      if (plan.unread) {
        tab.mail_at = result->at;
      }
      const bool ask_feed =
          GmailUnreadShown(plan.unread,
                           plan.unread ? result->at : base::TimeTicks(),
                           title.count, title.at)
              .ask_feed &&
          !fetching && result && result->at < title.at;
      if (plan.read || ask_feed) {
        gmail_feed_.Fetch(context, *feed,
                          base::BindOnce(&CluWindowState::OnGmailFeed,
                                         weak_ptr_factory_.GetWeakPtr(),
                                         std::string()));
      }
      if (plan.recheck && (!gmail_recheck || *plan.recheck < *gmail_recheck)) {
        gmail_recheck = plan.recheck;
      }
    }
    tab.space_id = node->space_id;
    tab.group_id = optional_id(node->group_id);
    tab.container_id = optional_id(node->container_id);
    if (!node->parent_id.empty()) {
      tab.parent_id = node->parent_id;
    }
    tab.pinned_url = node->pinned_url;
    // tab.url is the display form (rio://settings/); the pinned URL is the real one (chrome://settings/).
    tab.off_pinned =
        IsOffPinned(contents ? PageUrl(contents) : node->url, node->pinned_url);
    // A pinned row keeps its title while it is away from its pinned URL: the
    // row shows the title it had there, which the model stops updating meanwhile.
    if (tab.off_pinned && node->anchored() && !node->title.empty()) {
      tab.title = base::UTF8ToUTF16(node->title);
    }
    tab.title_override = node->title_override;
    // A Google Calendar pinned row shows its next event under the title (CalendarLineSourceOf()):
    // read from its own tab while that is awake, and from the card's day page for its account only while
    // the tab sleeps and once that page's day grid drew today; a row with neither shows nothing. A waking tab keeps the
    // line the row showed until its own first read lands.
    CalendarLineSource calendar_source = CalendarLineSource::kNone;
    content::WebContents* calendar_page = nullptr;
    if (node->section == Section::kPinned) {
      const auto on_calendar = [](const GURL& url) {
        return url.SchemeIs(url::kHttpsScheme) &&
               url.host() == "calendar.google.com";
      };
      CalendarLineInputs line;
      line.tab_awake = contents && !contents->WasDiscarded();
      line.tab_on_calendar = line.tab_awake && !contents->IsLoading() &&
                             on_calendar(contents->GetLastCommittedURL());
      line.tab_loading_calendar = line.tab_awake && contents->IsLoading() &&
                                  on_calendar(contents->GetVisibleURL());
      content::WebContents* companion = nullptr;
      if (const std::string live = node->container_id.empty()
                                       ? LivePreviewUrl(node->url)
                                       : std::string();
          !line.tab_awake && !live.empty()) {
        // The account's day page is built in the background (hidden) when the window opens and on a new day, so the
        // asleep row gets its line without a hover; the card then reads that page. A private window (no sign-in) or a
        // Mini window builds none.
        if (!shell_->is_mini() && !profile()->IsOffTheRecord()) {
          shell_->KeepLivePreviewPage(profile(), GURL(live),
                                      LivePreviewCardViewport(live));
        }
        companion = shell_->ReadyLivePreviewPage(live);
        // Its card's events are read there too, so the first hover opens on the day view: again with
        // the row's line until an answer counts (an empty first read waits for its chips), then every
        // kCalendarReadInterval.
        if (companion) {
          ReadCalendarDay(profile(), live,
                          calendar_days_.Find(LivePreviewPageKey(live),
                                              base::Time::Now())
                              ? kCalendarReadInterval
                              : kCalendarCardReread);
        }
      }
      line.companion_grid = companion != nullptr;
      calendar_source = CalendarLineSourceOf(line);
      switch (calendar_source) {
        case CalendarLineSource::kTab:
          calendar_page = contents;
          break;
        case CalendarLineSource::kCompanion:
          calendar_page = companion;
          break;
        case CalendarLineSource::kNone:
        case CalendarLineSource::kKeep:
          break;
      }
    }
    if (calendar_page) {
      ReadCalendarSubtitle(node->id, calendar_page,
                           calendar_source == CalendarLineSource::kCompanion);
    } else if (calendar_source == CalendarLineSource::kKeep) {
      calendar_lines_.Keep(node->id);
    } else {
      // A row that reads nothing forgets its line, so a line it hid never shows again, and its page
      // is read at once when it has one again.
      calendar_lines_.Forget(node->id);
      calendar_read_at_.erase(node->id);
    }
    if (std::string line = calendar_lines_.Line(node->id); !line.empty()) {
      tab.subtitle = std::move(line);
    }
    // Google serves Calendar a different icon each day: just after the next local midnight the row's icon and next
    // event are read again (OnCalendarDay()). The timer runs on wall time, so a Mac asleep over midnight runs it
    // as it wakes, not late by the time it slept.
    if (const GURL node_url(node->url);
        !calendar_day_timer_.IsRunning() &&
        PreviewSite(node_url.host()) == "Google Calendar") {
      calendar_day_timer_.Start(
          FROM_HERE, NextCalendarDay(base::Time::Now()) + base::Seconds(1),
          base::BindOnce(&CluWindowState::OnCalendarDay,
                         weak_ptr_factory_.GetWeakPtr()));
    }
    tab.custom_icon = node->custom_icon;
    tab.split_id = node->split_id;
    tab.muted = node->muted;
    tab.last_active_at = static_cast<double>(node->last_active_at);
    s.tabs.push_back(std::move(tab));
  }
  std::erase_if(gmail_titles_, [&gmail_rows](const auto& entry) {
    return !gmail_rows.contains(entry.first);
  });
  if (gmail_recheck) {
    gmail_recheck_timer_.Start(FROM_HERE, *gmail_recheck,
                               base::BindOnce(&CluWindowState::MarkDirty,
                                              weak_ptr_factory_.GetWeakPtr()));
  } else {
    gmail_recheck_timer_.Stop();
  }
  s.profile_id = m.profile_id();
  FillSpacePreviews(s);
}

// One row of a preview, built as FillModelSnapshot() builds the same row for `model`'s own window, so the sidebar
// a swipe draws is the one that window draws at the swap. A live page is only read. The Gmail counts and the Calendar
// line are that window's own reads and are left out.
TabSnapshot CluWindowState::PreviewTab(CluModelService& model,
                                       const TabNode* node) {
  content::WebContents* contents = model.FindContents(node->id);
  TabSnapshot tab;
  if (contents) {
    tab = PageSnapshot(contents);
  } else {
    tab.url = node->url;
    tab.title = base::UTF8ToUTF16(node->title);
    const GURL page_url(node->url);
    tab.favicon = FaviconUrlFor(page_url, IconBackfill().Version(page_url));
    tab.icon_color = IconBackfill().AsleepColor(page_url);
    tab.live = false;
  }
  tab.id = node->id;
  tab.section = std::string(SectionName(node->section));
  tab.unread_badge = node->section != Section::kFavorite ||
                     model.UnreadBadgeShown(node->id);
  tab.space_id = node->space_id;
  if (!node->parent_id.empty()) {
    tab.parent_id = node->parent_id;
  }
  if (!node->group_id.empty()) {
    tab.group_id = node->group_id;
  }
  if (!node->container_id.empty()) {
    tab.container_id = node->container_id;
  }
  tab.pinned_url = node->pinned_url;
  tab.off_pinned =
      IsOffPinned(contents ? PageUrl(contents) : node->url, node->pinned_url);
  if (tab.off_pinned && node->anchored() && !node->title.empty()) {
    tab.title = base::UTF8ToUTF16(node->title);
  }
  tab.title_override = node->title_override;
  tab.custom_icon = node->custom_icon;
  tab.split_id = node->split_id;
  tab.muted = node->muted;
  tab.last_active_at = static_cast<double>(node->last_active_at);
  return tab;
}

void CluWindowState::FillSpacePreviews(WindowSnapshot& s) {
  // A swipe toward a neighbour in another profile draws that space's sidebar from these rows before the
  // switch swaps windows. Never a page or a navigation for a preview; a long list draws its first rows only, which is
  // all a sidebar shows mid-swipe.
  constexpr size_t kMaxPreviewRows = 300;
  CluSpacesService* service = CluSpacesService::Get();
  if (!service || !model_) {
    return;
  }
  const auto at = std::ranges::find(s.spaces, space_id_, &SpaceSnapshot::id);
  if (at == s.spaces.end()) {
    return;
  }
  std::vector<const SpaceSnapshot*> neighbours;
  if (at != s.spaces.begin()) {
    neighbours.push_back(&*std::prev(at));
  }
  if (std::next(at) != s.spaces.end()) {
    neighbours.push_back(&*std::next(at));
  }
  for (const SpaceSnapshot* space : neighbours) {
    if (space->profile_id.empty() || space->profile_id == model_->profile_id()) {
      continue;
    }
    CluModelService* other = service->LoadedModel(space->profile_id);
    if (!other || !other->FindSpace(space->id)) {
      continue;
    }
    const CluTabTree& tree = other->tree();
    SpacePreviewSnapshot preview;
    preview.space_id = space->id;
    preview.profile_id = space->profile_id;
    // Rows in the order the sidebar draws them (favorites, Pinned with its folders' rows, then
    // Today), so the cap cuts the bottom of the sidebar, and every list names only rows it carries.
    size_t left = kMaxPreviewRows;
    std::function<bool(const std::string&)> add =
        [&](const std::string& id) -> bool {
      const TabNode* node = tree.Get(id);
      if (!node || left == 0) {
        return false;
      }
      --left;
      if (!node->is_folder()) {
        preview.tabs.push_back(PreviewTab(*other, node));
        return true;
      }
      FolderSnapshot folder;
      folder.id = node->id;
      folder.space_id = node->space_id;
      folder.name = node->title_override.value_or(kDefaultFolderName);
      folder.icon = node->custom_icon;
      folder.collapsed = node->collapsed;
      for (const std::string& child : tree.Children(node->id)) {
        const TabNode* child_node = tree.Get(child);
        if (child_node && add(child)) {
          folder.children.push_back(
              {.folder = child_node->is_folder(), .id = child});
        }
      }
      preview.folders.push_back(std::move(folder));
      return true;
    };
    for (const std::string& id : tree.Favorites()) {
      if (add(id)) {
        preview.favorites.push_back(id);
      }
    }
    for (const std::string& id : tree.Pinned(space->id)) {
      const TabNode* node = tree.Get(id);
      if (node && add(id)) {
        preview.pinned.push_back({.folder = node->is_folder(), .id = id});
      }
    }
    for (const std::string& id : tree.Today(space->id)) {
      if (!other->pending_clear().contains(id) && add(id)) {
        preview.today.push_back(id);
      }
    }
    for (const TabGroup* group : tree.Groups()) {
      if (group->space_id == space->id) {
        preview.groups.push_back(*group);
      }
    }
    const SpaceTabState& state = tree.SpaceState(space->id);
    preview.pinned_collapsed = state.pinned_collapsed;
    if (!state.active_tab_id.empty()) {
      preview.active_tab_id = state.active_tab_id;
    }
    s.space_previews.push_back(std::move(preview));
  }
}

void CluWindowState::LoadNeighbourModels() {
  // After a relaunch a neighbour's profile is not loaded, so its rows would pop in at the swap.
  // A swipe's begin loads the profile and its rows once (no window, no page), so they draw mid-drag; the model's
  // attach republishes every window (CluSpacesService::AttachModel()). Never at launch: profiles stay lazy until used.
  CluSpacesService* service = CluSpacesService::Get();
  if (!service || !model_ || profile()->IsOffTheRecord() || shell_->is_mini()) {
    return;
  }
  const std::vector<std::string> order = service->list().Order();
  const auto at = std::ranges::find(order, space_id_);
  if (at == order.end()) {
    return;
  }
  std::vector<std::string> neighbours;
  if (at != order.begin()) {
    neighbours.push_back(*std::prev(at));
  }
  if (std::next(at) != order.end()) {
    neighbours.push_back(*std::next(at));
  }
  for (const std::string& space_id : neighbours) {
    const SpaceEntry* space = service->list().FindSpace(space_id);
    if (!space || space->profile_id.empty() ||
        space->profile_id == model_->profile_id() ||
        service->LoadedModel(space->profile_id) ||
        !preview_loads_.insert(space->profile_id).second) {
      continue;
    }
    service->LoadProfile(space->profile_id,
                         base::BindOnce([](Profile* loaded) {
                           if (loaded) {
                             CluModelService::Get(loaded);
                           }
                         }));
  }
}

void CluWindowState::Publish() {
  // The peek reconciles on every state batch: a surface that opened since the peek did closes it.
  if (sidebar_peek_ && sidebar_peek_->is_open()) {
    sidebar_peek_->Reconcile(Surfaces());
  }
  publish_timer_.Stop();
  dirty_ = false;
  const WindowSnapshot snapshot = TakeSnapshot();
  // Rebuilds and compares only the tabs whose snapshot changed; the rest of state is small and built whole.
  base::ListValue ops =
      UpdateCluState(published_, published_tabs_, snapshot);
  // The incremental update lands on the state a full build gives (dev builds run with DCHECKs on).
  DCHECK(published_ == BuildCluState(snapshot));
  app_state_->Apply(snapshot);
  if (rev_ == 0) {
    // Nothing went out yet: every subscriber starts from the snapshot.
    rev_ = 1;
    return;
  }
  if (ops.empty()) {
    return;
  }
  ++rev_;
  if (observers_.empty()) {
    return;
  }
  const std::string message = PatchMessage(std::move(ops), rev_);
  for (auto& observer : observers_) {
    observer->OnState(message);
  }
}

void CluWindowState::WatchScreenshotsForTesting(const base::FilePath& folder) {
  screenshots_ = std::make_unique<CluScreenshotWatcher>(
      folder, base::BindRepeating(&CluWindowState::MarkDirty,
                                  base::Unretained(this)));
}

bool CluWindowState::HasPlaceholderForTesting() {
  TabStripModel* strip = browser_->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    if (CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
      return true;
    }
  }
  return false;
}

}  // namespace clu
