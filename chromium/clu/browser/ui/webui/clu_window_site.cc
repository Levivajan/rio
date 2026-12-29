// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_window_site.h"

#include <algorithm>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "clu/browser/capabilities/clu_site_permissions.h"
#include "clu/browser/site/clu_blocker.h"
#include "clu/browser/site/clu_dev_mode.h"
#include "clu/browser/site/clu_site_extension.h"
#include "clu/browser/site/clu_site_key.h"
#include "clu/browser/site/clu_site_page.h"
#include "clu/browser/site/clu_site_profile.h"
#include "clu/browser/site/clu_tweak_rules.h"
#include "clu/browser/ui/webui/clu_extension_actions.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "components/blocked_content/popup_blocker_tab_helper.h"
#include "components/blocked_content/url_list_manager.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/window_open_disposition.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "clu/browser/ui/webui/clu_menu_appearance.h"
#endif

namespace clu {

namespace {

constexpr char kSiteControlsSurface[] = "site-controls";
constexpr char kExtensionsMenuSurface[] = "extensions-menu";
constexpr char kBlockedPopupsSurface[] = "blocked-popups";
constexpr char kTweakEditorSurface[] = "tweak-editor";
// The editor docks right over the page card.
constexpr int kEditorWidth = 380;

gfx::Rect EditorRect(const gfx::Rect& page) {
  const int width = std::min(kEditorWidth, std::max(0, page.width()));
  return gfx::Rect(page.right() - width, page.y(), width,
                   std::max(0, page.height()));
}

std::optional<TweakSummarySnapshot> Summary(const SiteTweak* tweak) {
  if (!tweak) {
    return std::nullopt;
  }
  auto blank = [](const std::string& s) {
    return base::TrimWhitespaceASCII(s, base::TRIM_ALL).empty();
  };
  return TweakSummarySnapshot{.enabled = tweak->enabled,
                              .has_css = !blank(tweak->css),
                              .has_js = !blank(tweak->js),
                              .has_controls = tweak->controls.has_value(),
                              .zap_count = static_cast<int>(tweak->zaps.size())};
}

}  // namespace

// Publishes when the blocker holds back a pop-up of one page. A pop-up that opens, or a navigation, publishes anyway.
class CluWindowSite::PopupWatch
    : public blocked_content::UrlListManager::Observer {
 public:
  PopupWatch(CluWindowSite& site, blocked_content::UrlListManager* manager)
      : site_(site) {
    observation_.Observe(manager);
  }

  // blocked_content::UrlListManager::Observer:
  void BlockedUrlAdded(int32_t id, const GURL& url) override {
    site_->MarkDirty();
  }
  void OnUrlListManagerDestroying(
      blocked_content::UrlListManager* manager) override {
    observation_.Reset();
    // Deletes this.
    site_->popup_watches_.erase(manager);
  }

 private:
  const raw_ref<CluWindowSite> site_;
  base::ScopedObservation<blocked_content::UrlListManager,
                          blocked_content::UrlListManager::Observer>
      observation_{this};
};

CluWindowSite::CluWindowSite(CluWindowState& window) : window_(window) {
  Profile* profile = window_->profile();
  if (CluSiteService* site = GetCluSiteService(profile)) {
    site_observation_.Observe(site);
  }
  if (ToolbarActionsModel* model = ToolbarActionsModel::Get(profile)) {
    actions_observation_.Observe(model);
  }
  auto dirty = base::BindRepeating(
      [](base::WeakPtr<CluWindowSite> self, content::WebContents*) {
        if (self) {
          self->MarkDirty();
        }
      },
      weak_ptr_factory_.GetWeakPtr());
  if (CluBlocker* blocker = GetCluBlocker(profile)) {
    subscriptions_.push_back(blocker->AddCountCallback(dirty));
  }
  subscriptions_.push_back(CluSitePage::AddChangedCallback(dirty));
  if (PrefService* local_state = g_browser_process->local_state()) {
    dev_mode_prefs_.Init(local_state);
    dev_mode_prefs_.Add(kCluDevModeSitesPref,
                        base::BindRepeating(&CluWindowSite::MarkDirty,
                                            base::Unretained(this)));
    dev_mode_prefs_.Add(kCluNoCacheSitesPref,
                        base::BindRepeating(&CluWindowSite::MarkDirty,
                                            base::Unretained(this)));
  }
  if (Profile* incognito = private_profile()) {
    subscriptions_.push_back(ObservePrivateDevMode(
        incognito, base::BindRepeating(&CluWindowSite::MarkDirty,
                                       weak_ptr_factory_.GetWeakPtr())));
  }
}

// static
bool CluWindowSite::IsDevMode(const std::string& site) {
  return IsSiteInDevMode(g_browser_process->local_state(),
                         /*private_profile=*/nullptr, site);
}

// static
void CluWindowSite::SetDevMode(const std::string& site, bool on) {
  SetSiteDevMode(g_browser_process->local_state(), /*private_profile=*/nullptr,
                 site, on);
}

Profile* CluWindowSite::private_profile() {
  Profile* profile = window_->profile();
  return profile && profile->IsOffTheRecord() ? profile : nullptr;
}

bool CluWindowSite::DevModeHere(const std::string& site) {
  return IsSiteInDevMode(g_browser_process->local_state(), private_profile(),
                         site);
}

void CluWindowSite::SetDevModeHere(const std::string& site, bool on) {
  SetSiteDevMode(g_browser_process->local_state(), private_profile(), site, on);
}

bool CluWindowSite::ReloadsWithoutCacheHere(const std::string& site) {
  return IsSiteReloadedWithoutCache(g_browser_process->local_state(),
                                    private_profile(), site);
}

bool CluWindowSite::ReloadsWithoutCache(content::WebContents* contents) {
  CluSitePage* page = CluSitePage::Get(contents);
  return page && page->site() && ReloadsWithoutCacheHere(*page->site());
}

void CluWindowSite::SetReloadsWithoutCacheHere(const std::string& site,
                                               bool on) {
  SetSiteReloadedWithoutCache(g_browser_process->local_state(),
                              private_profile(), site, on);
}

void CluWindowSite::ApplyDevStrip(bool shown) {
  window_->shell().SetDevStrip(shown);
}

CluWindowSite::~CluWindowSite() = default;

void CluWindowSite::MarkDirty() {
  window_->MarkDirty();
}

void CluWindowSite::MarkActionsDirty() {
  actions_dirty_ = true;
  window_->MarkDirty();
}

CluSiteService* CluWindowSite::service() {
  return GetCluSiteService(window_->profile());
}

bool CluWindowSite::can_write() {
  return !window_->is_private();
}

std::string CluWindowSite::profile_id() {
  CluWindowState& w = *window_;
  return w.model_ ? w.model_->profile_id() : w.profile_id_;
}

bool CluWindowSite::HasRow(const std::string& tab_id) {
  return window_->FindTab(tab_id) ||
         (window_->model() && window_->model()->tree().Get(tab_id));
}

void CluWindowSite::ClosePrompts() {
  std::vector<std::string> ids;
  for (const OverlaySurfaceSnapshot& prompt : window_->prompts_) {
    ids.push_back(prompt.instance_id);
  }
  for (const std::string& id : ids) {
    window_->CloseOverlayInstance(id);
  }
}

content::WebContents* CluWindowSite::ContentsFor(const std::string& tab_id) {
  tabs::TabInterface* tab = window_->FindTab(tab_id);
  return tab ? tab->GetContents() : nullptr;
}

std::optional<std::string> CluWindowSite::SiteOf(const std::string& tab_id) {
  if (content::WebContents* contents = ContentsFor(tab_id)) {
    if (CluSitePage* page = CluSitePage::Get(contents)) {
      return page->site();
    }
    return SiteKey(contents->GetLastCommittedURL());
  }
  if (CluModelService* model = window_->model()) {
    if (const TabNode* node = model->tree().Get(tab_id)) {
      return SiteKey(GURL(node->url));
    }
  }
  return std::nullopt;
}

void CluWindowSite::Fill(WindowSnapshot& s) {
  Profile* profile = window_->profile();
  CluSiteService* site = service();
  CluBlocker* blocker = GetCluBlocker(profile);
  for (TabSnapshot& tab : s.tabs) {
    content::WebContents* contents = tab.live ? ContentsFor(tab.id) : nullptr;
    CluSitePage* page = CluSitePage::Get(contents);
    const std::optional<std::string> key =
        page ? page->site() : SiteKey(GURL(tab.url));
    tab.site.site = key;
    if (key) {
      tab.site.dev_mode = DevModeHere(*key);
      tab.site.ignore_cache = ReloadsWithoutCacheHere(*key);
    }
    if (key && site) {
      tab.site.blocking_enabled =
          site->IsBlockingEnabled(*key) && (!blocker || blocker->enabled());
      tab.site.tweak = Summary(site->Tweak(*key));
    }
    if (contents && blocker && tab.site.blocking_enabled) {
      tab.site.blocked_count = blocker->BlockedCount(contents);
    }
    tab.site.blocked_popups = BlockedPopupsOf(contents);
    if (page && page->zap_active()) {
      tab.site.zap_active = true;
      tab.site.zap_last_result = page->zap_last_result();
    }
  }
  tabs::TabInterface* active_tab = window_->ActiveTab();
  content::WebContents* active =
      active_tab ? active_tab->GetContents() : nullptr;
  const GURL active_url = active ? active->GetLastCommittedURL() : GURL();
  // The strip follows the front page's site, read as its row's above, so the band is there exactly when the frame draws
  // the strip.
  CluSitePage* active_page = CluSitePage::Get(active);
  const std::optional<std::string> active_site =
      active_page ? active_page->site() : SiteKey(active_url);
  const bool strip = active_site && DevModeHere(*active_site);
  if (strip != window_->shell().chrome_state().dev_strip) {
    // Not while the snapshot is taken: the layout change publishes again.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CluWindowSite::ApplyDevStrip,
                                  weak_ptr_factory_.GetWeakPtr(), strip));
  }
  if (actions_dirty_ || active != actions_contents_ ||
      active_url != actions_url_) {
    actions_dirty_ = false;
    actions_contents_ = active;
    actions_url_ = active_url;
    action_row_ =
        BuildActionRow(window_->browser(), profile, s.profile_id, active);
    extensions_ = BuildExtensionInfos(profile);
    // Icons load after the first build; each change builds the row again.
    std::map<std::string, base::CallbackListSubscription> icons;
    if (action_row_) {
      for (const ActionButtonSnapshot& action : action_row_->actions) {
        auto it = icon_subscriptions_.find(action.id);
        icons[action.id] =
            it != icon_subscriptions_.end()
                ? std::move(it->second)
                : ObserveActionIcon(
                      window_->browser(), action.id,
                      base::BindRepeating(&CluWindowSite::MarkActionsDirty,
                                          weak_ptr_factory_.GetWeakPtr()));
      }
    }
    icon_subscriptions_ = std::move(icons);
  }
  s.action_row = action_row_;
  if (action_row_) {
    s.action_row->profile_id = s.profile_id;
  }
  s.extensions = extensions_;
  if (!editor_instance_id_.empty()) {
    // Not while the snapshot is taken: closing changes the window's surfaces.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CluWindowSite::CheckEditor,
                                  weak_ptr_factory_.GetWeakPtr()));
  }
}

