// Copyright 2026 The Rio Authors. All rights reserved.

// CluWindowState's rows and pages: how the model's rows map to
// this window's TabStripModel. The strip notifies synchronously and must not change while it does, so anything that
// changes the strip in answer to a notification runs from a posted task.

#include <algorithm>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/back_forward_menu_model.h"
#include "clu/browser/ai/clu_ai_client.h"
#include "clu/browser/ai/clu_shift_key.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_page_state.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tidy.h"
#include "clu/browser/multitask/clu_peek_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_container_guard.h"
#include "clu/browser/ui/webui/clu_live_folders.h"
#include "clu/browser/ui/webui/clu_space_history_guard.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_tab_menu.h"
#include "clu/browser/ui/webui/clu_tab_thumbnails.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_sidebar_peek.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_sidebar_peek.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/common/referrer.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/idle/idle.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/base/models/menu_model.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

namespace clu {

namespace {

// Keys, clicks or pointer moves this recent mean someone is at the Mac (LinkUserPresent), in seconds.
constexpr int kPresentWithin = 60;

void PostToSelf(base::WeakPtr<CluWindowState> self,
                base::OnceCallback<void(CluWindowState*)> task) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> self,
             base::OnceCallback<void(CluWindowState*)> task) {
            if (self) {
              std::move(task).Run(self.get());
            }
          },
          std::move(self), std::move(task)));
}

// A user's mute, as the tab strip's audio icon sets it: a plain WebContents::SetAudioMuted() is undone by
// SoundContentSettingObserver on the page's next navigation.
void SetPageMuted(content::WebContents* contents, bool muted) {
  SetTabAudioMuted(contents, muted, TabMutedReason::kAudioIndicator,
                   std::string());
}

// Whether a window of `self`'s profile other than `self` holds a page of `row_id`, one its window adopted or one
// still waiting for its rows (the id its restored history carries).
bool RowPageInOtherWindow(const std::string& row_id,
                          BrowserWindowInterface* self) {
  for (BrowserWindowInterface* browser : GetAllBrowserWindowInterfaces()) {
    if (browser == self || browser->GetProfile() != self->GetProfile() ||
        browser->IsDeleteScheduled()) {
      continue;
    }
    TabStripModel* strip = browser->GetTabStripModel();
    for (int i = 0; strip && i < strip->count(); ++i) {
      content::WebContents* contents = strip->GetWebContentsAt(i);
      if (!CluPlaceholder::Is(contents) && CluTabId::Get(contents) == row_id) {
        return true;
      }
    }
  }
  return false;
}

// General ▸ Start on a new tab: once per run, when the first window has its rows, the command bar opens for a new tab over
// the page used last, in the window in front. Not when the launch brought a page of its own (a link opened from another
// app), which is what the user came to see, and not over onboarding.
void StartOnNewTabOnce(base::WeakPtr<CluWindowState> first, bool opened_page) {
  static bool started = false;
  CluAppSettings* settings = CluAppSettings::Get();
  if (std::exchange(started, true) || opened_page || !settings ||
      !settings->GetBool(kStartOnNewTabKey) || settings->onboarding_show()) {
    return;
  }
  // The launch's other windows come up in the same turn; the last one shown is in front once it settles.
  PostToSelf(std::move(first), base::BindOnce([](CluWindowState* self) {
               BrowserWindowInterface* front =
                   GetLastActiveBrowserWindowInterfaceWithAnyProfile();
               CluWindowState* window =
                   front ? CluWindowState::GetOrCreate(front) : nullptr;
               (window ? window : self)->RunCommand("commandbar.newTab");
             }));
}

}  // namespace

// Model link ----------------------------------------------------------------------------------------------------------

void CluWindowState::OnModelLoaded() {
  if (!model_ || !model_->loaded()) {
    return;
  }
  // A window closing before its rows loaded (a hidden window NoteLaunchWindow() closes at launch) takes no page: its
  // Browser refuses tabs once its deletion is scheduled.
  if (browser_->IsDeleteScheduled()) {
    return;
  }
  model_ready_ = true;
  profile_id_ = model_->profile_id();
  // Live folders read their feeds once the first window's rows are here, then every 30 minutes.
  CluLiveFolders::Get().EnsureStarted();
  // A window a cross-profile switch made opens on the space it was made for.
  const bool for_space =
      initial_space_.has_value() && model_->FindSpace(*initial_space_);
  // A window restored after a quit in full screen comes back in full screen; a window made for a space never.
  if (!initial_space_.has_value()) {
    space_actions::RestoreFullScreenOnce(this);
  }
  SettleSpace();
  if (launch_space_ == space_id_) {
    launched_on_ = space_id_;
  }
  std::vector<std::pair<std::string, int64_t>> seeds;
  for (const TabNode* node : model_->tree().All()) {
    if (node->is_tab()) {
      seeds.emplace_back(node->id, node->last_active_at);
    }
  }
  mru_.SeedIfEmpty(seeds);
  // Pages the strip got before the rows were read become rows (or placeholders). In a window the launch's
  // session restore brought back, Chromium made a page for every row it saved; only the page the window shows stays,
  // and the other rows wait unloaded until clicked (UnloadRestoredPage()).
  // Read from what NoteLaunchWindow() recorded while the window was built, never from
  // CreatedBySessionRestore() now. SessionRestoreImpl::ShowBrowser() calls set_is_session_restore(false) before this
  // runs; in 158 that setter ignores its argument, but a fixed setter would turn the unload off without a sound.
  TabStripModel* strip = browser_->GetTabStripModel();
  adopting_launch_restore_ = launch_ordinal_.has_value();
  const size_t rows_before = model_->tree().All().size();
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* page = strip->GetWebContentsAt(i);
    AdoptPage(page, /*opening=*/std::ranges::any_of(
                  opening_pages_, [page](const auto& p) { return p.get() == page; }));
  }
  adopting_launch_restore_ = false;
  opening_pages_.clear();
  if (for_space) {
    initial_space_.reset();
    ActivateSpaceTarget();
  } else {
    // A window opened for a row (Move Tab to New Window) shows that row's space.
    if (tabs::TabInterface* tab = ActiveTab()) {
      const TabNode* node =
          model_->tree().Get(CluTabId::Get(tab->GetContents()));
      if (node && !node->space_id.empty() &&
          model_->FindSpace(node->space_id)) {
        if (launch_space_ != space_id_) {
          space_id_ = node->space_id;
        } else if (node->space_id != space_id_) {
          // The launch knows the space this window showed. On an empty one the session has no page
          // to select and brings back a page of a space the window showed before; that page stays behind.
          ActivateSpaceTarget();
        }
      }
    }
    if (tabs::TabInterface* tab = ActiveTab()) {
      // A page that became the active tab before the rows were read (an extension's tab) is the space's active row.
      NoteActivation(nullptr, tab->GetContents());
    } else {
      RestoreOrEmpty();
    }
  }
  if (CluSpacesService* spaces = CluSpacesService::Get();
      spaces && model_->FindSpace(space_id_)) {
    spaces->SetLastSpace(space_id_);
  }
  launch_space_.reset();
  space_actions::SaveWindowSpaces();
  UpdatePageShown();
  MarkDirty();
  NotifyFrameReady();
  if (!shell_->is_mini()) {
    StartOnNewTabOnce(GetWeakPtr(),
                      model_->tree().All().size() > rows_before);
  }
}

void CluWindowState::RestoreOrEmpty() {
  CluModelService* m = model();
  // A window the launch closed (a hidden one the asynchronous restore brought back) takes no page: Browser CHECKs
  // that nothing is inserted once its delete is scheduled.
  if (browser_->IsDeleteScheduled()) {
    return;
  }
  if (!m || ActiveTab()) {
    RemovePlaceholderIfUnused();
    return;
  }
  // The first window of the run shows its space's restored row; only that page loads. Never by taking the page
  // from the window the launch's session restore put it in. A restored window that showed the empty state (its
  // new-tab placeholder came back) shows it again, and the other window keeps its page.
  const std::string launch = m->TakeLaunchRow(space_id_);
  if (!launch.empty() &&
      (FindTab(launch) || !RowPageInOtherWindow(launch, browser_)) &&
      ActivateRow(launch)) {
    return;
  }
  // A real page of this window (startup's new-tab page went in front of it). In the space the launch brought the window
  // back on, only that space's: a page left from another one would take the window there (ActivateRow()).
  const bool stays = launched_on_ == space_id_;
  for (const std::string& id : mru_.list()) {
    if (FindTab(id) && (!stays || m->IsInSpace(id, space_id_))) {
      ActivateRow(id);
      return;
    }
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* page = strip->GetWebContentsAt(i);
    if (!CluPlaceholder::Is(page) &&
        (!stays || m->IsInSpace(CluTabId::Get(page), space_id_))) {
      ActivateTab(strip->GetTabAtIndex(i));
      return;
    }
  }
  ShowEmpty();
}

bool CluWindowState::IsRowPage(content::WebContents* contents) const {
  return model_ && model_->loaded() && contents && CluTabId::Has(contents) &&
         model_->tree().Get(CluTabId::Get(contents)) != nullptr;
}

void CluWindowState::SetModelReadyForTesting(bool ready) {
  model_ready_ = false;
  if (ready) {
    OnModelLoaded();
  }
}

