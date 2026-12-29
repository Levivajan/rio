// Copyright 2026 The Rio Authors. All rights reserved.

// Tab groups in the tab tree: a group is a mark on neighbouring rows of one list,
// as in Chromium's tab strip, so a list never changes shape for it and folders, splits and Clear keep working on rows.

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/types/expected_macros.h"
#include "base/uuid.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tab_tree.h"

namespace clu {

bool IsGroupColor(std::string_view color) {
  return std::ranges::contains(kGroupColors, color);
}

const TabGroup* CluTabTree::GetGroup(std::string_view group_id) const {
  const auto it = groups_.find(group_id);
  return it == groups_.end() ? nullptr : &it->second;
}

std::vector<const TabGroup*> CluTabTree::Groups() const {
  std::vector<const TabGroup*> out;
  for (const auto& [id, group] : groups_) {
    out.push_back(&group);
  }
  return out;
}

TabGroup* CluTabTree::MutableGroup(std::string_view group_id) {
  const auto it = groups_.find(group_id);
  if (it == groups_.end()) {
    return nullptr;
  }
  changes_.group_upserts.insert(it->first);
  return &it->second;
}

const std::string& CluTabTree::GroupOf(std::string_view id) const {
  static const std::string* const kNone = new std::string();
  const TabNode* node = Get(id);
  return node ? node->group_id : *kNone;
}

std::vector<std::string> CluTabTree::GroupTabs(
    std::string_view group_id) const {
  std::vector<std::string> out;
  if (group_id.empty()) {
    return out;
  }
  for (const auto& [id, node] : nodes_) {
    if (node.group_id == group_id) {
      // The members share one list, so any of them names it.
      for (const std::string& sibling : ListOf(node)) {
        if (GroupOf(sibling) == group_id) {
          out.push_back(sibling);
        }
      }
      return out;
    }
  }
  return out;
}

std::string CluTabTree::NextGroupName(std::string_view space_id) const {
  std::set<std::string> taken;
  for (const auto& [id, group] : groups_) {
    if (group.space_id == space_id) {
      taken.insert(group.name);
    }
  }
  for (int n = 1;; ++n) {
    std::string name = base::StrCat({"Group ", base::NumberToString(n)});
    if (!taken.contains(name)) {
      return name;
    }
  }
}

std::string CluTabTree::NextGroupColor(std::string_view space_id) const {
  std::set<std::string_view> used;
  for (const auto& [id, group] : groups_) {
    if (group.space_id == space_id) {
      used.insert(group.color);
    }
  }
  for (std::string_view color : kGroupColors) {
    if (color != "grey" && !used.contains(color)) {
      return std::string(color);
    }
  }
  return "blue";
}

std::vector<std::string> CluTabTree::ListWithout(
    const std::string& key,
    const std::vector<std::string>& ids) const {
  std::vector<std::string> rest = ListAtOrEmpty(key);
  std::erase_if(rest, [&](const std::string& id) {
    return std::ranges::contains(ids, id);
  });
  return rest;
}

std::string CluTabTree::GroupForDrop(const std::vector<std::string>& rest,
                                     int index,
                                     const std::string& wanted) const {
  const int at = std::clamp(index, 0, static_cast<int>(rest.size()));
  const std::string before = at > 0 ? GroupOf(rest[at - 1]) : std::string();
  const std::string after =
      at < static_cast<int>(rest.size()) ? GroupOf(rest[at]) : std::string();
  if (!before.empty() && before == after) {
    return before;
  }
  // Elsewhere only the group next to the drop can be meant: a stale id never pulls a row across the list.
  return !wanted.empty() && (wanted == before || wanted == after)
             ? wanted
             : std::string();
}

int CluTabTree::PastGroup(const std::vector<std::string>& rest,
                          int index) const {
  int at = std::clamp(index, 0, static_cast<int>(rest.size()));
  while (at > 0 && at < static_cast<int>(rest.size()) &&
         !GroupOf(rest[at]).empty() &&
         GroupOf(rest[at]) == GroupOf(rest[at - 1])) {
    ++at;
  }
  return at;
}

void CluTabTree::MoveRows(const std::vector<std::string>& ids,
                          const Place& to,
                          int index,
                          const std::string& group_id,
                          int64_t now) {
  const std::vector<std::string> rest = ListWithout(to.key, ids);
  const std::optional<std::string> anchor =
      index >= 0 && static_cast<size_t>(index) < rest.size()
          ? std::optional<std::string>(rest[index])
          : std::nullopt;
  for (const std::string& id : ids) {
    // Each lands just before the anchor row, so the batch keeps its order.
    const std::vector<std::string> without = ListWithout(to.key, {id});
    int at = static_cast<int>(without.size());
    if (anchor) {
      const auto it = std::ranges::find(without, *anchor);
      if (it != without.end()) {
        at = static_cast<int>(it - without.begin());
      }
    }
    ApplyMove(nodes_.find(id)->second, to, at, group_id, now);
  }
}

std::vector<std::string> CluTabTree::Groupable(
    const std::vector<std::string>& ids) const {
  std::vector<std::string> out;
  auto add = [&](const std::string& id) {
    if (!std::ranges::contains(out, id)) {
      out.push_back(id);
    }
  };
  for (const std::string& id : ids) {
    const TabNode* node = Get(id);
    if (!node || !node->is_tab() || node->section == Section::kFavorite) {
      continue;
    }
    if (!node->split_id) {
      add(id);
      continue;
    }
    for (const std::string& sibling : ListOf(*node)) {
      if (Get(sibling)->split_id == node->split_id) {
        add(sibling);
      }
    }
  }
  return out;
}

base::expected<std::string, TreeError> CluTabTree::CreateGroup(
    const std::vector<std::string>& tab_ids,
    std::string_view name,
    std::string_view color,
    int64_t now,
    std::string_view group_id) {
  std::vector<std::string> rows = Groupable(tab_ids);
  if (rows.empty() || groups_.contains(group_id)) {
    return base::unexpected(TreeError::kBadTarget);
  }
  const std::string space_id = Get(rows.front())->space_id;
  std::erase_if(rows, [&](const std::string& id) {
    return Get(id)->space_id != space_id;
  });
  std::string anchor = rows.front();
  for (const std::string& id : rows) {
    if (Get(id)->section == Section::kToday) {
      anchor = id;
      break;
    }
  }
  const TabNode& at = *Get(anchor);
  Place to;
  to.key = ContainerKeyOf(at);
  to.section = at.section;
  to.space_id = at.space_id;
  to.parent_id = at.parent_id;
  int index = 0;
  for (const std::string& id : ListAtOrEmpty(to.key)) {
    if (id == anchor) {
      break;
    }
    if (!std::ranges::contains(rows, id)) {
      ++index;
    }
  }
  index = PastGroup(ListWithout(to.key, rows), index);

  TabGroup group;
  group.id = group_id.empty()
                 ? base::Uuid::GenerateRandomV4().AsLowercaseString()
                 : std::string(group_id);
  group.space_id = space_id;
  group.name = CleanName(name);
  if (group.name.empty()) {
    group.name = NextGroupName(space_id);
  }
  group.color =
      IsGroupColor(color) ? std::string(color) : NextGroupColor(space_id);
  const std::string id = group.id;
  groups_.emplace(id, std::move(group));
  changes_.group_upserts.insert(id);
  changes_.group_deletes.erase(id);
  MoveRows(rows, to, index, id, now);
  TidyGroups();
  return id;
}

base::expected<void, TreeError> CluTabTree::AddToGroup(
    std::string_view group_id,
    const std::vector<std::string>& tab_ids,
    int64_t now) {
  const TabGroup* group = GetGroup(group_id);
  const std::vector<std::string> members = GroupTabs(group_id);
  if (!group || members.empty()) {
    return base::unexpected(TreeError::kNotFound);
  }
  const std::string id = group->id;
  std::vector<std::string> rows = Groupable(tab_ids);
  std::erase_if(rows, [&](const std::string& row) {
    return Get(row)->space_id != group->space_id || GroupOf(row) == id;
  });
  if (rows.empty()) {
    return base::ok();
  }
  const TabNode& last = *Get(members.back());
  Place to;
  to.key = ContainerKeyOf(last);
  to.section = last.section;
  to.space_id = last.space_id;
  to.parent_id = last.parent_id;
  const std::vector<std::string> rest = ListWithout(to.key, rows);
  const auto it = std::ranges::find(rest, members.back());
  MoveRows(rows, to, static_cast<int>(it - rest.begin()) + 1, id, now);
  TidyGroups();
  return base::ok();
}

void CluTabTree::RemoveFromGroups(const std::vector<std::string>& tab_ids,
                                  int64_t now) {
  std::map<std::string, std::vector<std::string>> leaving;
  for (const std::string& id : Groupable(tab_ids)) {
    if (!GroupOf(id).empty()) {
      leaving[GroupOf(id)];
    }
  }
  const std::vector<std::string> rows = Groupable(tab_ids);
  for (auto& [group_id, ids] : leaving) {
    const std::vector<std::string> members = GroupTabs(group_id);
    for (const std::string& member : members) {
      if (std::ranges::contains(rows, member)) {
        ids.push_back(member);
      }
    }
    if (ids.size() == members.size()) {
      Ungroup(group_id);
      continue;
    }
    const TabNode& any = *Get(members.front());
    Place to;
    to.key = ContainerKeyOf(any);
    to.section = any.section;
    to.space_id = any.space_id;
    to.parent_id = any.parent_id;
    const std::vector<std::string> rest = ListWithout(to.key, ids);
    int after = 0;
    for (size_t i = 0; i < rest.size(); ++i) {
      if (GroupOf(rest[i]) == group_id) {
        after = static_cast<int>(i) + 1;
      }
    }
    MoveRows(ids, to, after, std::string(), now);
  }
  TidyGroups();
}

base::expected<void, TreeError> CluTabTree::MoveGroup(
    std::string_view group_id,
    const DropTarget& target,
    int64_t now) {
  const std::vector<std::string> rows = GroupTabs(group_id);
  if (rows.empty()) {
    return base::unexpected(TreeError::kNotFound);
  }
  if (target.section == Section::kFavorite) {
    return base::unexpected(TreeError::kBadTarget);
  }
  ASSIGN_OR_RETURN(const Place to, PlaceOf(target));
  const std::string id(group_id);
  TabGroup& group = groups_.find(id)->second;
  if (group.space_id != to.space_id) {
    group.space_id = to.space_id;
    changes_.group_upserts.insert(id);
  }
  MoveRows(rows, to, PastGroup(ListWithout(to.key, rows), target.index), id,
           now);
  TidyGroups();
  return base::ok();
}

bool CluTabTree::Ungroup(std::string_view group_id) {
  if (!GetGroup(group_id)) {
    return false;
  }
  const std::string id(group_id);
  for (const std::string& row : GroupTabs(id)) {
    Mutable(row)->group_id.clear();
  }
  DropGroup(id);
  return true;
}

void CluTabTree::DropGroup(const std::string& group_id) {
  groups_.erase(group_id);
  changes_.group_upserts.erase(group_id);
  changes_.group_deletes.insert(group_id);
}

void CluTabTree::TidyGroups() {
  // The list each group is in: the first one with a row of it.
  std::map<std::string, std::string> home;
  std::vector<std::string> split_up;
  for (auto& [key, list] : lists_) {
    std::set<std::string> done;
    std::string previous;
    for (const std::string& id : list) {
      const auto it = nodes_.find(id);
      if (it == nodes_.end()) {
        continue;
      }
      TabNode& node = it->second;
      if (!node.group_id.empty()) {
        const TabGroup* group = GetGroup(node.group_id);
        const bool fits =
            group && node.is_tab() && node.section != Section::kFavorite &&
            node.space_id == group->space_id &&
            home.try_emplace(node.group_id, key).first->second == key;
        if (!fits) {
          node.group_id.clear();
          Touch(id);
        }
      }
      if (node.group_id != previous) {
        if (!previous.empty()) {
          done.insert(previous);
        }
        if (!node.group_id.empty() && done.contains(node.group_id) &&
            !std::ranges::contains(split_up, key)) {
          split_up.push_back(key);
        }
        previous = node.group_id;
      }
    }
  }
  for (const std::string& key : split_up) {
    std::vector<std::string>& list = lists_.find(key)->second;
    std::vector<std::string> gathered;
    std::set<std::string> done;
    for (const std::string& id : list) {
      const std::string& group = GroupOf(id);
      if (group.empty()) {
        gathered.push_back(id);
      } else if (done.insert(group).second) {
        for (const std::string& member : list) {
          if (GroupOf(member) == group) {
            gathered.push_back(member);
          }
        }
      }
    }
    list = std::move(gathered);
    Renumber(key);
  }
  std::vector<std::string> empty;
  for (const auto& [id, group] : groups_) {
    if (!home.contains(id)) {
      empty.push_back(id);
    }
  }
  for (const std::string& id : empty) {
    DropGroup(id);
  }
}

}  // namespace clu