std::optional<bool> CluWindowSite::DispatchCommand(std::string_view id,
                                                   bool run) {
  const bool blocking = id == "blocking.turnOff" || id == "blocking.turnOn";
  const bool tweaks =
      id == "tweaks.open" || id == "tweaks.zap" || id == "tweaks.toggle";
  const bool dev_mode =
      id == "devMode.toggle" || id == "devMode.toggleIgnoreCache";
  const bool popups = id == "popups.alwaysAllow";
  if (!blocking && !tweaks && !dev_mode && !popups) {
    return std::nullopt;
  }
  const std::string active = window_->ActiveRowId();
  // View > Always Allow Pop-ups from This Site: off once the site is allowed.
  if (popups) {
    content::WebContents* contents = PopupPageOf(active);
    const std::optional<GURL> origin =
        contents
            ? SitePermissionOrigin(contents->GetLastCommittedURL().spec())
            : std::nullopt;
    HostContentSettingsMap* map =
        HostContentSettingsMapFactory::GetForProfile(window_->profile());
    if (!origin || !map ||
        map->GetContentSetting(*origin, *origin,
                               ContentSettingsType::POPUPS) ==
            CONTENT_SETTING_ALLOW) {
      return false;
    }
    if (run) {
      std::ignore = AllowPopups(active);
    }
    return true;
  }
  // devMode.toggle: Site controls' Developer Mode row for the shown page's site; every window republishes it.
  if (dev_mode) {
    const std::optional<std::string> dev_site =
        active.empty() ? std::nullopt : SiteOf(active);
    if (!dev_site) {
      return false;
    }
    // Refresh Without Cache: the reload button's menu has it for every site.
    if (id == "devMode.toggleIgnoreCache") {
      if (run) {
        SetReloadsWithoutCacheHere(*dev_site,
                                   !ReloadsWithoutCacheHere(*dev_site));
      }
      return true;
    }
    if (run) {
      SetDevModeHere(*dev_site, !DevModeHere(*dev_site));
    }
    return true;
  }
  CluSiteService* site_service = service();
  const std::optional<std::string> site =
      active.empty() ? std::nullopt : SiteOf(active);
  if (!site || !site_service || !site_service->loaded() || !can_write()) {
    return false;
  }
  if (blocking) {
    // The site's own switch says nothing while Settings has the blocker off.
    if (CluBlocker* blocker = GetCluBlocker(window_->profile());
        blocker && !blocker->enabled()) {
      return false;
    }
    const bool enable = id == "blocking.turnOn";
    if (site_service->IsBlockingEnabled(*site) == enable) {
      return false;
    }
    if (run) {
      site_service->SetBlockingEnabled(*site, enable);
    }
    return true;
  }
  if (id == "tweaks.open") {
    if (run) {
      std::ignore = OpenTweakEditor(active);
    }
    return true;
  }
  if (id == "tweaks.zap") {
    CluSitePage* page = CluSitePage::Get(ContentsFor(active));
    if (!page || !page->site()) {
      return false;
    }
    if (run) {
      page->StartZap();
    }
    return true;
  }
  // tweaks.toggle: only a tweak with something in it has a switch.
  const SiteTweak* tweak = site_service->Tweak(*site);
  if (!tweak || IsEmptyTweak(*tweak)) {
    return false;
  }
  if (run) {
    const bool had_js = !base::TrimWhitespaceASCII(tweak->js, base::TRIM_ALL)
                             .empty();
    if (site_service->SetTweakEnabled(*site, !tweak->enabled) && had_js) {
      CluSitePage::ReloadSite(window_->profile(), *site);
    }
  }
  return true;
}

