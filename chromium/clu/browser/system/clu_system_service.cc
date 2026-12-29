// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/system/clu_system_service.h"

#include <algorithm>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/system/clu_focus_state.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/save_page_type.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"

namespace clu::system {

namespace {

// The window Rio's actions land in: the most recently focused main window.
CluWindowState* CurrentWindow() {
  return mini_windows::LastMainWindow();
}

void ShowWindow(CluWindowState* window) {
  if (window && window->browser() && window->browser()->GetWindow()) {
    window->browser()->GetWindow()->Activate();
  }
}

// A space whose profile forced sign-in locked takes no page: Chromium's Profile Picker opens, and the caller answers
// that nothing opened.
bool RefuseLockedSpace(CluSpacesService& spaces, const std::string& space_id) {
  const SpaceEntry* space = spaces.list().FindSpace(space_id);
  if (!space || !spaces.IsProfileLocked(space->profile_id)) {
    return false;
  }
  CluSpacesService::ShowLockedProfilePicker();
  return true;
}

std::string RowTitle(const TabNode& node) {
  return node.title_override.value_or(node.title);
}

// The tabs of a list, folders opened up.
std::vector<SpotlightRow> RowsOf(const CluTabTree& tree, const std::vector<std::string>& ids) {
  std::vector<SpotlightRow> rows;
  for (const std::string& id : ids) {
    const TabNode* node = tree.Get(id);
    if (!node) {
      continue;
    }
    if (node->is_folder()) {
      for (const std::string& child_id : tree.TabsUnder(id)) {
        if (const TabNode* child = tree.Get(child_id); child && child->is_tab()) {
          rows.push_back({child->pinned_url.value_or(child->url), RowTitle(*child)});
        }
      }
      continue;
    }
    rows.push_back({node->pinned_url.value_or(node->url), RowTitle(*node)});
  }
  return rows;
}

// The row of `space_id` that shows `url`: a pinned tab first (its pinned or its current URL), then a Today tab.
// Empty without one.
std::string FindRowFor(const CluTabTree& tree, const std::string& space_id, const GURL& url) {
  for (const std::vector<std::string>* list : {&tree.Pinned(space_id), &tree.Today(space_id)}) {
    for (const std::string& id : *list) {
      const TabNode* node = tree.Get(id);
      if (!node) {
        continue;
      }
      std::vector<std::string> tabs = node->is_folder() ? tree.TabsUnder(id) : std::vector<std::string>{id};
      for (const std::string& tab_id : tabs) {
        const TabNode* tab = tree.Get(tab_id);
        if (tab && tab->is_tab() &&
            ((tab->pinned_url && GURL(*tab->pinned_url) == url) || GURL(tab->url) == url)) {
          return tab_id;
        }
      }
    }
  }
  return std::string();
}

// The space a window opens on when none is asked for: the last space, else the first.
std::string DefaultSpaceId() {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces) {
    return std::string();
  }
  const CluSpaceList& list = spaces->list();
  return list.FindSpace(list.last_space()) ? list.last_space()
         : list.spaces().empty()            ? std::string()
                                            : list.spaces().front().id;
}

// A new main window on `space_id` once its profile loads (Rio has none), then `ready` with it once its frame shows.
void OpenWindowOnSpace(const std::string& space_id, base::OnceCallback<void(CluWindowState*)> ready) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* space = spaces ? spaces->list().FindSpace(space_id) : nullptr;
  if (!space) {
    return;
  }
  spaces->LoadProfileForWindow(
      space->profile_id,
      base::BindOnce(
          [](std::string space_id, base::OnceCallback<void(CluWindowState*)> ready, Profile* profile) {
            if (!profile || CurrentWindow()) {
              return;
            }
            BrowserWindowCreateParams params(*profile, /*from_user_gesture=*/true);
            params.should_trigger_session_restore = false;
            BrowserWindowInterface* browser = CreateBrowserWindow(std::move(params));
            CluWindowState* window = browser ? CluWindowState::GetOrCreate(browser) : nullptr;
            if (!window) {
              return;
            }
            window->SetInitialSpace(space_id);
            window->PrepareEmpty();
            browser->GetWindow()->Show();
            window->WhenFrameReady(base::BindOnce(
                [](base::WeakPtr<CluWindowState> window, base::OnceCallback<void(CluWindowState*)> ready) {
                  if (window) {
                    std::move(ready).Run(window.get());
                  }
                },
                window->GetWeakPtr(), std::move(ready)));
          },
          space_id, std::move(ready)));
}