void CluWindowState::AdoptPage(content::WebContents* contents, bool opening) {
  CluModelService* m = model();
  if (!m || CluPlaceholder::Is(contents)) {
    return;
  }
  // Only the window's own opening new-tab pages (taken when it was built, before any extension could send them
  // on) are placeholders. A page an extension made is a tab: as a placeholder it would be hidden from chrome.tabs.query
  // and deleted by RemovePlaceholderIfUnused(), so the id chrome.tabs.create returned would be gone by the next call
  // ("No tab with id: N").
  // An opening page an extension navigated before the rows were read (tabs.update on tabs.onCreated) shows a site
  // now: hiding it would leave that site running with no row and drop the id the extension just used, so it is a row.
  // A new-tab override's own page (chrome-extension://) stays the window's start page.
  if (opening && !IsNewTabPageContents(contents) &&
      !contents->GetVisibleURL().SchemeIs("chrome-extension")) {
    opening = false;
  }
  // A window's new-tab placeholder keeps its committed entry, so the session saves it, and Chromium brings it back
  // with its window: the launch's restore, or the crash restore into a window that shows rows. It is a placeholder
  // again, never a Today row. Its entry reads as restored until it loads; at launch it may have loaded before the
  // rows were read.
  if (!opening && IsNewTabPageContents(contents)) {
    content::NavigationController& controller = contents->GetController();
    opening = adopting_launch_restore_ ||
              (controller.GetEntryCount() == 1 &&
               controller.GetEntryAtIndex(0)->IsRestored());
  }
  if (opening) {
    // Clu has no new-tab page; the window shows its restored row or the empty state instead.
    CluPlaceholder::Mark(contents);
    PostToSelf(GetWeakPtr(),
               base::BindOnce([](CluWindowState* self) {
                 self->RestoreOrEmpty();
               }));
    return;
  }
  // Keep no history (beta.spacePrivacy): a page of a row already in such a space records nothing from its first
  // commit; a new row gets the same from OnModelChanged().
  CluSpaceHistoryGuard::Apply(contents);
  const std::string id = CluTabId::Get(contents);
  const bool restored = CluTabId::TakeRestored(contents);
  if (const TabNode* row = m->tree().Get(id)) {
    // Chromium brought the page back (session restore, Recently Closed, "Continue where you left off") with the id of
    // a row that is still here: it is that row's page again. When the row already shows a page, this one is a copy:
    // it stops naming the row at once and goes once the strip settles.
    if (restored) {
      if (RowShowsElsewhere(id, contents)) {
        CluTabId::Set(contents,
                      base::Uuid::GenerateRandomV4().AsLowercaseString());
        PostToSelf(GetWeakPtr(),
                   base::BindOnce(
                       [](base::WeakPtr<content::WebContents> copy,
                          std::string row_id, CluWindowState* self) {
                         self->DropRestoredCopy(copy.get(), row_id);
                       },
                       contents->GetWeakPtr(), id));
      } else {
        SetPageMuted(contents, row->muted);
        ShowRestoredRowSoon(contents, /*unload_hidden=*/adopting_launch_restore_);
      }
    }
    return;
  }
  // The launch's restore brought back a page whose row is gone: the launch sweep archived it, or it closed before the
  // quit's last save. The page goes and the row stays in the archive, never back out as a Today row. When the store came
  // back from a backup or fresh, Chromium may hold the only copy of the tab: it becomes a Today row below.
  if (restored && adopting_launch_restore_ && !m->MayHaveLostRow(id)) {
    CluTabId::Set(contents, base::Uuid::GenerateRandomV4().AsLowercaseString());
    PostToSelf(GetWeakPtr(),
               base::BindOnce(
                   [](base::WeakPtr<content::WebContents> page,
                      std::string row_id, CluWindowState* self) {
                     self->DropRestoredCopy(page.get(), row_id);
                     if (!self->ActiveTab()) {
                       self->RestoreOrEmpty();
                     }
                   },
                   contents->GetWeakPtr(), id));
    return;
  }
  // A page Clu did not open (a link with target=_blank, an extension, the History menu, a page typed into the bar): a
  // Today row at the top of the space, under New Tab, as every new tab is, never under its opener.
  NewTab init;
  init.id = id;
  const std::string url = PageUrl(contents);
  init.url = IsRestorableTabUrl(url) ? url : std::string("about:blank");
  init.title = base::UTF16ToUTF8(contents->GetTitle());
  init.muted = contents->IsAudioMuted();
  init.container_id = ContainerForNewPage(contents);
  if (!contents->GetVisibleURL().is_empty() &&
      !contents->GetVisibleURL().IsAboutBlank()) {
    CluChosenContainer::Set(contents, init.container_id);
  }
  if (m->mutable_tree()
          .InsertTab(init, DropTarget::Today(space_id_, 0), m->NowMs())
          .has_value()) {
    m->Commit();
    // A restored page whose row was archived (a closed Today row): the row goes back to its own space and leaves the
    // archive, so the page is one row, never a row and an archive entry.
    if (restored) {
      reclaiming_.try_emplace(id);
      m->ReclaimArchived(
          id, base::BindOnce(
                  [](base::WeakPtr<CluWindowState> self, std::string row_id,
                     bool reclaimed) {
                    if (!self) {
                      return;
                    }
                    // By the row: a row that was in a container has a new page by now, and the old one is gone with
                    // whatever waited in it.
                    content::WebContents* page = self->LinkContents(row_id);
                    if (page && reclaimed) {
                      self->ShowRestoredRowSoon(page);
                    }
                    auto waiting = self->reclaiming_.extract(row_id);
                    if (!waiting.empty()) {
                      for (base::OnceClosure& then : waiting.mapped()) {
                        std::move(then).Run();
                      }
                    }
                  },
                  GetWeakPtr(), id));
    }
  }
}

