// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_tab_group_mirror.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/web_contents.h"

namespace clu {

namespace {

constexpr base::TimeDelta kRestoreRetry = base::Milliseconds(500);

// The row of a strip tab, or empty (the background placeholder, a page without a row).
std::string RowOf(tabs::TabInterface* tab) {
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  return contents && !CluPlaceholder::Is(contents) && CluTabId::Has(contents)
             ? CluTabId::Get(contents)
             : std::string();
}

// kGroupColors is Chromium's color list in its order.
tab_groups::TabGroupColorId StripColor(const std::string& color) {
  const auto at = std::ranges::find(kGroupColors, color);
  return at == kGroupColors.end()
             ? tab_groups::TabGroupColorId::kBlue
             : static_cast<tab_groups::TabGroupColorId>(
                   at - kGroupColors.begin());
}

std::string RowColor(tab_groups::TabGroupColorId color) {
  const size_t index = static_cast<size_t>(color);
  return index < kGroupColors.size() ? std::string(kGroupColors[index])
                                     : std::string();
}

}  // namespace

CluTabGroupMirror::CluTabGroupMirror(CluWindowState& window)
    : window_(window) {
  window_->browser()->GetTabStripModel()->AddObserver(this);
  Schedule();
}

CluTabGroupMirror::~CluTabGroupMirror() = default;

void CluTabGroupMirror::RowsChanged() {
  Schedule();
}

std::optional<tab_groups::TabGroupId> CluTabGroupMirror::StripGroupOf(
    const std::string& group_id) const {
  const auto it = groups_.find(group_id);
  return it == groups_.end() ? std::nullopt : std::optional(it->second);
}

void CluTabGroupMirror::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& inserted : change.GetInsert()->contents) {
      if (inserted.tab) {
        (inserted.tab->GetGroup() ? inserted_ : arrived_)
            .insert(inserted.tab->GetHandle());
      }
    }
    Schedule();
  }
}

void CluTabGroupMirror::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabHandle tab) {
  if (!pushing_) {
    regrouped_.insert(tab);
    Schedule();
  }
}

void CluTabGroupMirror::OnTabGroupChanged(const TabGroupChange& change) {
  if (!pushing_ && change.type == TabGroupChange::kVisualsChanged) {
    repainted_.insert(change.group);
    Schedule();
  }
}

void CluTabGroupMirror::Schedule() {
  if (scheduled_) {
    return;
  }
  scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&CluTabGroupMirror::Run,
                                weak_ptr_factory_.GetWeakPtr()));
}

void CluTabGroupMirror::Run() {
  scheduled_ = false;
  CluModelService* model = window_->model();
  TabStripModel* strip = window_->browser()->GetTabStripModel();
  // Before the rows are read there is nothing to mirror: OnModelChanged() comes once they are.
  if (!model || !model->loaded() || !strip->SupportsTabGroups() ||
      strip->closing_all() || window_->browser()->IsDeleteScheduled()) {
    regrouped_.clear();
    inserted_.clear();
    arrived_.clear();
    repainted_.clear();
    return;
  }
  if (SessionRestore::IsRestoring(window_->profile())) {
    // Its groups are the last session's copies of the rows' groups, not an extension's.
    regrouped_.clear();
    repainted_.clear();
    restore_timer_.Start(FROM_HERE, kRestoreRetry,
                         base::BindOnce(&CluTabGroupMirror::Schedule,
                                        base::Unretained(this)));
    return;
  }
  if (TakeFromStrip()) {
    model->Commit();
  }
  PushToStrip();
}