// A file name for a saved page: the title without path characters, else the host.
base::FilePath SavedPageName(const std::u16string& title, const GURL& url) {
  std::string name = ShortTitle(base::UTF16ToUTF8(title), 80);
  for (char& c : name) {
    if (c == '/' || c == ':' || c == '\\' || base::IsAsciiControl(c)) {
      c = ' ';
    }
  }
  name = std::string(base::TrimWhitespaceASCII(name, base::TRIM_ALL));
  if (name.empty() || name.front() == '.') {
    name = url.host();
  }
  return base::FilePath::FromUTF8Unsafe(name + ".mhtml");
}

class NoPlatform : public CluSystemService::Platform {
 public:
  void IndexSpotlight(const std::vector<SpotlightItem>&, const std::vector<std::string>&) override {}
  void ReplaceSpotlight(const std::vector<SpotlightItem>&) override {}
  void ClearSpotlight() override {}
  void SetMenuBarExtra(bool) override {}
  void SetServicesProvider(bool) override {}
  std::string AppleEventSender() override { return std::string(); }
  void ActivateApp() override {}
  void ReadFocusFilter() override {}
  void UpdateShortcutParameters() override {}
};

}  // namespace

CluSystemService* CluSystemService::Get() {
  static base::NoDestructor<CluSystemService> service;
  return service.get();
}

CluSystemService::CluSystemService() = default;
CluSystemService::~CluSystemService() = default;

// static
bool CluSystemService::Enabled(std::string_view key) {
  CluAppSettings* settings = CluAppSettings::Get();
  return settings && settings->GetBool(key);
}

void CluSystemService::Start() {
  if (started_) {
    return;
  }
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings) {
    return;
  }
  started_ = true;
  if (!platform_) {
    platform_ = CreatePlatform();
  }
  settings_observation_.Observe(settings);
  Apply();
}

void CluSystemService::OnAppSettingsChanged() {
  Apply();
}

void CluSystemService::Apply() {
  if (!platform_) {
    platform_ = std::make_unique<NoPlatform>();
  }

  const bool spotlight = Enabled(kBetaSpotlightKey);
  if (spotlight != spotlight_on_) {
    spotlight_on_ = spotlight;
    if (spotlight) {
      // An earlier run's items (a tab closed before a quit, a space deleted) go with the first index.
      replace_spotlight_ = true;
      spotlight_timer_.Start(FROM_HERE, kSpotlightRefresh,
                             base::BindRepeating(&CluSystemService::RefreshSpotlight, base::Unretained(this)));
      RefreshSpotlight();
    } else {
      // Off removes the index: nothing of Rio's stays in Spotlight.
      spotlight_timer_.Stop();
      spotlight_debounce_.Stop();
      history_tracker_.TryCancelAll();
      pending_history_ = 0;
      ++spotlight_generation_;
      indexed_ids_.clear();
      replace_spotlight_ = false;
      platform_->ClearSpotlight();
    }
  }

  const bool shortcuts = Enabled(kBetaShortcutsKey);
  if (shortcuts != shortcuts_on_) {
    shortcuts_on_ = shortcuts;
    if (shortcuts) {
      platform_->UpdateShortcutParameters();
    }
  }

  // Spotlight and Siri's space names follow the spaces.
  if (spotlight_on_ || shortcuts_on_) {
    if (CluSpacesService* spaces = CluSpacesService::Get(); spaces && !spaces_observation_.IsObserving()) {
      spaces_observation_.Observe(spaces);
    }
  } else {
    spaces_observation_.Reset();
  }

  const bool menu_bar = Enabled(kBetaMenuBarExtraKey);
  if (menu_bar != menu_bar_on_) {
    menu_bar_on_ = menu_bar;
    platform_->SetMenuBarExtra(menu_bar);
  }

  const bool services = Enabled(kBetaShareToRioKey);
  if (services != services_on_) {
    services_on_ = services;
    platform_->SetServicesProvider(services);
  }

  const bool focus = Enabled(kBetaFocusFiltersKey);
  if (focus != focus_on_) {
    focus_on_ = focus;
    if (focus) {
      // A Focus that is already on (Rio launched during it, or the switch turned on during it) applies now.
      platform_->ReadFocusFilter();
    } else if (ActiveFocusFilter()) {
      SetActiveFocusFilter(std::nullopt);
      RepublishWindows();
    }
  }
}