std::string CluWindowState::ContainerForNewPage(
    content::WebContents* contents) {
  CluModelService* m = model();
  if (!m) {
    return std::string();
  }
  const CluContainers& containers = m->containers();
  if (const std::string page = ContainerOfPage(contents); !page.empty()) {
    return containers.Known(page);
  }
  const content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  // Rio put it in the profile's data, a page in there made it, or it already shows something from there.
  if (CluChosenContainer::Get(contents) || contents->HasOpener() ||
      (entry && !entry->IsInitialEntry())) {
    return std::string();
  }
  const GURL url = contents->GetVisibleURL();
  // window.open() without a script tie: content still knows the page that asked. The strip's opener is the tab in front,
  // which is another one when the page that asked is behind it (an agent's, a split's other pane).
  if (content::WebContents* source =
          contents->GetFirstWebContentsInLiveOriginalOpenerChain()) {
    return containers.ForNavigation(ContainerOfPage(source),
                                    source->GetLastCommittedURL(), url);
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  const int index = strip->GetIndexOfWebContents(contents);
  tabs::TabInterface* opener = index == TabStripModel::kNoTab
                                   ? nullptr
                                   : strip->GetOpenerOfTabAt(index);
  if (opener && !CluPlaceholder::Is(opener->GetContents())) {
    return containers.ForNavigation(
        ContainerOfPage(opener->GetContents()),
        opener->GetContents()->GetLastCommittedURL(), url);
  }
  return containers.ForNewTab(url, space_id_);
}

bool CluWindowState::WaitForReclaim(const std::string& row_id,
                                    base::OnceClosure then) {
  const auto it = reclaiming_.find(row_id);
  if (it == reclaiming_.end()) {
    return false;
  }
  it->second.push_back(std::move(then));
  return true;
}

std::string CluWindowState::ContainerForLink(const std::string& row_id,
                                             const GURL& url) {
  CluModelService* m = model();
  const TabNode* row = m ? m->tree().Get(row_id) : nullptr;
  if (!row) {
    return std::string();
  }
  content::WebContents* contents = m->FindContents(row_id);
  return m->containers().ForNavigation(
      row->container_id,
      contents ? contents->GetLastCommittedURL() : GURL(row->url), url);
}

bool CluWindowState::RowShowsElsewhere(const std::string& row_id,
                                       content::WebContents* except) {
  for (BrowserWindowInterface* browser : GetAllBrowserWindowInterfaces()) {
    if (browser->GetProfile() != profile()) {
      continue;
    }
    TabStripModel* strip = browser->GetTabStripModel();
    for (int i = 0; strip && i < strip->count(); ++i) {
      content::WebContents* contents = strip->GetWebContentsAt(i);
      if (contents != except && !CluPlaceholder::Is(contents) &&
          CluTabId::Has(contents) && CluTabId::Get(contents) == row_id) {
        return true;
      }
    }
  }
  return false;
}

void CluWindowState::ShowRestoredRowSoon(content::WebContents* contents,
                                         bool unload_hidden) {
  PostToSelf(GetWeakPtr(),
             base::BindOnce(
                 [](base::WeakPtr<content::WebContents> page,
                    bool unload_hidden, CluWindowState* self) {
                   // Chromium shows the page it restored: the window goes to that row's space, as a click on it
                   // would.
                   tabs::TabInterface* active = self->ActiveTab();
                   if (page && active && active->GetContents() == page.get() &&
                       CluTabId::Has(page.get())) {
                     const std::string row_id = CluTabId::Get(page.get());
                     self->ActivateRow(row_id);
                   } else if (page && unload_hidden) {
                     self->UnloadRestoredPage(page.get());
                   }
                 },
                 contents->GetWeakPtr(), unload_hidden));
}

void CluWindowState::UnloadRestoredPage(content::WebContents* contents) {
  TabStripModel* strip = browser_->GetTabStripModel();
  const int index = strip->GetIndexOfWebContents(contents);
  CluModelService* m = model();
  if (!m || index == TabStripModel::kNoTab || index == strip->active_index() ||
      !CluTabId::Has(contents)) {
    return;
  }
  const std::string id = CluTabId::Get(contents);
  if (!m->tree().Get(id)) {
    return;
  }
  // Every pane of the split the window shows is on screen too. Asked of the model, since a split of 3
  // or 4 is no Chromium split (its other panes are the shell's hosted panes), and the active tab is read from the strip,
  // since the active page's own task may not have run yet.
  tabs::TabInterface* active = strip->GetActiveTab();
  content::WebContents* active_page = active ? active->GetContents() : nullptr;
  if (const SplitRow* shown =
          active_page && CluTabId::Has(active_page)
              ? m->SplitOf(CluTabId::Get(active_page))
              : nullptr;
      shown && std::ranges::contains(shown->tab_ids, id)) {
    return;
  }
  const std::optional<split_tabs::SplitTabId> split =
      strip->GetTabAtIndex(index)->GetSplit();
  if (split && active && active->GetSplit() == split) {
    return;
  }
  // A split the window does not show leaves the strip first, as Clu's own change, so the detach ends
  // no Chromium split and the model keeps the user's split (OnStripSplitRemoved() would dissolve it).
  multitask_->RemoveStripSplitOf(id);
  // The row keeps what the quit wrote into it (the window-closing sync); only the page goes, so no close or archive
  // runs, and a click loads the row again from its URL and history.
  dropping_.insert(id);
  strip->DetachAndDeleteWebContentsAt(index);
  MarkDirty();
}

void CluWindowState::DropRestoredCopy(content::WebContents* copy,
                                      const std::string& row_id) {
  TabStripModel* strip = browser_->GetTabStripModel();
  if (!copy || strip->GetIndexOfWebContents(copy) == TabStripModel::kNoTab) {
    return;
  }
  // The row's own page shows instead (it moves here from another window), else the empty state.
  if (strip->GetActiveWebContents() == copy && !ActivateRow(row_id)) {
    ShowEmpty();
  }
  // The strip never empties: an empty strip closes the window.
  EnsurePlaceholder();
  const int index = strip->GetIndexOfWebContents(copy);
  if (index != TabStripModel::kNoTab) {
    strip->DetachAndDeleteWebContentsAt(index);
  }
  RemovePlaceholderIfUnused();
  UpdatePageShown();
  MarkDirty();
}

void CluWindowState::NoteActivation(content::WebContents* old_contents,
                                    content::WebContents* new_contents) {
  const bool new_is_row = new_contents && !CluPlaceholder::Is(new_contents);
  CluModelService* m = model();
  if (!m) {
    if (new_is_row) {
      const std::string& id = CluTabId::Get(new_contents);
      last_active_at_.insert_or_assign(
          id, static_cast<double>(
                  base::Time::Now().InMillisecondsSinceUnixEpoch()));
      mru_.Touch(id);
      // A private window's placeholder (its opening new-tab page) goes once a page shows.
      PostToSelf(GetWeakPtr(), base::BindOnce([](CluWindowState* self) {
                   self->RemovePlaceholderIfUnused();
                 }));
    }
    return;
  }
  const int64_t now = m->NowMs();
  CluTabTree& tree = m->mutable_tree();
  // The idle clock of the row being left starts now.
  if (old_contents && !CluPlaceholder::Is(old_contents) &&
      CluTabId::Has(old_contents)) {
    if (TabNode* node = tree.Mutable(CluTabId::Get(old_contents))) {
      node->last_active_at = now;
    }
  }
  if (new_is_row) {
    const std::string id = CluTabId::Get(new_contents);
    if (TabNode* node = tree.Mutable(id)) {
      node->last_active_at = now;
      mru_.Touch(id);
      if (node->section == Section::kFavorite || node->space_id == space_id_) {
        // A favorite is remembered as the active tab of the space it was opened from.
        tree.MutableSpaceState(space_id_).active_tab_id = id;
      }
    }
    PostToSelf(GetWeakPtr(), base::BindOnce([](CluWindowState* self) {
                 self->RemovePlaceholderIfUnused();
               }));
  }
  m->CommitSoon();
}

void CluWindowState::SyncRowFromPage(content::WebContents* contents,
                                     bool with_history) {
  CluModelService* m = model();
  if (!m || CluPlaceholder::Is(contents) || !CluTabId::Has(contents)) {
    return;
  }
  const std::string id = CluTabId::Get(contents);
  const TabNode* node = m->tree().Get(id);
  if (!node || !node->is_tab()) {
    return;
  }
  const std::string url = PageUrl(contents);
  const std::string title =
      CleanTitle(base::UTF16ToUTF8(contents->GetTitle()));
  const bool url_changed = IsRestorableTabUrl(url) && url != node->url;
  // An anchored row away from its pinned URL keeps the title it had there.
  const bool title_changed =
      !title.empty() && title != node->title &&
      !(node->anchored() && IsOffPinned(url, node->pinned_url));
  std::optional<std::string> nav;
  bool nav_changed = false;
  if (with_history && node->section == Section::kToday) {
    // Anchored rows restore at their pinned URL without history, so only Today rows keep it.
    nav = CaptureNavState(contents);
    nav_changed = nav != node->nav_state;
  }
  if (!url_changed && !title_changed && !nav_changed) {
    return;
  }
  TabNode* row = m->mutable_tree().Mutable(id);
  if (url_changed) {
    row->url = url;
  }
  if (title_changed) {
    row->title = title;
  }
  if (nav_changed) {
    row->nav_state = std::move(nav);
  }
  m->CommitSoon();
}

void CluWindowState::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  thumbnails_->OnTabStripModelChanged(change);
  switch (change.type()) {
    case TabStripModelChange::kInserted:
      for (const auto& inserted : change.GetInsert()->contents) {
        AdoptPage(inserted.contents);
      }
      break;
    case TabStripModelChange::kRemoved: {
      std::vector<ClosedPage> closed;
      const bool window_closing = tab_strip_model->closing_all();
      for (const auto& removed : change.GetRemove()->contents) {
        content::WebContents* contents = removed.contents;
        // The background placeholder went (an extension closed it): another takes its place once the strip settles.
        if (contents && CluPlaceholder::Is(contents) && !window_closing) {
          PostToSelf(GetWeakPtr(), base::BindOnce([](CluWindowState* self) {
                       self->RemovePlaceholderIfUnused();
                     }));
        }
        if (!contents || CluPlaceholder::Is(contents) ||
            !CluTabId::Has(contents)) {
          continue;
        }
        const std::string id = CluTabId::Get(contents);
        if (removed.remove_reason == TabRemovedReason::kInsertedIntoSidePanel) {
          continue;
        }
        // Moved to another window: the row stays with its page while that window is a Clu window. A window without
        // Clu's shell (an extension's popup) shows no rows, so a move there counts as a close once the page lands.
        if (removed.remove_reason ==
            TabRemovedReason::kInsertedIntoOtherTabStrip) {
          ClosedPage page;
          page.row_id = id;
          page.was_active = selection.old_contents == contents;
          PostToSelf(
              GetWeakPtr(),
              base::BindOnce(
                  [](base::WeakPtr<content::WebContents> moved,
                     ClosedPage page, CluWindowState* self) {
                    tabs::TabInterface* tab =
                        moved ? tabs::TabInterface::MaybeGetFromContents(
                                    moved.get())
                              : nullptr;
                    BrowserWindowInterface* to =
                        tab ? tab->GetBrowserWindowInterface() : nullptr;
                    if (!to || CluShell::From(to)) {
                      return;
                    }
                    page.capture = CluModelService::Capture(moved.get());
                    std::vector<ClosedPage> pages;
                    pages.push_back(std::move(page));
                    self->HandleClosedPages(std::move(pages));
                  },
                  contents->GetWeakPtr(), std::move(page)));
          continue;
        }
        // A page this window closed itself: the row already changed.
        if (dropping_.erase(id)) {
          continue;
        }
        CluModelService* m = model();
        if (!m || !m->tree().Get(id)) {
          continue;
        }
        // The window closes (or the app quits): rows stay, with the page's last URL and history.
        if (window_closing) {
          SyncRowFromPage(contents, /*with_history=*/true);
          continue;
        }
        ClosedPage page;
        page.row_id = id;
        page.capture = CluModelService::Capture(contents);
        page.was_active = selection.old_contents == contents;
        closed.push_back(std::move(page));
      }
      if (window_closing) {
        if (CluModelService* m = model()) {
          m->Commit();
        }
      }
      if (!closed.empty()) {
        PostToSelf(GetWeakPtr(),
                   base::BindOnce(
                       [](std::vector<ClosedPage> pages, CluWindowState* self) {
                         self->HandleClosedPages(std::move(pages));
                       },
                       std::move(closed)));
      }
      break;
    }
    case TabStripModelChange::kReplaced: {
      // A discard swaps the page's WebContents: the new one keeps the row id.
      const TabStripModelChange::Replace* replace = change.GetReplace();
      if (replace->old_contents && replace->new_contents) {
        if (CluPlaceholder::Is(replace->old_contents)) {
          CluPlaceholder::Mark(replace->new_contents);
        } else if (CluExtensionTab::Is(replace->old_contents)) {
          CluExtensionTab::Mark(replace->new_contents);
        }
        if (!CluPlaceholder::Is(replace->old_contents) &&
            CluTabId::Has(replace->old_contents)) {
          const std::string id = CluTabId::Get(replace->old_contents);
          CluTabId::Set(replace->new_contents, id);
          // The new page does not carry the old one's mute; the row's mute holds.
          CluModelService* m = model();
          const TabNode* row = m ? m->tree().Get(id) : nullptr;
          SetPageMuted(replace->new_contents,
                       row ? row->muted : replace->old_contents->IsAudioMuted());
        }
      }
      break;
    }
    default:
      break;
  }
  // A closing window's last activations are no use: the rows keep the times they had.
  if (selection.active_tab_changed() && !tab_strip_model->closing_all()) {
    NoteActivation(selection.old_contents, selection.new_contents);
    Hover(std::nullopt, std::nullopt);
  }
  // A closed command bar target leaves the session without one.
  if (command_ && command_->target_tab_id &&
      !FindTab(*command_->target_tab_id)) {
    command_->target_tab_id.reset();
  }
  if (multitask_) {
    multitask_->OnTabStripModelChanged(change, selection);
  }
  UpdatePageShown();
  MarkDirty();
}