std::string CluWindowSite::OpenSurface(const std::string& surface,
                                       const gfx::Rect& rect,
                                       const std::string& modality,
                                       base::DictValue props,
                                       base::OnceClosure done) {
  CluWindowState& w = *window_;
  OverlaySurfaceSnapshot prompt;
  prompt.instance_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  prompt.surface = surface;
  prompt.modality = modality;
  prompt.rect = rect;
  prompt.props = std::move(props);
  const std::string instance_id = prompt.instance_id;
  // One prompt at a time: whatever was open closes (and hears so) first.
  w.FailPrompts();
  w.prompts_.clear();
  w.prompts_.push_back(std::move(prompt));
  w.prompt_callbacks_[instance_id] = base::BindOnce(
      [](base::OnceClosure done, base::Value) { std::move(done).Run(); },
      std::move(done));
  w.Hover(std::nullopt, std::nullopt);
  w.MarkDirty();
  w.Flush();
  w.UpdateTopOverlay();
  return instance_id;
}

void CluWindowSite::OpenSiteControls(const gfx::Rect& anchor) {
  OpenSurface(kSiteControlsSurface, anchor, "light-dismiss", base::DictValue(),
              base::DoNothing());
}

void CluWindowSite::OpenExtensionsMenu(const gfx::Rect& anchor) {
  OpenSurface(kExtensionsMenuSurface, anchor, "light-dismiss",
              base::DictValue(), base::DoNothing());
}