// ---- Spotlight ---------------------------------------------------------------------------------------------------

void CluSystemService::OnSpacesChanged() {
  ScheduleSpotlight();
  if (shortcuts_on_) {
    platform_->UpdateShortcutParameters();
  }
}

void CluSystemService::ScheduleSpotlight() {
  if (!spotlight_on_) {
    return;
  }
  spotlight_debounce_.Start(FROM_HERE, kSpotlightDebounce,
                            base::BindOnce(&CluSystemService::RefreshSpotlight, base::Unretained(this)));
}

void CluSystemService::RefreshSpotlight() {
  CluSpacesService* service = CluSpacesService::Get();
  if (!spotlight_on_ || !service) {
    return;
  }
  // A refresh while history still answers starts over.
  history_tracker_.TryCancelAll();
  const int generation = ++spotlight_generation_;

  std::vector<SpotlightSpace> spaces;
  // Each loaded profile's history goes with one of its spaces: the one its current window shows, else its first.
  std::vector<std::pair<Profile*, std::string>> history_spaces;
  const CluSpaceList& list = service->list();
  for (const SpaceEntry& entry : list.spaces()) {
    CluModelService* model = service->LoadedModel(entry.profile_id);
    SpotlightSpace space;
    space.id = entry.id;
    space.name = entry.name;
    if (model && model->loaded() && model->tree().HasSpace(entry.id)) {
      space.pinned = RowsOf(model->tree(), model->tree().Pinned(entry.id));
      space.open = RowsOf(model->tree(), model->tree().Today(entry.id));
    }
    spaces.push_back(std::move(space));
  }
  for (const ProfileEntry& profile_entry : list.profiles()) {
    Profile* profile = service->LoadedProfile(profile_entry.id);
    if (!profile || profile->IsOffTheRecord()) {
      continue;
    }
    std::string home;
    for (CluWindowState* window : space_actions::AllWindows()) {
      if (window->profile() == profile && !window->has_own_tabs()) {
        home = window->space_id();
        break;
      }
    }
    if (home.empty() || !list.FindSpace(home)) {
      const std::vector<SpaceEntry> own = list.SpacesOf(profile_entry.id);
      home = own.empty() ? std::string() : own.front().id;
    }
    if (!home.empty()) {
      history_spaces.emplace_back(profile, home);
    }
  }

  pending_history_ = 0;
  for (const auto& [profile, space_id] : history_spaces) {
    history::HistoryService* history =
        HistoryServiceFactory::GetForProfile(profile, ServiceAccessType::EXPLICIT_ACCESS);
    if (!history) {
      continue;
    }
    history::QueryOptions options;
    options.begin_time = base::Time::Now() - kSpotlightHistoryWindow;
    options.max_count = static_cast<int>(kSpotlightMaxHistoryPerSpace);
    ++pending_history_;
    history->QueryHistory(
        std::u16string(), options,
        base::BindOnce(
            [](base::WeakPtr<CluSystemService> self, int generation, std::string space_id,
               history::QueryResults results) {
              if (!self || generation != self->spotlight_generation_) {
                return;
              }
              std::vector<SpotlightHistoryRow> rows;
              for (const history::URLResult& result : results) {
                rows.push_back({result.url().spec(), base::UTF16ToUTF8(result.title()), result.visit_time()});
              }
              self->OnHistory(std::move(space_id), std::move(rows));
            },
            weak_ptr_factory_.GetWeakPtr(), generation, space_id),
        &history_tracker_);
  }
  pending_spaces_ = std::move(spaces);
  if (pending_history_ == 0) {
    FinishSpotlight(std::move(pending_spaces_));
  }
}