void CluWindowState::OnSplitTabChanged(const SplitTabChange& change) {
  if (multitask_) {
    multitask_->OnSplitTabChanged(change);
  }
}

void CluWindowState::OnTabChangedAt(tabs::TabInterface* tab,
                                    TabChangeType change_type) {
  if (tab && change_type == TabChangeType::kAll) {
    SyncRowFromPage(tab->GetContents(), /*with_history=*/true);
    // The tab hover card shows the page's title as it is now ("Settings" became "Settings - About Rio").
    if (hover_surface_ && hover_surface_->surface == "tab-hover" &&
        CluTabId::Has(tab->GetContents()) &&
        CluTabId::Get(tab->GetContents()) == hover_row_id_) {
      const std::string row = hover_row_id_;
      Hover(row, hover_anchor_);
    }
  }
  MarkDirty();
}

void CluWindowState::HandleClosedPages(std::vector<ClosedPage> pages) {
  CluModelService* m = model();
  if (!m) {
    return;
  }
  for (ClosedPage& page : pages) {
    // The strip already showed its neighbor; the close rules pick the row that takes the closed row's place.
    std::optional<std::string> next;
    const bool shown_now_by_strip = page.was_active;
    if (shown_now_by_strip) {
      next = NextRowAfterClose(page.row_id);
    }
    m->CloseRow(page.row_id, std::move(page.capture));
    if (shown_now_by_strip) {
      LinkActivate(next);
    }
  }
}

// Pages --------------------------------------------------------------------------------------------------------------

void CluWindowState::LoadRowPage(const TabNode& row, bool background) {
  // Browser CHECKs that nothing is inserted once its delete is scheduled (a task posted before the window closed).
  if (browser_->IsDeleteScheduled()) {
    return;
  }
  CluModelService* m = model();
  std::string url = row.url;
  std::optional<std::string> nav;
  if (row.section == Section::kToday) {
    nav = row.nav_state;
  }
  // Cmd+Shift+T after closing an anchored row brings back its last URL and history.
  if (m) {
    if (auto reopen = m->TakeReopenOverride(row.id)) {
      url = reopen->first;
      nav = reopen->second;
    }
  }
  std::unique_ptr<content::WebContents> contents =
      CreateRowPage(row, GURL(url), /*initially_hidden=*/background);
  const bool restored = nav && RestoreNavState(contents.get(), *nav);
  // After the history: the id goes onto every restored entry too (clu_row_stamp.h).
  CluTabId::Set(contents.get(), row.id);
  SetPageMuted(contents.get(), row.muted);
  content::WebContents* page = contents.get();
  TabStripModel* strip = browser_->GetTabStripModel();
  strip->InsertWebContentsAt(
      strip->count(), std::move(contents),
      background ? AddTabTypes::ADD_NONE : AddTabTypes::ADD_ACTIVE);
  if (restored) {
    page->GetController().LoadIfNecessary();
    return;
  }
  const GURL gurl(url);
  if (!IsRestorableTabUrl(url) || gurl.IsAboutBlank()) {
    return;
  }
  content::NavigationController::LoadURLParams params(gurl);
  params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
  page->GetController().LoadURLWithParams(params);
}

std::unique_ptr<content::WebContents> CluWindowState::CreateRowPage(
    const TabNode& row,
    const GURL& url,
    bool initially_hidden) {
  std::unique_ptr<content::WebContents> page = CreatePageInContainer(
      profile(), UsesContainer(url) ? row.container_id : std::string(),
      initially_hidden);
  if (!url.is_empty() && !url.IsAboutBlank()) {
    CluChosenContainer::Set(page.get(), row.container_id);
  }
  return page;
}

void CluWindowState::ReplaceRowPage(
    const std::string& row_id,
    const content::NavigationController::LoadURLParams* load) {
  CluModelService* m = model();
  tabs::TabInterface* tab = FindTab(row_id);
  const TabNode* row = m ? m->tree().Get(row_id) : nullptr;
  if (!tab || !row || browser_->IsDeleteScheduled()) {
    return;
  }
  content::WebContents* old = tab->GetContents();
  const GURL url = load ? load->url : GURL(row->url);
  // With a load the row stays in its container, so the tab keeps its history. Without one the row says what is left.
  std::optional<std::string> nav;
  if (load) {
    nav = CaptureNavState(old);
  } else if (row->section == Section::kToday) {
    nav = row->nav_state;
  }
  std::unique_ptr<content::WebContents> page = CreateRowPage(
      *row, url, old->GetVisibility() == content::Visibility::HIDDEN);
  const bool restored = nav && RestoreNavState(page.get(), *nav);
  CluTabId::Set(page.get(), row_id);
  content::WebContents* shown = page.get();
  const bool active = ActiveTab() == tab;
  // As a discard does: the tab, its place, its split and its selection stay (OnTabStripModelChanged(), kReplaced).
  std::unique_ptr<content::WebContents> gone =
      browser_->GetTabStripModel()->DiscardWebContents(old, std::move(page));
  const content::NavigationEntry* entry =
      restored ? shown->GetController().GetLastCommittedEntry() : nullptr;
  if (restored && (!load || (entry && entry->GetURL() == url))) {
    shown->GetController().LoadIfNecessary();
  } else if (load) {
    shown->GetController().LoadURLWithParams(*load);
  } else if (IsRestorableTabUrl(url.spec()) && !url.IsAboutBlank()) {
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    shown->GetController().LoadURLWithParams(params);
  }
  gone.reset();
  if (active) {
    UpdatePageShown();
  }
  MarkDirty();
}

void CluWindowState::ReloadRowIn(
    const std::string& row_id,
    const std::string& container,
    const content::NavigationController::LoadURLParams& load) {
  CluModelService* m = model();
  const TabNode* row = m ? m->tree().Get(row_id) : nullptr;
  if (!row || m->containers().Known(container) != container) {
    return;
  }
  if (row->container_id != container) {
    TabNode* node = m->mutable_tree().Mutable(row_id);
    node->container_id = container;
    node->nav_state.reset();
    if (IsRestorableTabUrl(load.url.spec())) {
      node->url = load.url.spec();
    }
    m->Commit();
  }
  ReplaceRowPage(row_id, &load);
}

void CluWindowState::OpenBesideIn(const std::string& row_id,
                                  const std::string& container,
                                  const GURL& url) {
  CluModelService* m = model();
  const TabNode* row = m ? m->tree().Get(row_id) : nullptr;
  if (!row || m->containers().Known(container) != container) {
    return;
  }
  const bool beside = row->section == Section::kToday;
  NewTab init;
  init.url = url.spec();
  init.container_id = container;
  const bool active = ActiveRowId() == row_id;
  base::expected<std::string, TreeError> id = m->mutable_tree().InsertTab(
      init,
      DropTarget::Today(beside ? row->space_id : space_id_,
                        beside ? row->position + 1 : 0),
      m->NowMs());
  if (!id.has_value()) {
    return;
  }
  m->Commit();
  if (active) {
    ActivateRow(id.value());
  }
}

void CluWindowState::ReloadMiniPageIn(
    content::WebContents* page,
    const std::string& container,
    const content::NavigationController::LoadURLParams& load) {
  TabStripModel* strip = browser_->GetTabStripModel();
  if (browser_->IsDeleteScheduled() ||
      strip->GetIndexOfWebContents(page) == TabStripModel::kNoTab) {
    return;
  }
  std::unique_ptr<content::WebContents> fresh =
      CreatePageInContainer(profile(), container);
  CluChosenContainer::Set(fresh.get(), container);
  content::WebContents* shown = fresh.get();
  std::unique_ptr<content::WebContents> gone =
      strip->DiscardWebContents(page, std::move(fresh));
  shown->GetController().LoadURLWithParams(load);
  gone.reset();
  MarkDirty();
}

tabs::TabInterface* CluWindowState::EnsurePlaceholder() {
  // As in LoadRowPage(): a closing window takes no page. ActivateTab(nullptr) does nothing.
  if (browser_->IsDeleteScheduled()) {
    return nullptr;
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    if (CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
      return strip->GetTabAtIndex(i);
    }
  }
  std::unique_ptr<content::WebContents> contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  CluPlaceholder::Mark(contents.get());
  const int index = strip->InsertWebContentsAt(
      strip->count(), std::move(contents), AddTabTypes::ADD_NONE);
  return strip->GetTabAtIndex(index);
}