void CluWindowSite::OpenPopover(const std::string& surface,
                                const gfx::Rect& anchor) {
  OpenSurface(surface, anchor, "light-dismiss", base::DictValue(),
              base::DoNothing());
}

base::expected<void, std::string> CluWindowSite::OpenTweakEditor(
    const std::string& tab_id) {
  if (!can_write()) {
    return base::unexpected("private-window");
  }
  if (!HasRow(tab_id)) {
    return base::unexpected("not-found");
  }
  std::optional<std::string> site = SiteOf(tab_id);
  if (!site) {
    return base::unexpected("no-site");
  }
  // A row menu can name a background row; the editor edits the page on screen.
  if (window_->ActiveRowId() != tab_id) {
    window_->ActivateRow(tab_id);
  }
  const std::string instance_id = OpenSurface(
      kTweakEditorSurface, EditorRect(window_->shell().layout().page_rect),
      "passive",
      base::DictValue().Set("tabId", tab_id).Set("site", *site),
      base::BindOnce(&CluWindowSite::OnEditorClosed,
                     weak_ptr_factory_.GetWeakPtr(), tab_id));
  editor_instance_id_ = instance_id;
  editor_tab_id_ = tab_id;
  editor_site_ = *site;
  return base::ok();
}

void CluWindowSite::OnEditorClosed(const std::string& tab_id) {
  if (editor_tab_id_ == tab_id) {
    editor_instance_id_.clear();
    editor_tab_id_.clear();
    editor_site_.clear();
  }
  // Closing without saving shows the saved CSS again.
  if (CluSitePage* page = CluSitePage::Get(ContentsFor(tab_id))) {
    page->EndPreview();
  }
}