void CluSystemService::OnHistory(std::string space_id, std::vector<SpotlightHistoryRow> rows) {
  for (SpotlightSpace& space : pending_spaces_) {
    if (space.id == space_id) {
      space.history = std::move(rows);
      break;
    }
  }
  if (--pending_history_ <= 0) {
    pending_history_ = 0;
    FinishSpotlight(std::move(pending_spaces_));
  }
}

void CluSystemService::FinishSpotlight(std::vector<SpotlightSpace> spaces) {
  pending_spaces_.clear();
  if (!spotlight_on_) {
    return;
  }
  std::vector<SpotlightItem> items = BuildSpotlightItems(spaces, base::Time::Now());
  std::vector<std::string> stale = StaleSpotlightIds(indexed_ids_, items);
  indexed_ids_.clear();
  for (const SpotlightItem& item : items) {
    indexed_ids_.insert(item.id);
  }
  if (replace_spotlight_) {
    replace_spotlight_ = false;
    platform_->ReplaceSpotlight(items);
    return;
  }
  platform_->IndexSpotlight(items, stale);
}

bool CluSystemService::OpenSpotlightItem(std::string_view item_id) {
  if (!Enabled(kBetaSpotlightKey)) {
    return false;
  }
  const std::optional<SpotlightTarget> target = ParseSpotlightItemId(item_id);
  if (!target) {
    return false;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  const bool known = spaces && spaces->list().FindSpace(target->space_id);
  platform_->ActivateApp();
  if (known) {
    // A pinned or open tab the space already has shows; only history (or a row gone since) opens a new Today tab.
    CluWindowState* window = CurrentWindow();
    const SpaceEntry* space = spaces->list().FindSpace(target->space_id);
    CluModelService* model = spaces->LoadedModel(space->profile_id);
    const std::string row_id = model && model->loaded() && model->tree().HasSpace(target->space_id)
                                   ? FindRowFor(model->tree(), target->space_id, target->url)
                                   : std::string();
    // Before either branch: a switch to the locked profile's space would be refused too.
    if (RefuseLockedSpace(*spaces, target->space_id)) {
      return false;
    }
    if (window && !row_id.empty()) {
      if (window->model() == model) {
        if (window->ActivateRow(row_id)) {
          ShowWindow(window);
          return true;
        }
      } else {
        // A space of another profile: its window shows the space, then the row.
        space_actions::SwitchWindowToSpace(
            window, target->space_id, /*close_source=*/false,
            base::BindOnce(
                [](std::string space_id, std::string row_id, GURL url, bool switched) {
                  if (!switched) {
                    return;
                  }
                  for (CluWindowState* each : space_actions::AllWindows()) {
                    if (each->space_id() == space_id && !each->is_private()) {
                      if (each->ActivateRow(row_id) || each->CreateRow(url, space_id, /*activate=*/true).has_value()) {
                        ShowWindow(each);
                      }
                      return;
                    }
                  }
                },
                target->space_id, row_id, target->url));
        return true;
      }
    }
    mini_windows::OpenUrlInSpace(target->space_id, target->url);
    return true;
  }
  // The space is gone: the page opens in the current space.
  CluWindowState* window = CurrentWindow();
  if (!window || !window->CreateRow(target->url, std::nullopt, /*activate=*/true).has_value()) {
    return false;
  }
  ShowWindow(window);
  return true;
}

// ---- Focus filters -----------------------------------------------------------------------------------------------

void CluSystemService::SetFocusFilter(std::optional<FocusFilter> filter) {
  if (!Enabled(kBetaFocusFiltersKey)) {
    return;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  if (filter && (filter->space_id.empty() || !spaces || !spaces->list().FindSpace(filter->space_id))) {
    filter.reset();
  }
  SetActiveFocusFilter(filter);
  if (filter) {
    // Every window of the space's profile shows it; the last main window switches to it.
    if (CluWindowState* window = CurrentWindow(); window && window->space_id() != filter->space_id) {
      space_actions::SwitchWindowToSpace(window, filter->space_id, /*close_source=*/false);
    }
  }
  RepublishWindows();
}

void CluSystemService::RepublishWindows() {
  for (CluWindowState* window : space_actions::AllWindows()) {
    window->OnSpacesChanged();
  }
}

// ---- the menu bar extra ------------------------------------------------------------------------------------------

std::vector<MenuBarItem> CluSystemService::MenuBarItems() {
  std::optional<std::string> space_name;
  std::vector<MenuBarSpace> all;
  CluWindowState* window = CurrentWindow();
  if (CluSpacesService* spaces = CluSpacesService::Get()) {
    if (const SpaceEntry* space = window ? spaces->list().FindSpace(window->space_id()) : nullptr) {
      space_name = space->name;
    }
    for (const SpaceEntry& space : spaces->list().spaces()) {
      all.push_back({space.id, space.name});
    }
  }
  std::optional<NowPlaying> playing;
  for (CluWindowState* each : space_actions::AllWindows()) {
    TabStripModel* strip = each->browser() ? each->browser()->GetTabStripModel() : nullptr;
    for (int i = 0; strip && i < strip->count() && !playing; ++i) {
      content::WebContents* contents = strip->GetWebContentsAt(i);
      if (contents && contents->IsCurrentlyAudible()) {
        playing = NowPlaying{base::UTF16ToUTF8(contents->GetTitle()), std::string(contents->GetLastCommittedURL().host())};
      }
    }
  }
  return BuildMenuBarItems(space_name, playing, all);
}

void CluSystemService::RunMenuBarAction(MenuBarAction action, const std::string& space_id) {
  if (!Enabled(kBetaMenuBarExtraKey)) {
    return;
  }
  platform_->ActivateApp();
  switch (action) {
    case MenuBarAction::kNone:
      return;
    case MenuBarAction::kShowPlaying:
      for (CluWindowState* window : space_actions::AllWindows()) {
        TabStripModel* strip = window->browser() ? window->browser()->GetTabStripModel() : nullptr;
        for (int i = 0; strip && i < strip->count(); ++i) {
          content::WebContents* contents = strip->GetWebContentsAt(i);
          if (contents && contents->IsCurrentlyAudible()) {
            // The row's space shows with it (and a split's other pane); a window without rows (a Mini window, a
            // private window) shows the tab.
            if (!window->model() || !window->ActivateRow(CluTabId::Get(contents))) {
              window->ActivateTab(strip->GetTabAtIndex(i));
            }
            ShowWindow(window);
            return;
          }
        }
      }
      return;
    case MenuBarAction::kNewTab: {
      CluWindowState* window = CurrentWindow();
      CluSpacesService* spaces = CluSpacesService::Get();
      if (!window) {
        // No window (the last one closed): one opens on the space with the command bar.
        const std::string target =
            spaces && spaces->list().FindSpace(space_id) ? space_id : DefaultSpaceId();
        if (!target.empty()) {
          OpenWindowOnSpace(target, base::BindOnce([](CluWindowState* opened) {
                              opened->OpenCommandBar(CommandBarMode::kNewTab);
                            }));
        }
        return;
      }
      ShowWindow(window);
      if (space_id.empty() || window->space_id() == space_id || !spaces || !spaces->list().FindSpace(space_id)) {
        window->OpenCommandBar(CommandBarMode::kNewTab);
        return;
      }
      // Another space: the window switches first (a space of another profile shows that profile's window).
      space_actions::SwitchWindowToSpace(
          window, space_id, /*close_source=*/false,
          base::BindOnce(
              [](std::string space_id, bool switched) {
                if (!switched) {
                  return;
                }
                for (CluWindowState* each : space_actions::AllWindows()) {
                  if (each->space_id() == space_id && !each->is_private()) {
                    ShowWindow(each);
                    each->OpenCommandBar(CommandBarMode::kNewTab);
                    return;
                  }
                }
              },
              space_id));
      return;
    }
    case MenuBarAction::kOpenRio:
      if (CluWindowState* window = CurrentWindow()) {
        ShowWindow(window);
        return;
      }
      if (const std::string target = DefaultSpaceId(); !target.empty()) {
        OpenSpace(target);
      }
      return;
  }
}

// ---- Shortcuts and Siri ------------------------------------------------------------------------------------------

std::vector<std::pair<std::string, std::string>> CluSystemService::Spaces() {
  std::vector<std::pair<std::string, std::string>> out;
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!Enabled(kBetaShortcutsKey) && !Enabled(kBetaFocusFiltersKey)) {
    return out;
  }
  if (!spaces) {
    return out;
  }
  for (const SpaceEntry& space : spaces->list().spaces()) {
    out.emplace_back(space.id, ShortTitle(space.name, kMenuBarMaxTitle));
  }
  return out;
}

bool CluSystemService::OpenSpace(const std::string& space_id) {
  // The menu bar's Open Rio opens a space too.
  if (!Enabled(kBetaShortcutsKey) && !Enabled(kBetaMenuBarExtraKey)) {
    return false;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* space = IsPlausibleSpaceId(space_id) && spaces ? spaces->list().FindSpace(space_id) : nullptr;
  if (!space) {
    return false;
  }
  platform_->ActivateApp();
  if (CluWindowState* window = CurrentWindow()) {
    ShowWindow(window);
    if (window->space_id() != space_id) {
      space_actions::SwitchWindowToSpace(window, space_id, /*close_source=*/false);
    }
    return true;
  }
  // No window yet: one opens on the space once its profile loads.
  OpenWindowOnSpace(space_id, base::DoNothing());
  return true;
}

bool CluSystemService::OpenUrlInSpace(const GURL& url, const std::string& space_id) {
  if (!Enabled(kBetaShortcutsKey) || !IsOpenableWebUrl(url)) {
    return false;
  }
  platform_->ActivateApp();
  if (!space_id.empty()) {
    CluSpacesService* spaces = CluSpacesService::Get();
    if (!IsPlausibleSpaceId(space_id) || !spaces || !spaces->list().FindSpace(space_id) ||
        RefuseLockedSpace(*spaces, space_id)) {
      return false;
    }
    mini_windows::OpenUrlInSpace(space_id, url);
    return true;
  }
  CluWindowState* window = CurrentWindow();
  if (!window || !window->CreateRow(url, std::nullopt, /*activate=*/true).has_value()) {
    return false;
  }
  ShowWindow(window);
  return true;
}

std::optional<std::pair<std::string, std::string>> CluSystemService::CurrentTab() {
  if (!Enabled(kBetaShortcutsKey)) {
    return std::nullopt;
  }
  CluWindowState* window = CurrentWindow();
  tabs::TabInterface* tab = window ? window->ActiveTab() : nullptr;
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents) {
    return std::nullopt;
  }
  const GURL& url = contents->GetLastCommittedURL();
  // Only a web page goes out to Shortcuts (never Rio's own pages).
  if (!IsOpenableWebUrl(url)) {
    return std::nullopt;
  }
  return std::make_pair(url.spec(), ShortTitle(base::UTF16ToUTF8(contents->GetTitle()), kSpotlightMaxTitle));
}

bool CluSystemService::SavePageToLibrary() {
  if (!Enabled(kBetaShortcutsKey)) {
    return false;
  }
  CluWindowState* window = CurrentWindow();
  tabs::TabInterface* tab = window ? window->ActiveTab() : nullptr;
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents || !IsOpenableWebUrl(contents->GetLastCommittedURL()) || !window->profile()) {
    return false;
  }
  DownloadPrefs* prefs = DownloadPrefs::FromBrowserContext(window->profile());
  if (!prefs) {
    return false;
  }
  const base::FilePath dir = prefs->DownloadPath();
  const base::FilePath file = dir.Append(SavedPageName(contents->GetTitle(), contents->GetLastCommittedURL()));
  // A file of that name stays: the page goes to a free " (1)" name, picked off the UI thread.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&base::GetUniquePath, file),
      base::BindOnce(
          [](base::WeakPtr<content::WebContents> contents, base::FilePath dir, base::FilePath unique) {
            if (contents && !unique.empty()) {
              contents->SavePage(unique, dir, content::SAVE_PAGE_TYPE_AS_MHTML);
            }
          },
          contents->GetWeakPtr(), dir));
  return true;
}