void CluWindowState::RemovePlaceholderIfUnused() {
  if (!ActiveTab()) {
    return;
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  bool kept = false;
  for (int i = 0; i < strip->count();) {
    // A row shows, so no placeholder here is the active tab.
    if (!CluPlaceholder::Is(strip->GetWebContentsAt(i)) || !kept) {
      kept = kept || CluPlaceholder::Is(strip->GetWebContentsAt(i));
      ++i;
      continue;
    }
    strip->DetachAndDeleteWebContentsAt(i);
  }
  if (!kept) {
    EnsurePlaceholder();
  }
}

void CluWindowState::ShowEmpty() {
  ActivateTab(EnsurePlaceholder());
  UpdatePageShown();
  MarkDirty();
}

void CluWindowState::UpdatePageShown() {
  // Onboarding is the frame WebUI's full-window layer: the page view would sit on top of it.
  CluAppSettings* settings = CluAppSettings::Get();
  const bool onboarding = !profile()->IsOffTheRecord() && settings &&
                          settings->onboarding_show();
  // A space swipe no longer hides the page view; it fades it (SetPageOpacity()), so the pages
  // stay visible to themselves and a spring back shows the same frame again.
  shell_->SetPageShown(!onboarding && (!rows_ready() || ActiveTab() != nullptr));
  // A held page that another took the place of (a row clicked meanwhile): the hold waits for that one's paint.
  if (page_held_ && !swipe_cover_ && held_contents_ &&
      held_contents_.get() !=
          browser_->GetTabStripModel()->GetActiveWebContents()) {
    page_hold_cap_.Stop();
    RevealPageWhenPainted();
  }
}

std::optional<std::string> CluWindowState::NextRowAfter(
    const std::string& row_id) {
  CluModelService* m = model();
  if (!m) {
    return std::nullopt;
  }
  auto usable = [&](const std::string& id) {
    return id != row_id && m->IsInSpace(id, space_id_) &&
           !m->pending_clear().contains(id) && !m->WindowShowing(id, this);
  };
  for (const std::string& id : mru_.list()) {
    if (usable(id)) {
      return id;
    }
  }
  for (const std::string& id : m->tree().Today(space_id_)) {
    if (usable(id)) {
      return id;
    }
  }
  for (const std::string& id :
       m->tree().SidebarOrder(space_id_, std::string(), m->pending_clear())) {
    if (usable(id)) {
      return id;
    }
  }
  return std::nullopt;
}

std::optional<std::string> CluWindowState::NextRowAfterClose(
    const std::string& row_id) {
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node) {
    return std::nullopt;
  }
  RemovedRow removed;
  removed.node = *node;
  removed.siblings = m->tree().ListOf(*node);
  return m->NextActiveFor(this, removed, {row_id});
}

bool CluWindowState::TakePageFrom(content::WebContents* contents) {
  tabs::TabInterface* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  BrowserWindowInterface* source_browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  CluWindowState* source =
      source_browser ? CluWindowState::GetOrCreate(source_browser) : nullptr;
  if (!source || source == this) {
    return false;
  }
  const std::string id = CluTabId::Get(contents);
  // A page lives in one window at a time: the window that had it falls back to its most recent row.
  if (source->ActiveRowId() == id) {
    source->LinkActivate(source->NextRowAfter(id));
  }
  TabStripModel* source_strip = source_browser->GetTabStripModel();
  if (source_strip->count() == 1) {
    source->EnsurePlaceholder();
  }
  const int index = source_strip->GetIndexOfWebContents(contents);
  if (index == TabStripModel::kNoTab) {
    return false;
  }
  std::unique_ptr<tabs::TabModel> detached =
      source_strip->DetachTabAtForInsertion(index);
  TabStripModel* strip = browser_->GetTabStripModel();
  strip->InsertDetachedTabAt(strip->count(), std::move(detached),
                             AddTabTypes::ADD_ACTIVE);
  return true;
}

// Rows ---------------------------------------------------------------------------------------------------------------

bool CluWindowState::ActivateRow(const std::string& row_id) {
  CluModelService* m = model();
  if (!m) {
    tabs::TabInterface* tab = FindTab(row_id);
    if (tab) {
      ActivateTab(tab);
    }
    return tab != nullptr;
  }
  const TabNode* node = m->tree().Get(row_id);
  if (!node || !node->is_tab()) {
    return false;
  }
  // A row of another space takes the window to that space, as a switch does (last space, the toast).
  if (!node->space_id.empty() && node->space_id != space_id_ &&
      m->FindSpace(node->space_id)) {
    EnterSpace(node->space_id);
  }
  if (tabs::TabInterface* tab = FindTab(row_id)) {
    ActivateTab(tab);
  } else if (content::WebContents* contents = m->FindContents(row_id)) {
    if (!TakePageFrom(contents)) {
      return false;
    }
  } else {
    LoadRowPage(*node);
  }
  // A split's row brings its other pane along.
  multitask_->ShowSplitOf(row_id);
  UpdatePageShown();
  MarkDirty();
  return true;
}

base::expected<std::string, std::string> CluWindowState::CreateRow(
    const GURL& typed_url,
    const std::optional<std::string>& space_id,
    bool activate,
    const std::optional<std::string>& container) {
  // A rio:// alias opens its chrome:// page.
  const GURL url = ResolveCluUrl(typed_url);
  if (!IsTypedUrlAllowed(url)) {
    return base::unexpected("blocked-url");
  }
  CluModelService* m = model();
  if (!m) {
    // A private window: a plain tab.
    if (space_id && *space_id != space_id_) {
      return base::unexpected("not-found");
    }
    NavigateParams params(browser_, url, ui::PAGE_TRANSITION_TYPED);
    params.disposition = activate ? WindowOpenDisposition::kNewForegroundTab
                                  : WindowOpenDisposition::kNewBackgroundTab;
    Navigate(&params);
    content::WebContents* contents = params.navigated_or_inserted_contents;
    if (!contents) {
      return base::unexpected("navigation-failed");
    }
    return base::ok(CluTabId::Get(contents));
  }
  const std::string space = space_id.value_or(space_id_);
  if (!m->FindSpace(space)) {
    return base::unexpected("not-found");
  }
  NewTab init;
  init.url = url.spec();
  init.container_id = container ? m->containers().Known(*container)
                                : m->containers().ForNewTab(url, space);
  base::expected<std::string, TreeError> id = m->mutable_tree().InsertTab(
      init, DropTarget::Today(space, 0), m->NowMs());
  if (!id.has_value()) {
    return base::unexpected(std::string(TreeErrorReason(id.error())));
  }
  m->Commit();
  if (activate) {
    ActivateRow(id.value());
  }
  return base::ok(id.value());
}

bool CluWindowState::LoadRowInBackground(const std::string& row_id) {
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node || !node->is_tab()) {
    return false;
  }
  if (m->FindContents(row_id)) {
    return true;
  }
  if (browser_->IsDeleteScheduled()) {
    return false;
  }
  // The strip is never left with this page alone: it would show.
  EnsurePlaceholder();
  LoadRowPage(*node, /*background=*/true);
  MarkDirty();
  return m->FindContents(row_id) != nullptr;
}

std::optional<std::string> CluWindowState::AdoptBackgroundPage(
    std::unique_ptr<content::WebContents> contents,
    const std::string& space_id) {
  CluModelService* m = model();
  if (!contents || !m || browser_->IsDeleteScheduled()) {
    return std::nullopt;
  }
  // As CluWindowMultitask::AdoptContentsAsRow: the page keeps its Clu tab id as its row id.
  NewTab init;
  init.id = CluTabId::Get(contents.get());
  const std::string url = contents->GetLastCommittedURL().spec();
  init.url = IsRestorableTabUrl(url) ? url : std::string("about:blank");
  init.title = base::UTF16ToUTF8(contents->GetTitle());
  init.container_id = m->containers().Known(ContainerOfPage(contents.get()));
  base::expected<std::string, TreeError> id = m->mutable_tree().InsertTab(
      init, DropTarget::Today(space_id, 0), m->NowMs());
  if (!id.has_value()) {
    return std::nullopt;
  }
  m->Commit();
  CluTabId::Set(contents.get(), id.value());
  EnsurePlaceholder();
  TabStripModel* strip = browser_->GetTabStripModel();
  strip->InsertWebContentsAt(strip->count(), std::move(contents),
                             AddTabTypes::ADD_NONE);
  MarkDirty();
  return id.value();
}

