// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_TAB_GROUP_MIRROR_H_
#define CLU_BROWSER_UI_WEBUI_CLU_TAB_GROUP_MIRROR_H_

#include <map>
#include <optional>
#include <set>
#include <string>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"

namespace clu {

class CluWindowState;

// Carries a window's tab groups to Chromium's own groups in its tab strip and back,
// so extensions see and change them with chrome.tabs.group(), chrome.tabs.ungroup() and chrome.tabGroups. The rows are
// the truth: they are stored, hold tabs without a page and span windows, while the strip's groups only cover the pages
// this window has. A change an extension makes to the strip goes to the rows first; then the strip is made to agree
// with the rows, which also undoes what they refuse (a favorite, a tab of another space).
//
// Everything runs in a task of its own: the strip cannot change while it tells its observers about a change.
class CluTabGroupMirror : public TabStripModelObserver {
 public:
  explicit CluTabGroupMirror(CluWindowState& window);
  CluTabGroupMirror(const CluTabGroupMirror&) = delete;
  CluTabGroupMirror& operator=(const CluTabGroupMirror&) = delete;
  ~CluTabGroupMirror() override;

  // The rows changed (CluModelService::Observer).
  void RowsChanged();

  // The strip's group for a tab group, once this window has a page of it.
  std::optional<tab_groups::TabGroupId> StripGroupOf(
      const std::string& group_id) const;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void TabGroupedStateChanged(
      TabStripModel* tab_strip_model,
      std::optional<tab_groups::TabGroupId> old_group,
      std::optional<tab_groups::TabGroupId> new_group,
      tabs::TabHandle tab) override;
  void OnTabGroupChanged(const TabGroupChange& change) override;

 private:
  void Schedule();
  void Run();
  // What an extension changed since the last run. True when the rows changed.
  bool TakeFromStrip();
  void PushToStrip();
  // The tab group mirrored by `strip_group`, or empty.
  std::string RowGroupOf(const tab_groups::TabGroupId& strip_group) const;

  const raw_ref<CluWindowState> window_;
  // Tab group id -> this window's strip group. In memory only: a strip group's id lasts as long as the group.
  std::map<std::string, tab_groups::TabGroupId> groups_;
  // Tabs whose strip group changed, and those that came with one: Chromium puts a link's tab into its opener's group,
  // while Rio's rows place it themselves.
  std::set<tabs::TabHandle> regrouped_;
  std::set<tabs::TabHandle> inserted_;
  // Tabs that came without a group: when one is grouped in the same go, an extension brought it from another window for
  // that group (chrome.tabs.group() moves a tab first), so its row follows into the group's space.
  std::set<tabs::TabHandle> arrived_;
  std::set<tab_groups::TabGroupId> repainted_;
  bool pushing_ = false;
  bool scheduled_ = false;
  // Session restore groups the tabs it makes as they were; the mirror waits until it is done.
  base::OneShotTimer restore_timer_;
  base::WeakPtrFactory<CluTabGroupMirror> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_TAB_GROUP_MIRROR_H_
