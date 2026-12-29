// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/capabilities/clu_keep_live.h"

#include <algorithm>
#include <memory>
#include <tuple>
#include <vector>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/capabilities/clu_keep_live_rules.h"
#include "clu/browser/capabilities/clu_tab_sleep.h"
#include "components/performance_manager/public/user_tuning/prefs.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace clu {

namespace {

// The mark on a tab whose auto-discardable flag Clu cleared.
const char kHeldKey[] = "clu-keep-live";

CluKeepLive* g_instance = nullptr;

}  // namespace

// static
void CluKeepLive::Start() {
  static base::NoDestructor<CluKeepLive> instance;
  std::ignore = *instance;
  // Rio's own sleep rule runs on top of Memory Saver.
  CluTabSleep::Start();
}

// static
CluKeepLive* CluKeepLive::Get() {
  return g_instance;
}

CluKeepLive::CluKeepLive() {
  g_instance = this;
  // Memory Saver is on unless the user turned it off (a user value wins over this default).
  if (PrefService* local_state = g_browser_process->local_state()) {
    local_state->SetDefaultPrefValue(
        performance_manager::user_tuning::prefs::kMemorySaverModeState,
        base::Value(static_cast<int>(performance_manager::user_tuning::prefs::
                                         MemorySaverModeState::kEnabled)));
  }
  GlobalBrowserCollection* browsers = GlobalBrowserCollection::GetInstance();
  browsers_observation_.Observe(browsers);
  browsers->ForEach([this](BrowserWindowInterface* browser) {
    Watch(browser);
    return true;
  });
}

CluKeepLive::~CluKeepLive() = default;

bool CluKeepLive::IsHeld(content::WebContents* contents) const {
  return contents && contents->GetUserData(kHeldKey);
}

void CluKeepLive::Update() {
  ScheduleApply();
}

void CluKeepLive::OnBrowserCreated(BrowserWindowInterface* browser) {
  Watch(browser);
}

void CluKeepLive::OnBrowserClosed(BrowserWindowInterface* browser) {
  if (!watched_.erase(browser->GetSessionID().id())) {
    return;
  }
  if (TabStripModel* tabs = browser->GetTabStripModel()) {
    tabs->RemoveObserver(this);
  }
}

void CluKeepLive::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  // A discard that replaces the page moves its lifecycle unit, flag included, to the new page: Clu's mark goes with
  // it, or Clu's hold would read as an extension's and never go back.
  if (change.type() == TabStripModelChange::kReplaced &&
      IsHeld(change.GetReplace()->old_contents)) {
    change.GetReplace()->new_contents->SetUserData(
        kHeldKey, std::make_unique<base::SupportsUserData::Data>());
  }
  if (change.type() == TabStripModelChange::kInserted ||
      change.type() == TabStripModelChange::kReplaced ||
      change.type() == TabStripModelChange::kMoved) {
    ScheduleApply();
  }
}

void CluKeepLive::OnSplitTabChanged(const SplitTabChange& change) {
  ScheduleApply();
}

void CluKeepLive::Watch(BrowserWindowInterface* browser) {
  TabStripModel* tabs = browser->GetTabStripModel();
  if (!tabs || !watched_.insert(browser->GetSessionID().id()).second) {
    return;
  }
  tabs->AddObserver(this);
  ScheduleApply();
}

void CluKeepLive::ScheduleApply() {
  // After every other observer of the change: a tab's lifecycle unit exists only once Chromium's own tab strip
  // observer has run.
  if (apply_pending_) {
    return;
  }
  apply_pending_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&CluKeepLive::ApplyAll, base::Unretained(this)));
}

void CluKeepLive::ApplyAll() {
  apply_pending_ = false;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [this](BrowserWindowInterface* browser) {
        Apply(browser);
        return true;
      });
}

void CluKeepLive::Apply(BrowserWindowInterface* browser) {
  TabStripModel* tabs = browser->GetTabStripModel();
  if (!tabs) {
    return;
  }
  const bool normal = browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
  // A split of 3 or 4 is no Chromium split: the panes the window shows besides its active tab (which Chromium's
  // policy keeps) are the shell's hosted panes, held while the split shows, in a minimized or covered window too.
  tabs::TabInterface* active = tabs->GetActiveTab();
  const std::vector<content::WebContents*> shown =
      CluTabSleep::Get() ? CluTabSleep::Get()->ShownPages(browser)
                         : std::vector<content::WebContents*>();
  for (int i = 0; i < tabs->count(); ++i) {
    tabs::TabInterface* tab = tabs->GetTabAtIndex(i);
    if (!tab || !tab->GetContents()) {
      continue;
    }
    const KeepLiveFacts facts{
        .normal_window = normal,
        .split = tab->IsSplit() ||
                 (tab != active &&
                  std::ranges::contains(shown, tab->GetContents()))};
    Hold(tab->GetContents(), KeepLiveReason(facts).has_value());
  }
}

void CluKeepLive::Hold(content::WebContents* contents, bool hold) {
  auto* unit =
      resource_coordinator::TabLifecycleUnitExternal::FromWebContents(contents);
  if (!unit) {
    return;
  }
  if (hold) {
    if (!IsHeld(contents) && unit->IsAutoDiscardable()) {
      unit->SetAutoDiscardable(false);
      contents->SetUserData(kHeldKey,
                            std::make_unique<base::SupportsUserData::Data>());
    }
    return;
  }
  // Only a flag Clu cleared goes back; an extension's stays.
  if (IsHeld(contents)) {
    contents->RemoveUserData(kHeldKey);
    unit->SetAutoDiscardable(true);
  }
}

}  // namespace clu