void CluWindowState::CloseRowCommand(const std::optional<std::string>& row_id) {
  CluModelService* m = model();
  if (!m) {
    tabs::TabInterface* tab = row_id ? FindTab(*row_id) : ActiveTab();
    if (!tab) {
      if (!row_id) {
        browser_->GetWindow()->Close();
      }
      return;
    }
    if (const std::optional<int> index = IndexOf(tab)) {
      browser_->GetTabStripModel()->CloseWebContentsAt(
          *index, TabCloseTypes::CLOSE_USER_GESTURE |
                      TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
    }
    return;
  }
  const std::string id = row_id.value_or(ActiveRowId());
  if (id.empty()) {
    // No active tab closes the window.
    if (!row_id) {
      browser_->GetWindow()->Close();
    }
    return;
  }
  const TabNode* node = m->tree().Get(id);
  if (!node || !node->is_tab()) {
    return;
  }
  tabs::TabInterface* tab = FindTab(id);
  if (!tab) {
    // No page here: a row without a page, or one another window shows, follows the close rules at once.
    m->CloseRow(id, std::nullopt);
    return;
  }
  // The next row shows first, so the strip's own pick never flashes; then the page closes through the strip,
  // where a "Leave site?" prompt may keep it. The row changes once the page is gone (OnTabStripModelChanged).
  // A pinned or favorite row only unloads: nothing is selected after it, the card shows the empty page and the pill
  // its placeholder.
  if (ActiveRowId() == id) {
    if (node->anchored()) {
      ShowEmpty();
    } else if (const std::optional<std::string> next = NextRowAfterClose(id)) {
      ActivateRow(*next);
    } else {
      ShowEmpty();
    }
  }
  if (const std::optional<int> index = IndexOf(FindTab(id))) {
    browser_->GetTabStripModel()->CloseWebContentsAt(
        *index, TabCloseTypes::CLOSE_USER_GESTURE |
                    TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  }
}

std::optional<std::string> CluWindowState::DuplicateRow(
    const std::string& row_id,
    bool select) {
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node || !node->is_tab()) {
    return std::nullopt;
  }
  // Below a Today source, else at the top of the window's space; URL, title, mute and history come along.
  const bool from_today = node->section == Section::kToday;
  const std::string space = from_today ? node->space_id : space_id_;
  NewTab init;
  init.title = node->title;
  init.muted = node->muted;
  init.container_id = node->container_id;
  if (content::WebContents* contents = m->FindContents(row_id)) {
    init.url = PageUrl(contents);
    init.title = base::UTF16ToUTF8(contents->GetTitle());
    init.nav_state = CaptureNavState(contents);
  } else {
    init.url = node->url;
    init.nav_state = node->nav_state;
  }
  if (!IsRestorableTabUrl(init.url)) {
    init.url = node->url;
  }
  const int index = from_today ? node->position + 1 : 0;
  base::expected<std::string, TreeError> id = m->mutable_tree().InsertTab(
      init, DropTarget::Today(space, index), m->NowMs());
  if (!id.has_value()) {
    return std::nullopt;
  }
  m->Commit();
  if (select) {
    ActivateRow(id.value());
  }
  return id.value();
}

void CluWindowState::SetRowMuted(const std::string& row_id, bool muted) {
  CluModelService* m = model();
  // A private window's tab and a Mini window's page are no rows.
  if (!m || multitask_->is_mini()) {
    if (tabs::TabInterface* tab = FindTab(row_id)) {
      SetPageMuted(tab->GetContents(), muted);
      MarkDirty();
    }
    return;
  }
  TabNode* node = m->mutable_tree().Mutable(row_id);
  if (!node || !node->is_tab()) {
    return;
  }
  // The row keeps it, so every new page of the row starts muted.
  node->muted = muted;
  if (content::WebContents* contents = m->FindContents(row_id)) {
    SetPageMuted(contents, muted);
  }
  m->Commit();
}

base::expected<void, TreeError> CluWindowState::MovePrivatePages(
    const std::vector<std::string>& ids,
    const DropTarget& target) {
  if (target.section != Section::kToday) {
    return base::unexpected(TreeError::kBadTarget);
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  std::vector<tabs::TabInterface*> moved;
  for (const std::string& id : ids) {
    tabs::TabInterface* tab = FindTab(id);
    if (!tab) {
      return base::unexpected(TreeError::kNotFound);
    }
    // A split's pages stay side by side in the strip.
    if (tab->IsSplit()) {
      return base::unexpected(TreeError::kBadTarget);
    }
    if (!std::ranges::contains(moved, tab)) {
      moved.push_back(tab);
    }
  }
  if (moved.empty()) {
    return base::unexpected(TreeError::kNotFound);
  }
  // The window's list is its pages in strip order (TakeSnapshot()), here without the moved ones.
  std::vector<tabs::TabInterface*> rest;
  for (int i = 0; i < strip->count(); ++i) {
    tabs::TabInterface* tab = strip->GetTabAtIndex(i);
    if (!CluPlaceholder::Is(tab->GetContents()) &&
        !std::ranges::contains(moved, tab)) {
      rest.push_back(tab);
    }
  }
  if (target.index < 0 || static_cast<size_t>(target.index) > rest.size()) {
    return base::unexpected(TreeError::kBadTarget);
  }
  tabs::TabInterface* before = static_cast<size_t>(target.index) < rest.size()
                                   ? rest[static_cast<size_t>(target.index)]
                                   : nullptr;
  if (before && before->IsSplit()) {
    return base::unexpected(TreeError::kBadTarget);
  }
  // Each lands right before `before`, or at the end, so the moved pages keep the given order.
  for (tabs::TabInterface* tab : moved) {
    const int from = strip->GetIndexOfTab(tab);
    int to = strip->count() - 1;
    if (before) {
      const int at = strip->GetIndexOfTab(before);
      to = from < at ? at - 1 : at;
    }
    if (from != to) {
      strip->MoveWebContentsAt(from, to, /*select_after_move=*/false);
    }
  }
  MarkDirty();
  return {};
}

namespace {

// The app settings AI tab's Tidy Tab Titles switch: on unless stored as
// false, and on where there are no app settings (clu_unittests).
bool TidyTitlesOn() {
  CluAppSettings* settings = CluAppSettings::Get();
  return !settings || settings->Global().FindBool("ai.tidyTitles").value_or(true);
}

}  // namespace

base::expected<void, TreeError> CluWindowState::MoveRows(
    const std::vector<std::string>& ids,
    const DropTarget& target,
    bool toast) {
  CluModelService* m = model();
  if (!m || ids.empty()) {
    return base::unexpected(TreeError::kNotFound);
  }
  const std::string active = ActiveRowId();
  CluTabTree& tree = m->mutable_tree();
  // Tidy Tab Titles: Today tabs pinned without a rename get a tidier title.
  std::vector<std::string> pinning;
  if (target.section == Section::kPinned && TidyTitlesOn()) {
    for (const std::string& id : ids) {
      const TabNode* node = tree.Get(id);
      if (node && node->is_tab() && node->section == Section::kToday &&
          node->title_override.value_or(std::string()).empty()) {
        pinning.push_back(id);
      }
    }
  }
  base::expected<void, TreeError> result =
      ids.size() == 1 ? tree.Move(ids[0], target, m->NowMs())
                      : tree.MoveMany(ids, target, m->NowMs());
  if (!result.has_value()) {
    if (toast) {
      ShowToast(std::string(TreeErrorText(result.error())), std::nullopt,
                base::Milliseconds(1500));
    }
    return result;
  }
  // The on-device model names the tab about a second later; its rules answer when the Mac has no model.
  for (const std::string& id : pinning) {
    const TabNode* node = tree.Get(id);
    if (!node) {
      continue;
    }
    AskOnDeviceModel(
        {"title", node->title, node->url},
        base::BindOnce(&CluWindowState::ApplyTidyTitle, GetWeakPtr(), id,
                       node->title, node->url));
  }
  m->Commit();
  // The window stays in its space; if its row left the space, the next row shows.
  if (!active.empty() && !m->IsInSpace(active, space_id_)) {
    LinkActivate(NextRowAfter(active));
  }
  return result;
}

base::expected<std::string, TreeError> CluWindowState::CreateGroup(
    const std::vector<std::string>& ids,
    const std::string& name,
    const std::string& color) {
  CluModelService* m = model();
  if (!m) {
    return base::unexpected(TreeError::kNotFound);
  }
  // The group is made in the space of the first row that can be in one.
  std::string space_id;
  for (const std::string& id : ids) {
    const TabNode* node = m->tree().Get(id);
    if (node && node->is_tab() && node->section != Section::kFavorite) {
      space_id = node->space_id;
      break;
    }
  }
  CluModelService::MovedRows before = m->CopyLayout(space_id);
  base::expected<std::string, TreeError> group =
      m->mutable_tree().CreateGroup(ids, name, color, m->NowMs());
  if (group.has_value()) {
    m->Commit();
    const size_t count = m->tree().GroupTabs(group.value()).size();
    m->OfferLayoutUndo(
        std::move(before), group.value(),
        base::StrCat({"Grouped ", base::NumberToString(count),
                      count == 1 ? " tab" : " tabs"}),
        this);
  }
  return group;
}

base::expected<void, TreeError> CluWindowState::TidyRows(
    const std::vector<std::string>& ids,
    const std::string& space_id) {
  CluModelService* m = model();
  if (!m || !m->FindSpace(space_id)) {
    return base::unexpected(TreeError::kNotFound);
  }
  CluModelService::MovedRows before = m->CopyLayout(space_id);
  const base::expected<void, TreeError> moved =
      MoveRows(ids, DropTarget::Today(space_id, 0), /*toast=*/false);
  if (moved.has_value()) {
    m->OfferLayoutUndo(std::move(before), std::string(), "Tidied Today", this);
  }
  return moved;
}

base::expected<void, TreeError> CluWindowState::MoveGroup(
    const std::string& group_id,
    const DropTarget& target) {
  CluModelService* m = model();
  const TabGroup* found = m ? m->tree().GetGroup(group_id) : nullptr;
  if (!found) {
    return base::unexpected(TreeError::kNotFound);
  }
  if (target.section == Section::kFavorite) {
    return base::unexpected(TreeError::kBadTarget);
  }
  if (space_actions::IsCrossProfile(this, target)) {
    // The rows keep their ids there; the group is made again around them once they have moved.
    const std::vector<std::string> ids = m->tree().GroupTabs(group_id);
    DropTarget to = target;
    to.group_id.clear();
    space_actions::MoveRows(
        this, ids, to, /*confirmed=*/false, /*ask=*/true,
        base::BindOnce(
            [](TabGroup group, std::vector<std::string> ids,
               std::string space_id,
               base::expected<space_actions::MoveStatus, TreeError> moved) {
              CluSpacesService* spaces = CluSpacesService::Get();
              const SpaceEntry* space =
                  spaces ? spaces->list().FindSpace(space_id) : nullptr;
              CluModelService* owner =
                  space ? spaces->LoadedModel(space->profile_id) : nullptr;
              if (!owner || !moved.has_value() ||
                  moved.value() != space_actions::MoveStatus::kMoved) {
                return;
              }
              if (const base::expected<std::string, TreeError> made =
                      owner->mutable_tree().CreateGroup(
                          ids, group.name, group.color, owner->NowMs());
                  made.has_value()) {
                owner->mutable_tree().MutableGroup(made.value())->collapsed =
                    group.collapsed;
                owner->Commit();
              }
            },
            *found, ids, target.space_id));
    return base::ok();
  }
  const std::string active = ActiveRowId();
  const base::expected<void, TreeError> moved =
      m->mutable_tree().MoveGroup(group_id, target, m->NowMs());
  if (!moved.has_value()) {
    return moved;
  }
  m->Commit();
  // As MoveRows(): the window stays in its space.
  if (!active.empty() && !m->IsInSpace(active, space_id_)) {
    LinkActivate(NextRowAfter(active));
  }
  return moved;
}

void CluWindowState::ApplyTidyTitle(const std::string& row_id,
                                    const std::string& title,
                                    const std::string& url,
                                    std::optional<std::string> answer) {
  CluModelService* m = model();
  TabNode* node = m ? m->mutable_tree().Mutable(row_id) : nullptr;
  // Renamed meanwhile, or no longer pinned: the user's choice stands.
  if (!node || node->section != Section::kPinned ||
      !node->title_override.value_or(std::string()).empty()) {
    return;
  }
  std::optional<std::string> tidy =
      answer ? CleanModelTitle(*answer, kMaxTidyTitle) : std::nullopt;
  if (!tidy) {
    tidy = TidyPinnedTitle(title, GURL(url));
  }
  if (!tidy || *tidy == title) {
    return;
  }
  node->title_override = std::move(*tidy);
  m->Commit();
}

// static
void CluWindowState::OnLinkHover(content::WebContents* source,
                                 const GURL& url) {
  tabs::TabInterface* tab = tabs::TabInterface::MaybeGetFromContents(source);
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  CluWindowState* window = browser ? CluWindowState::GetOrCreate(browser) : nullptr;
  if (window) {
    window->LinkHovered(url);
  }
}

// Hover previews (ai.hoverPreviews): resting on a link with Shift held for a moment opens it in Peek, over the page.
// Shift may go down before or after the pointer reaches the link, so the key is read while a link is under the pointer.
void CluWindowState::LinkHovered(const GURL& url) {
  hover_link_timer_.Stop();
  hover_link_url_ = GURL();
  hover_shift_since_ = base::TimeTicks();
  CluAppSettings* settings = CluAppSettings::Get();
  const bool on = !settings || settings->Global()
                                   .FindBool("ai.hoverPreviews")
                                   .value_or(true);
  if (!on || is_private() || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  hover_link_url_ = url;
  if (ShiftKeyDown()) {
    hover_shift_since_ = base::TimeTicks::Now();
  }
  hover_link_timer_.Start(
      FROM_HERE, kHoverShiftPoll,
      base::BindRepeating(
          [](base::WeakPtr<CluWindowState> window) {
            if (!window) {
              return;
            }
            if (!ShiftKeyDown()) {
              window->hover_shift_since_ = base::TimeTicks();
              return;
            }
            const base::TimeTicks now = base::TimeTicks::Now();
            if (window->hover_shift_since_.is_null()) {
              window->hover_shift_since_ = now;
            }
            if (now - window->hover_shift_since_ < kHoverPreviewDelay) {
              return;
            }
            window->hover_link_timer_.Stop();
            const GURL url = std::move(window->hover_link_url_);
            window->hover_link_url_ = GURL();
            // A Peek already shows (the Shift+click opened it): the preview never replaces it.
            const bool peek_open =
                window->multitask_ && window->multitask_->has_peek();
            if (!peek_open && !window->ActiveRowId().empty()) {
              CluPeek& peek = window->multitask().peek();
              peek.Open(window->ActiveRowId(), url, content::Referrer());
              peek.Summarize();
              window->WatchHoverPreview(
                  display::Screen::Get()->GetCursorScreenPoint());
            }
          },
          GetWeakPtr()));
}

// The Peek covers the page, so the page no longer reports the pointer leaving its link. The cursor is read
// instead: once it moves past the link's reach from where the preview opened, a preview the hover opened closes.
// A Peek the user clicked open stays.
void CluWindowState::WatchHoverPreview(const gfx::Point& origin) {
  hover_preview_on_card_ = false;
  hover_preview_origin_ = origin;
  hover_preview_timer_.Start(
      FROM_HERE, kHoverShiftPoll,
      base::BindRepeating(
          [](base::WeakPtr<CluWindowState> window, gfx::Point origin) {
            if (window && window->CloseHoverPreviewIfLeft(
                              origin,
                              display::Screen::Get()->GetCursorScreenPoint())) {
              window->hover_preview_timer_.Stop();
            }
          },
          GetWeakPtr(), origin));
}

bool CluWindowState::CloseHoverPreviewIfLeft(const gfx::Point& origin,
                                             const gfx::Point& cursor) {
  if (!multitask_ || !multitask_->has_peek() ||
      !multitask_->peek().from_hover()) {
    return true;
  }
  CluPeek& peek = multitask_->peek();
  const bool capturing = IsCapturingScreenshotOn(peek.page());
  // The Capture drag moved the cursor onto the card, so once a capture has selected on the preview, the watch
  // measures from the card: after the capture ends, the preview stays while the cursor is on it.
  hover_preview_on_card_ = hover_preview_on_card_ || capturing;
  bool closes = HoverPreviewClosesAt(cursor - origin, capturing);
  if (hover_preview_on_card_) {
    views::WebView* frame = shell_->frame_view();
    closes = !capturing && frame &&
             HoverPreviewLeftCard(
                 peek.card_rect(),
                 PointerInWindow(cursor, frame->GetBoundsInScreen(),
                                 shell_->chrome_state().fullscreen));
  }
  if (!closes) {
    return false;
  }
  // The shrink would keep the Peek view over the page for 250 ms, and a Shift+click aimed at the link in that time
  // would land on the closing overlay and do nothing.
  peek.CloseNow();
  return true;
}

void CluWindowState::StopHoverPreview() {
  hover_link_timer_.Stop();
  hover_link_url_ = GURL();
  hover_shift_since_ = base::TimeTicks();
  hover_preview_timer_.Stop();
}

bool CluWindowState::KeepHoverPreview(bool left_button,
                                      bool shift,
                                      bool other_keys,
                                      const gfx::Point& cursor,
                                      bool on_close) {
  if (!multitask_ ||
      !KeepsHoverPreview(multitask_->has_peek() && multitask_->peek().from_hover(),
                         left_button, shift, other_keys, hover_preview_origin_,
                         cursor, on_close)) {
    return false;
  }
  multitask_->peek().Keep();
  return true;
}

base::expected<void, TreeError> CluWindowState::TogglePin(
    const std::string& row_id) {
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node || !node->is_tab()) {
    return base::unexpected(TreeError::kNotFound);
  }
  const std::string space = node->space_id.empty() ? space_id_ : node->space_id;
  const DropTarget target =
      node->section == Section::kPinned
          ? DropTarget::Today(space, 0)
          : DropTarget::Pinned(space, std::string(),
                               static_cast<int>(m->tree().Pinned(space).size()));
  const TabNode before = *node;
  base::expected<void, TreeError> moved =
      MoveRows({row_id}, target, /*toast=*/true);
  if (moved.has_value() && before.section == Section::kFavorite) {
    m->OfferFavoriteUndo(before, this);
  }
  return moved;
}

bool CluWindowState::ResetToPinned(const std::string& row_id) {
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node || !node->is_tab() || !node->pinned_url) {
    return false;
  }
  const std::string pinned = *node->pinned_url;
  if (content::WebContents* contents = m->FindContents(row_id)) {
    content::NavigationController::LoadURLParams params((GURL(pinned)));
    params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    contents->GetController().LoadURLWithParams(params);
    return true;
  }
  m->mutable_tree().Mutable(row_id)->url = pinned;
  m->Commit();
  return true;
}

bool CluWindowState::MoveRowToNewWindow(const std::string& row_id) {
  CluModelService* m = model();
  const TabNode* node = m ? m->tree().Get(row_id) : nullptr;
  if (!node || !node->is_tab()) {
    return false;
  }
  // The page (or a fresh one for a row without a page) goes into a new window through Chromium's navigator, which
  // opens the window; that window's state finds the row by the page's Clu tab id.
  std::unique_ptr<content::WebContents> contents;
  if (FindTab(row_id)) {
    if (ActiveRowId() == row_id) {
      LinkActivate(NextRowAfter(row_id));
    }
    TabStripModel* strip = browser_->GetTabStripModel();
    if (strip->count() == 1) {
      EnsurePlaceholder();
    }
    // Activating the next row or the placeholder may change the strip; look the page up again.
    const std::optional<int> index = IndexOf(FindTab(row_id));
    if (!index) {
      return false;
    }
    contents = strip->DetachWebContentsAtForInsertion(*index);
  } else if (m->FindContents(row_id)) {
    // Another window shows it: it moves from there when the new window activates it.
    return false;
  } else {
    contents = CreateRowPage(*node, GURL(node->url),
                             /*initially_hidden=*/false);
    CluTabId::Set(contents.get(), row_id);
    SetPageMuted(contents.get(), node->muted);
    content::NavigationController::LoadURLParams params((GURL(node->url)));
    params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    contents->GetController().LoadURLWithParams(params);
  }
  NavigateParams params(browser_, std::move(contents));
  params.disposition = WindowOpenDisposition::kNewWindow;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);
  return true;
}