void CluWindowSite::CheckEditor() {
  if (editor_instance_id_.empty()) {
    return;
  }
  const std::optional<std::string> site = SiteOf(editor_tab_id_);
  if (window_->ActiveRowId() == editor_tab_id_ && site &&
      *site == editor_site_) {
    return;
  }
  // A Save now would write this site's draft onto another one.
  const std::string instance_id = editor_instance_id_;
  window_->CloseOverlayInstance(instance_id);
}

std::vector<BlockedPopupSnapshot> CluWindowSite::BlockedPopupsOf(
    content::WebContents* contents) {
  std::vector<BlockedPopupSnapshot> out;
  auto* blocker =
      contents
          ? blocked_content::PopupBlockerTabHelper::FromWebContents(contents)
          : nullptr;
  if (!blocker) {
    return out;
  }
  std::unique_ptr<PopupWatch>& watch = popup_watches_[blocker->manager()];
  if (!watch) {
    watch = std::make_unique<PopupWatch>(*this, blocker->manager());
  }
  for (const auto& [id, url] : blocker->GetBlockedPopupRequests()) {
    out.push_back({.id = id, .url = url.possibly_invalid_spec()});
  }
  return out;
}

content::WebContents* CluWindowSite::PopupPageOf(const std::string& tab_id) {
  CluWindowMultitask& multitask = window_->multitask();
  if (multitask.has_peek() && multitask.peek().is_open() &&
      tab_id == window_->ActiveRowId()) {
    return multitask.peek().page();
  }
  return ContentsFor(tab_id);
}

bool CluWindowSite::OpenBlockedPopups(const std::string& tab_id,
                                      const gfx::Rect& anchor) {
  if (!ContentsFor(tab_id)) {
    return false;
  }
  OpenSurface(kBlockedPopupsSurface, anchor, "light-dismiss",
              base::DictValue().Set("tabId", tab_id), base::DoNothing());
  return true;
}

bool CluWindowSite::ShowBlockedPopups(const std::string& tab_id,
                                      std::optional<int> popup_id) {
  content::WebContents* contents = PopupPageOf(tab_id);
  if (!contents) {
    return false;
  }
  if (contents != ContentsFor(tab_id)) {
    return window_->multitask().peek().ShowBlockedPopups(popup_id);
  }
  // Each open can close or replace the page, and its blocker with it.
  const base::WeakPtr<content::WebContents> page = contents->GetWeakPtr();
  auto blocker = [&page] {
    return page ? blocked_content::PopupBlockerTabHelper::FromWebContents(
                      page.get())
                : nullptr;
  };
  if (!blocker()) {
    return false;
  }
  std::vector<int> ids;
  for (const auto& [id, url] : blocker()->GetBlockedPopupRequests()) {
    if (!popup_id || *popup_id == id) {
      ids.push_back(id);
    }
  }
  const base::WeakPtr<CluWindowSite> self = weak_ptr_factory_.GetWeakPtr();
  for (const int id : ids) {
    if (auto* helper = blocker()) {
      // kCurrentTab: as the page asked, a tab or a sized window.
      helper->ShowBlockedPopup(id, WindowOpenDisposition::kCurrentTab);
    }
  }
  if (self) {
    MarkDirty();
  }
  return !ids.empty();
}