bool CluTabGroupMirror::TakeFromStrip() {
  const std::set<tabs::TabHandle> regrouped = std::exchange(regrouped_, {});
  const std::set<tabs::TabHandle> inserted = std::exchange(inserted_, {});
  const std::set<tabs::TabHandle> arrived = std::exchange(arrived_, {});
  const std::set<tab_groups::TabGroupId> repainted =
      std::exchange(repainted_, {});
  CluModelService* model = window_->model();
  CluTabTree& tree = model->mutable_tree();
  TabStripModel* strip = window_->browser()->GetTabStripModel();
  const int64_t now = model->NowMs();
  bool changed = false;

  // In strip order, so a new group keeps the order the tabs have there.
  std::vector<std::string> left;
  std::set<std::string> brought;
  std::vector<std::pair<tab_groups::TabGroupId, std::vector<std::string>>>
      joined;
  for (int i = 0; i < strip->count() && !regrouped.empty(); ++i) {
    tabs::TabInterface* tab = strip->GetTabAtIndex(i);
    if (!regrouped.contains(tab->GetHandle()) ||
        inserted.contains(tab->GetHandle())) {
      continue;
    }
    const TabNode* row = tree.Get(RowOf(tab));
    if (!row) {
      continue;
    }
    const std::optional<tab_groups::TabGroupId> group = tab->GetGroup();
    if (!group) {
      if (!row->group_id.empty()) {
        left.push_back(row->id);
      }
      continue;
    }
    if (row->group_id.empty() || RowGroupOf(*group) != row->group_id) {
      auto it = std::ranges::find(joined, *group,
                                  [](const auto& entry) { return entry.first; });
      if (it == joined.end()) {
        joined.emplace_back(*group, std::vector<std::string>());
        it = joined.end() - 1;
      }
      it->second.push_back(row->id);
      if (arrived.contains(tab->GetHandle())) {
        brought.insert(row->id);
      }
    }
  }
  // A Today row an extension brought from another window goes to the group's space. Pinned rows and favorites stay
  // where the user put them, and so does a row of another space that was in this window all along.
  const auto bring = [&](const std::vector<std::string>& rows,
                         const std::string& space_id) {
    for (const std::string& id : rows) {
      const TabNode* row = tree.Get(id);
      if (brought.contains(id) && row->section == Section::kToday &&
          row->space_id != space_id) {
        changed |=
            tree.Move(id, DropTarget::Today(space_id, 0), now).has_value();
      }
    }
  };
  if (!left.empty()) {
    tree.RemoveFromGroups(left, now);
    changed = true;
  }
  for (const auto& [strip_group, rows] : joined) {
    if (const std::string known = RowGroupOf(strip_group); !known.empty()) {
      if (const TabGroup* group = tree.GetGroup(known)) {
        bring(rows, group->space_id);
      }
      changed |= tree.AddToGroup(known, rows, now).has_value();
      continue;
    }
    const ::TabGroup* made =
        strip->group_model()->ContainsTabGroup(strip_group)
            ? strip->group_model()->GetTabGroup(strip_group)
            : nullptr;
    if (!made) {
      continue;
    }
    // The space of the tabs that were here, else the one the window shows.
    const auto here = std::ranges::find_if(rows, [&](const std::string& id) {
      return !brought.contains(id);
    });
    bring(rows, here == rows.end() ? window_->space_id()
                                   : tree.Get(*here)->space_id);
    const tab_groups::TabGroupVisualData& look = *made->visual_data();
    const base::expected<std::string, TreeError> group = tree.CreateGroup(
        rows, base::UTF16ToUTF8(look.title()), RowColor(look.color()), now);
    if (group.has_value()) {
      // The extension keeps the id it got.
      groups_.insert_or_assign(group.value(), strip_group);
      tree.MutableGroup(group.value())->collapsed = look.is_collapsed();
      changed = true;
    }
  }
  for (const tab_groups::TabGroupId& strip_group : repainted) {
    const std::string id = RowGroupOf(strip_group);
    if (id.empty() || !tree.GetGroup(id) ||
        !strip->group_model()->ContainsTabGroup(strip_group)) {
      continue;
    }
    const tab_groups::TabGroupVisualData& look =
        *strip->group_model()->GetTabGroup(strip_group)->visual_data();
    TabGroup* group = tree.MutableGroup(id);
    // A group always has a name here: an empty title keeps it.
    if (std::string name = CleanName(base::UTF16ToUTF8(look.title()));
        !name.empty()) {
      group->name = std::move(name);
    }
    if (std::string color = RowColor(look.color()); !color.empty()) {
      group->color = std::move(color);
    }
    group->collapsed = look.is_collapsed();
    changed = true;
  }
  return changed;
}

void CluTabGroupMirror::PushToStrip() {
  const base::AutoReset<bool> pushing(&pushing_, true);
  const CluTabTree& tree = window_->model()->tree();
  TabStripModel* strip = window_->browser()->GetTabStripModel();
  TabGroupModel* strip_groups = strip->group_model();

  // Tabs move while they are grouped, so they are held by handle.
  std::vector<tabs::TabHandle> loose;
  std::map<std::string, std::vector<tabs::TabHandle>> wanted;
  for (int i = 0; i < strip->count(); ++i) {
    tabs::TabInterface* tab = strip->GetTabAtIndex(i);
    const TabNode* row = tree.Get(RowOf(tab));
    if (row && !row->group_id.empty()) {
      wanted[row->group_id].push_back(tab->GetHandle());
    } else if (row && tab->GetGroup()) {
      loose.push_back(tab->GetHandle());
    }
  }
  if (!loose.empty()) {
    strip->RemoveFromGroup(loose);
  }
  for (const auto& [id, members] : wanted) {
    const TabGroup* group = tree.GetGroup(id);
    if (!group) {
      continue;
    }
    auto known = groups_.find(id);
    if (known == groups_.end() ||
        !strip_groups->ContainsTabGroup(known->second)) {
      // AddToGroupForRestore() and not AddToNewGroup(): Chromium saves the groups the latter makes, and sends them to a
      // signed-in user's other devices, once for every launch. Rio stores its groups itself.
      known = groups_
                  .insert_or_assign(id, tab_groups::TabGroupId::GenerateNew())
                  .first;
    }
    const tab_groups::TabGroupId strip_group = known->second;
    std::vector<int> outside;
    for (const tabs::TabHandle& handle : members) {
      tabs::TabInterface* tab = handle.Get();
      if (tab && tab->GetGroup() != strip_group) {
        outside.push_back(strip->GetIndexOfTab(tab));
      }
    }
    if (!outside.empty()) {
      std::ranges::sort(outside);
      strip->AddToGroupForRestore(outside, strip_group);
    }
    if (!strip_groups->ContainsTabGroup(strip_group)) {
      continue;
    }
    tab_groups::TabGroupVisualData look(base::UTF8ToUTF16(group->name),
                                        StripColor(group->color),
                                        group->collapsed);
    const tab_groups::TabGroupVisualData& now =
        *strip_groups->GetTabGroup(strip_group)->visual_data();
    if (now.title() != look.title() || now.color() != look.color() ||
        now.is_collapsed() != look.is_collapsed()) {
      strip->ChangeTabGroupVisuals(strip_group, std::move(look));
    }
  }
  std::erase_if(groups_, [&](const auto& entry) {
    return !strip_groups->ContainsTabGroup(entry.second);
  });
}

std::string CluTabGroupMirror::RowGroupOf(
    const tab_groups::TabGroupId& strip_group) const {
  for (const auto& [id, mirrored] : groups_) {
    if (mirrored == strip_group) {
      return id;
    }
  }
  return std::string();
}

}  // namespace clu