bool CluSystemService::TidyTodayTabs(base::OnceCallback<void(bool)> done) {
  if (!Enabled(kBetaShortcutsKey)) {
    return false;
  }
  CluWindowState* window = CurrentWindow();
  CluModelService* model = window ? window->model() : nullptr;
  if (!model) {
    return false;
  }
  const std::string space_id = window->space_id();
  const std::vector<std::string>& ids = model->tree().Today(space_id);
  std::vector<TidyRow> rows;
  for (const std::string& id : ids) {
    if (const TabNode* node = model->tree().Get(id)) {
      rows.push_back({id, node->url, node->split_id});
    }
  }
  std::vector<std::string> order = TidyOrderByHost(rows);
  if (order == ids) {
    std::move(done).Run(false);
    return true;
  }
  space_actions::MoveRows(
      window, std::move(order), DropTarget::Today(space_id, 0), /*confirmed=*/true, /*ask=*/false,
      base::BindOnce(
          [](base::OnceCallback<void(bool)> done, base::expected<space_actions::MoveStatus, TreeError> moved) {
            std::move(done).Run(moved.has_value());
          },
          std::move(done)));
  return true;
}

// ---- Services and the Dock ---------------------------------------------------------------------------------------

bool CluSystemService::OpenServiceText(std::string_view text) {
  if (!Enabled(kBetaShareToRioKey)) {
    return false;
  }
  const std::optional<GURL> url = FirstWebUrlInText(text);
  CluWindowState* window = CurrentWindow();
  if (!url) {
    return false;
  }
  platform_->ActivateApp();
  if (!window) {
    // No window yet: the last space opens with it.
    CluSpacesService* spaces = CluSpacesService::Get();
    if (!spaces || !spaces->list().FindSpace(spaces->list().last_space()) ||
        RefuseLockedSpace(*spaces, spaces->list().last_space())) {
      return false;
    }
    mini_windows::OpenUrlInSpace(spaces->list().last_space(), *url);
    return true;
  }
  if (!window->CreateRow(*url, std::nullopt, /*activate=*/true).has_value()) {
    return false;
  }
  ShowWindow(window);
  return true;
}