base::expected<void, std::string> CluWindowSite::AllowPopups(
    const std::string& tab_id) {
  content::WebContents* contents = PopupPageOf(tab_id);
  if (!contents) {
    return base::unexpected("not-found");
  }
  const std::optional<GURL> origin =
      SitePermissionOrigin(contents->GetLastCommittedURL().spec());
  if (!origin) {
    return base::unexpected("no-site");
  }
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(window_->profile());
  const SitePermissionKind* kind = FindSitePermission("popups");
  if (!map || !kind ||
      !SetSitePermission(*map, *origin, *kind,
                         SitePermissionDecision::kAllow)) {
    return base::unexpected("managed");
  }
  ShowBlockedPopups(tab_id, std::nullopt);
  return base::ok();
}

bool CluWindowSite::OpenActionMenu(const std::string& id,
                                   const gfx::Rect& anchor,
                                   std::optional<bool> light) {
  if (!IsListedExtension(window_->profile(), id)) {
    return false;
  }
  views::WebView* frame = window_->shell().frame_view();
  if (!frame || !frame->GetWidget()) {
    return false;
  }
  // The runner goes first: the action replaces the model it points at.
  action_menu_runner_.reset();
  ui::MenuModel* model = ExtensionActionMenu(window_->browser(), id);
  if (!model) {
    return false;
  }
  // Remove's and Options' dialogs hang from the same button.
  window_->shell().SetExtensionAnchorRect(id, anchor);
  gfx::Rect bounds = anchor;
  views::View::ConvertRectToScreen(frame, &bounds);
  action_menu_runner_ = std::make_unique<views::MenuRunner>(
      model, views::MenuRunner::CONTEXT_MENU);
#if BUILDFLAG(IS_MAC)
  const ScopedMenuAppearance appearance(frame->GetWidget(), light);
#endif
  action_menu_runner_->RunMenuAt(
      frame->GetWidget(), /*button_controller=*/nullptr, bounds,
      views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
  return true;
}

bool CluWindowSite::RunAction(const std::string& id, const gfx::Rect& anchor) {
  if (!IsListedExtension(window_->profile(), id)) {
    return false;
  }
  if (!IsExtensionActionEnabled(window_->browser(), id)) {
    return OpenActionMenu(id, anchor, std::nullopt);
  }
  window_->shell().SetExtensionAnchorRect(id, anchor);
  return RunExtensionAction(window_->browser(), id);
}

bool CluWindowSite::RunActionFromMenuBar(const std::string& id) {
  return IsListedExtension(window_->profile(), id) &&
         IsExtensionActionEnabled(window_->browser(), id) &&
         RunExtensionAction(window_->browser(), id);
}

bool CluWindowSite::TogglePinFromMenuBar(const std::string& id) {
  if (window_->profile()->IsOffTheRecord() ||
      !IsListedExtension(window_->profile(), id) || !action_row_) {
    return false;
  }
  const auto it =
      std::ranges::find(action_row_->actions, id, &ActionButtonSnapshot::id);
  return it != action_row_->actions.end() &&
         SetExtensionPinned(window_->profile(), id, !it->pinned);
}

void CluWindowSite::OnToolbarActionAdded(
    const ToolbarActionsModel::ActionId& id) {
  MarkActionsDirty();
}

void CluWindowSite::OnToolbarActionRemoved(
    const ToolbarActionsModel::ActionId& id) {
  MarkActionsDirty();
}

void CluWindowSite::OnToolbarActionUpdated(
    const ToolbarActionsModel::ActionId& id) {
  // The blocker's own action changes with every blocked request; its count reaches state through the blocker.
  if (id != kCluExtensionId) {
    MarkActionsDirty();
  }
}

void CluWindowSite::OnToolbarModelInitialized() {
  MarkActionsDirty();
}

void CluWindowSite::OnToolbarPinnedActionsChanged() {
  MarkActionsDirty();
}

void CluWindowSite::OnToolbarActionsModelShutdown() {
  actions_observation_.Reset();
}

void CluWindowSite::OnSiteDataLoaded() {
  MarkDirty();
}

void CluWindowSite::OnBlockingChanged(const std::string& site) {
  MarkDirty();
}

void CluWindowSite::OnTweakChanged(const std::string& site) {
  MarkDirty();
}

}  // namespace clu