int CluWindowState::ClearToday(const std::optional<std::string>& space_id) {
  CluModelService* m = model();
  return m ? m->ClearToday(space_id.value_or(space_id_), this) : 0;
}

void CluWindowState::ReopenClosed() {
  if (CluModelService* m = model()) {
    // A Clear still showing its Undo goes first (CluModelService::ReopenClosed), then a Peek closed after the last tab.
    if (m->pending_clear().empty() && multitask_ && multitask_->ReopenPeek()) {
      return;
    }
    m->ReopenClosed(this, base::DoNothing());
  }
}

std::vector<std::string> CluWindowState::RowOrder() {
  if (CluModelService* m = model()) {
    // Advanced's folders.loadedTabs: a closed folder shows its loaded tabs, so the keys that step through rows do too.
    std::set<std::string> loaded;
    if (CluAppSettings* settings = CluAppSettings::Get();
        settings && settings->GetBool(kFolderLoadedTabsKey)) {
      TabStripModel* strip = browser_->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        content::WebContents* contents = strip->GetWebContentsAt(i);
        if (!CluPlaceholder::Is(contents) && !contents->WasDiscarded()) {
          loaded.insert(CluTabId::Get(contents));
        }
      }
    }
    return m->tree().SidebarOrder(space_id_, ActiveRowId(), m->pending_clear(),
                                  loaded);
  }
  // A private window's rows are its pages, in strip order.
  std::vector<std::string> order;
  TabStripModel* strip = browser_->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    if (!CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
      order.push_back(CluTabId::Get(strip->GetWebContentsAt(i)));
    }
  }
  return order;
}