bool CluSystemService::SendServiceTextToSpace(std::string_view text, const std::string& space_id) {
  if (!Enabled(kBetaShareToRioKey)) {
    return false;
  }
  const std::optional<GURL> url = FirstWebUrlInText(text);
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!url || !IsPlausibleSpaceId(space_id) || !spaces || !spaces->list().FindSpace(space_id) ||
      RefuseLockedSpace(*spaces, space_id)) {
    return false;
  }
  platform_->ActivateApp();
  mini_windows::OpenUrlInSpace(space_id, *url);
  return true;
}

bool CluSystemService::OpenUrlsDroppedOnDock(const std::vector<GURL>& urls) {
  if (urls.empty() || !Enabled(kBetaShareToRioKey) || !IsDockSender(platform_->AppleEventSender())) {
    return false;
  }
  // Every URL must be a web page; anything else (a .webloc, a file) stays with Chromium.
  if (!std::ranges::all_of(urls, &IsOpenableWebUrl)) {
    return false;
  }
  CluWindowState* window = CurrentWindow();
  if (!window) {
    return false;
  }
  bool opened = false;
  for (size_t i = 0; i < urls.size(); ++i) {
    opened |= window->CreateRow(urls[i], std::nullopt, /*activate=*/i + 1 == urls.size()).has_value();
  }
  if (opened) {
    ShowWindow(window);
  }
  return opened;
}

// ---- tests -------------------------------------------------------------------------------------------------------

void CluSystemService::SetPlatformForTesting(std::unique_ptr<Platform> platform) {
  platform_ = std::move(platform);
}

void CluSystemService::ResetForTesting() {
  settings_observation_.Reset();
  spaces_observation_.Reset();
  spotlight_timer_.Stop();
  spotlight_debounce_.Stop();
  history_tracker_.TryCancelAll();
  pending_history_ = 0;
  pending_spaces_.clear();
  ++spotlight_generation_;
  indexed_ids_.clear();
  replace_spotlight_ = false;
  if (platform_) {
    if (menu_bar_on_) {
      platform_->SetMenuBarExtra(false);
    }
    if (services_on_) {
      platform_->SetServicesProvider(false);
    }
  }
  SetActiveFocusFilter(std::nullopt);
  started_ = spotlight_on_ = menu_bar_on_ = services_on_ = focus_on_ = shortcuts_on_ = false;
  platform_.reset();
}

}  // namespace clu::system