bool CluWindowState::GotoRow(int number) {
  if (number < 1) {
    return false;
  }
  const std::vector<std::string> order = RowOrder();
  // Past the last row nothing happens (Cmd+9 is the 9th row).
  if (static_cast<size_t>(number) > order.size()) {
    return false;
  }
  return ActivateRow(order[number - 1]);
}

bool CluWindowState::StepRow(int direction) {
  const std::string active = ActiveRowId();
  const std::vector<std::string> order = RowOrder();
  if (order.empty()) {
    return false;
  }
  const auto it = std::ranges::find(order, active);
  if (it == order.end()) {
    return ActivateRow(direction > 0 ? order.front() : order.back());
  }
  const int index = static_cast<int>(it - order.begin()) + direction;
  // No wrap.
  if (index < 0 || index >= static_cast<int>(order.size())) {
    return false;
  }
  return ActivateRow(order[index]);
}

void CluWindowState::SetArchivePanel(bool open) {
  if (archive_panel_ == open) {
    return;
  }
  VLOG(1) << "clu-peek archive panel open=" << open << " peek_open="
          << (sidebar_peek_ && sidebar_peek_->is_open());
  archive_panel_ = open;
  Hover(std::nullopt, std::nullopt);
  // Closing in the floating sidebar, the hold ends before the panel narrows and the pointer is checked after.
  if (!open && sidebar_peek_) {
    sidebar_peek_->LibraryClosing();
  }
  // The Library takes 417 pt: the page card gives way while it is open.
  shell_->SetLibraryOpen(open);
  // A width its Spaces view asked for lasts while it is open; it asks again when it shows.
  if (!open) {
    shell_->SetLibraryWidth(0);
    if (sidebar_peek_) {
      sidebar_peek_->LibraryClosed();
    }
  }
  // With the sidebar hidden the Library shows only in the floating sidebar, so opening it there (Cmd+Shift+L, the
  // Window menu, the command bar) opens the floating sidebar too. Where that cannot open, the Library closes again
  // rather than wait unseen for the next edge hover.
  if (open && shell_->layout().hot_zone && sidebar_peek_ &&
      !sidebar_peek_->is_open()) {
    sidebar_peek_->SetOpen(true);
    if (!sidebar_peek_->is_open()) {
      SetArchivePanel(false);
      return;
    }
  }
  MarkDirty();
}

void CluWindowState::OpenMenu(
    const std::string& menu,
    const std::optional<std::string>& node_id,
    const std::vector<std::string>& tab_ids,
    const gfx::Rect& anchor,
    base::OnceCallback<void(std::optional<std::string>)> done) {
  Hover(std::nullopt, std::nullopt);
  tab_menu_->Open(menu, node_id, tab_ids, anchor, std::move(done));
}

// CluModelService::WindowLink ----------------------------------------------------------------------------------------

const std::string& CluWindowState::LinkWindowId() {
  return window_id_;
}

std::string CluWindowState::LinkSpaceId() {
  return space_id_;
}

std::string CluWindowState::LinkActiveNodeId() {
  return ActiveRowId();
}

std::vector<std::string> CluWindowState::LinkMru() {
  return mru_.list();
}

content::WebContents* CluWindowState::LinkContents(std::string_view node_id) {
  tabs::TabInterface* tab = FindTab(node_id);
  return tab ? tab->GetContents() : nullptr;
}

void CluWindowState::LinkEachContents(
    base::FunctionRef<void(std::string_view, content::WebContents*)> each) {
  // The pages FindTab finds, in its order.
  TabStripModel* strip = browser_->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* contents = strip->GetWebContentsAt(i);
    if (!CluPlaceholder::Is(contents) && CluTabId::Has(contents)) {
      each(CluTabId::Get(contents), contents);
    }
  }
}

void CluWindowState::LinkActivate(const std::optional<std::string>& node_id) {
  if (!node_id || !ActivateRow(*node_id)) {
    ShowEmpty();
  }
}

void CluWindowState::LinkDropPage(const std::string& node_id) {
  tabs::TabInterface* tab = FindTab(node_id);
  if (!tab) {
    return;
  }
  TabStripModel* strip = browser_->GetTabStripModel();
  // The strip never empties: an empty strip closes the window.
  if (strip->count() == 1) {
    ShowEmpty();
  }
  const std::optional<int> index = IndexOf(FindTab(node_id));
  if (!index) {
    return;
  }
  // No "Leave site?" wait: the row already went to the archive or back to its pinned URL.
  dropping_.insert(node_id);
  strip->DetachAndDeleteWebContentsAt(*index);
}

void CluWindowState::LinkReloadRow(const std::string& node_id) {
  // A preview of the row's page shows its old container.
  if (multitask_ && multitask_->has_peek() &&
      multitask_->peek().source_row_id() == node_id) {
    multitask_->peek().CloseNow();
  }
  ReplaceRowPage(node_id, nullptr);
}

void CluWindowState::LinkContainerRemoved(const std::string& container_id) {
  if (multitask_ && multitask_->has_peek() &&
      ContainerOfPage(multitask_->peek().page()) == container_id) {
    multitask_->peek().CloseNow();
  }
}

void CluWindowState::LinkRowsRemoved(const std::vector<std::string>& ids) {
  for (const std::string& id : ids) {
    mru_.Remove(id);
    switcher_->TabRemoved(id);
    if (id == hover_row_id_) {
      Hover(std::nullopt, std::nullopt);
    }
  }
  UpdateEventMonitor();
  MarkDirty();
}

void CluWindowState::LinkToast(const std::string& text,
                               const std::optional<std::string>& undo_command) {
  ShowToast(text, undo_command,
            undo_command ? CluModelService::kClearUndo
                         : base::Milliseconds(1500));
}

void CluWindowState::LinkDataNotice(const std::string& text) {
  ShowToast(text, std::nullopt, base::Seconds(10));
}

void CluWindowState::LinkShowSpace(const std::string& space_id) {
  space_actions::SwitchWindowToSpace(this, space_id, /*close_source=*/false);
}

bool CluWindowState::LinkUserPresent() {
  return browser_->IsActive() && ui::CalculateIdleTime() < kPresentWithin;
}

void CluWindowState::LinkNotice(const std::string& text) {
  ShowToast(text, std::nullopt, base::Seconds(5));
}

void CluWindowState::LinkDropToasts(const std::string& command) {
  if (std::erase_if(toasts_, [&](const ToastSnapshot& toast) {
        return toast.action_command == command;
      })) {
    UpdateToastSurface();
  }
}

}  // namespace clu

namespace clu {

bool CluWindowState::OpenInternalPage(const GURL& url) {
  CluModelService* m = model();
  if (!m || !url.is_valid()) {
    return false;
  }
  // A row of the same page (scheme and host) in this space: the one already shown first, then the first in sidebar
  // order, loaded or not.
  auto same_page = [&](const std::string& spec) {
    const GURL row(spec);
    return row.SchemeIs(url.scheme()) && row.host() == url.host();
  };
  std::string found;
  const std::string active = ActiveRowId();
  if (const TabNode* node = active.empty() ? nullptr : m->tree().Get(active);
      node && same_page(node->url)) {
    found = active;
  }
  if (found.empty()) {
    for (const std::string& id :
         m->tree().SidebarOrder(space_id_, active, m->pending_clear())) {
      const TabNode* node = m->tree().Get(id);
      if (node && same_page(node->url)) {
        found = id;
        break;
      }
    }
  }
  if (found.empty()) {
    return CreateRow(url, space_id_, /*activate=*/true).has_value();
  }
  if (!ActivateRow(found)) {
    return false;
  }
  // A page of the settings (rio://settings/privacy), a section or a request in the query (Chromium's password
  // import) the row does not show yet: the row goes there.
  if (tabs::TabInterface* tab = FindTab(found);
      tab && (url.has_ref() || url.has_query() || url.path() != "/") &&
      tab->GetContents()->GetLastCommittedURL() != url) {
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    tab->GetContents()->GetController().LoadURLWithParams(params);
  }
  FocusActivePage();
  return true;
}

std::unique_ptr<ui::MenuModel> CluWindowState::NavHistoryModel(bool back) {
  return std::make_unique<BackForwardMenuModel>(
      browser_, back ? BackForwardMenuModel::ModelType::kBackward
                     : BackForwardMenuModel::ModelType::kForward);
}

void CluWindowState::OpenNavHistory(bool back, const gfx::Rect& anchor) {
  views::WebView* frame = shell_->frame_view();
  if (!frame || !frame->GetWidget() || !ActiveTab()) {
    return;
  }
  nav_menu_runner_.reset();
  nav_menu_model_ = NavHistoryModel(back);
  gfx::Rect bounds = anchor;
  views::View::ConvertRectToScreen(frame, &bounds);
  nav_menu_runner_ = std::make_unique<views::MenuRunner>(
      nav_menu_model_.get(), views::MenuRunner::CONTEXT_MENU);
  nav_menu_runner_->RunMenuAt(frame->GetWidget(), /*button_controller=*/nullptr,
                              bounds, views::MenuAnchorPosition::kTopLeft,
                              ui::mojom::MenuSourceType::kMouse);
}

}  // namespace clu
