// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_recent_state.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/ui/webui/bridge/validation.h"

namespace clu {

namespace {

// The rows of one deleted space, and the rows on their way: a larger list is junk.
constexpr size_t kMaxRows = 10000;

std::string TextOf(const base::DictValue& dict, std::string_view key) {
  const std::string* text = dict.FindString(key);
  return text ? *text : std::string();
}

// A UUID v4, or empty.
std::string IdOf(const base::DictValue& dict, std::string_view key) {
  std::string id = TextOf(dict, key);
  return IsUuidV4(id) ? id : std::string();
}

std::vector<std::string> IdsOf(const base::ListValue* list) {
  std::vector<std::string> ids;
  std::set<std::string> seen;
  if (list) {
    for (const base::Value& value : *list) {
      if (ids.size() < kMaxRows && value.is_string() &&
          IsUuidV4(value.GetString()) && seen.insert(value.GetString()).second) {
        ids.push_back(value.GetString());
      }
    }
  }
  return ids;
}

base::ListValue ListOf(const std::vector<std::string>& ids) {
  base::ListValue list;
  for (const std::string& id : ids) {
    list.Append(id);
  }
  return list;
}

base::DictValue GroupValue(const TabGroup& group) {
  return base::DictValue()
      .Set("id", group.id)
      .Set("space", group.space_id)
      .Set("name", group.name)
      .Set("color", group.color)
      .Set("collapsed", group.collapsed);
}

std::optional<TabGroup> ReadGroup(const base::DictValue& dict) {
  TabGroup group;
  group.id = IdOf(dict, "id");
  if (group.id.empty()) {
    return std::nullopt;
  }
  group.space_id = TextOf(dict, "space");
  group.name = CleanName(TextOf(dict, "name"));
  if (group.name.empty()) {
    group.name = "Group";
  }
  const std::string color = TextOf(dict, "color");
  group.color = IsGroupColor(color) ? color : "grey";
  group.collapsed = dict.FindBool("collapsed").value_or(false);
  return group;
}

base::DictValue SplitValue(const SplitRow& split) {
  return base::DictValue()
      .Set("id", split.id)
      .Set("space", split.space_id)
      .Set("layout", SplitLayoutJson(split))
      .Set("focused", split.focused_tab_id);
}

std::optional<SplitRow> ReadSplit(const base::DictValue& dict) {
  SplitRow split;
  split.id = IdOf(dict, "id");
  std::optional<ParsedSplitLayout> layout =
      ParseSplitLayout(TextOf(dict, "layout"));
  if (split.id.empty() || !layout) {
    return std::nullopt;
  }
  split.space_id = TextOf(dict, "space");
  split.dir = layout->dir;
  split.ratio = layout->ratio.value_or(split.ratio);
  split.sizes = std::move(layout->sizes);
  split.tab_ids = std::move(layout->tab_ids);
  split.focused_tab_id = IdOf(dict, "focused");
  return split;
}

// A tab's own words (its title, a rename, its address) stay out: they are in its archive row.
base::DictValue NodeValue(const TabNode& node) {
  base::DictValue dict = base::DictValue()
                             .Set("id", node.id)
                             .Set("section", SectionName(node.section))
                             .Set("kind", KindName(node.kind))
                             .Set("position", node.position);
  if (!node.parent_id.empty()) {
    dict.Set("parent", node.parent_id);
  }
  if (!node.group_id.empty()) {
    dict.Set("group", node.group_id);
  }
  if (node.split_id) {
    dict.Set("split", *node.split_id);
  }
  if (node.muted) {
    dict.Set("muted", true);
  }
  if (node.is_folder()) {
    dict.Set("name", node.title_override.value_or(std::string()));
    dict.Set("collapsed", node.collapsed);
    if (node.custom_icon) {
      dict.Set("icon", *node.custom_icon);
    }
  }
  return dict;
}

std::optional<TabNode> ReadNode(const base::DictValue& dict,
                                const std::string& space_id) {
  TabNode node;
  node.id = IdOf(dict, "id");
  const std::optional<Section> section =
      SectionFromName(TextOf(dict, "section"));
  const std::optional<NodeKind> kind = KindFromName(TextOf(dict, "kind"));
  if (node.id.empty() || !section || *section == Section::kFavorite || !kind ||
      (*kind == NodeKind::kFolder && *section != Section::kPinned)) {
    return std::nullopt;
  }
  node.space_id = space_id;
  node.section = *section;
  node.kind = *kind;
  node.position = std::max(0, dict.FindInt("position").value_or(0));
  if (*section == Section::kPinned) {
    node.parent_id = IdOf(dict, "parent");
  }
  if (node.is_folder()) {
    node.title_override = CleanName(TextOf(dict, "name"));
    if (node.title_override->empty()) {
      node.title_override = kDefaultFolderName;
    }
    node.collapsed = dict.FindBool("collapsed").value_or(false);
    if (const std::string* icon = dict.FindString("icon");
        icon && ParseEmoji(*icon)) {
      node.custom_icon = *icon;
    }
    return node;
  }
  node.group_id = IdOf(dict, "group");
  if (std::string split = IdOf(dict, "split"); !split.empty()) {
    node.split_id = std::move(split);
  }
  node.muted = dict.FindBool("muted").value_or(false);
  return node;
}

template <typename T, typename Read>
void ReadList(const base::ListValue* list,
              size_t max,
              Read read,
              std::vector<T>& out) {
  if (!list) {
    return;
  }
  for (const base::Value& value : *list) {
    if (const base::DictValue* dict = value.GetIfDict();
        dict && out.size() < max) {
      if (auto item = read(*dict)) {
        out.push_back(std::move(*item));
      }
    }
  }
}

template <typename T>
void KeepNewest(std::vector<T>& list, size_t max) {
  if (list.size() > max) {
    list.erase(list.begin(), list.end() - max);
  }
}

}  // namespace

DeletedSpace::DeletedSpace() = default;
DeletedSpace::DeletedSpace(DeletedSpace&&) = default;
DeletedSpace& DeletedSpace::operator=(DeletedSpace&&) = default;
DeletedSpace::~DeletedSpace() = default;

RecentState::RecentState() = default;
RecentState::RecentState(RecentState&&) = default;
RecentState& RecentState::operator=(RecentState&&) = default;
RecentState::~RecentState() = default;

// static
RecentState RecentState::FromJson(std::string_view json, int64_t now) {
  RecentState out;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  ReadList<DeletedSpace>(
      dict->FindList("spaces"), kMaxSpaces,
      [&](const base::DictValue& item) -> std::optional<DeletedSpace> {
        DeletedSpace space;
        space.space_id = IdOf(item, "id");
        space.deleted_at =
            static_cast<int64_t>(item.FindDouble("at").value_or(0));
        if (space.space_id.empty() || out.FindSpace(space.space_id) ||
            now - space.deleted_at >= kArchiveRetentionMs) {
          return std::nullopt;
        }
        std::set<std::string> ids;
        ReadList<TabNode>(
            item.FindList("rows"), kMaxRows,
            [&](const base::DictValue& row) -> std::optional<TabNode> {
              std::optional<TabNode> node = ReadNode(row, space.space_id);
              return node && ids.insert(node->id).second ? std::move(node)
                                                         : std::nullopt;
            },
            space.nodes);
        ReadList<TabGroup>(item.FindList("groups"), kMaxRows, &ReadGroup,
                           space.groups);
        for (TabGroup& group : space.groups) {
          group.space_id = space.space_id;
        }
        ReadList<SplitRow>(item.FindList("splits"), kMaxRows, &ReadSplit,
                           space.splits);
        space.state.active_tab_id = IdOf(item, "active");
        space.state.pinned_collapsed =
            item.FindBool("pinnedCollapsed").value_or(false);
        space.default_container = IdOf(item, "container");
        return space;
      },
      out.spaces);
  ReadList<ClosedGroup>(
      dict->FindList("groups"), kMaxGroups,
      [](const base::DictValue& item) -> std::optional<ClosedGroup> {
        std::optional<TabGroup> group = ReadGroup(item);
        ClosedGroup closed;
        closed.tab_ids = IdsOf(item.FindList("tabs"));
        if (!group || closed.tab_ids.empty()) {
          return std::nullopt;
        }
        closed.group = std::move(*group);
        closed.whole = item.FindBool("whole").value_or(false);
        return closed;
      },
      out.groups);
  ReadList<SplitRow>(dict->FindList("splits"), kMaxSplits, &ReadSplit,
                     out.splits);
  out.moved_out = IdsOf(dict->FindList("movedOut"));
  return out;
}

std::string RecentState::ToJson() const {
  base::ListValue space_list;
  for (const DeletedSpace& space : spaces) {
    base::ListValue rows;
    for (const TabNode& node : space.nodes) {
      rows.Append(NodeValue(node));
    }
    base::ListValue space_groups;
    for (const TabGroup& group : space.groups) {
      space_groups.Append(GroupValue(group));
    }
    base::ListValue space_splits;
    for (const SplitRow& split : space.splits) {
      space_splits.Append(SplitValue(split));
    }
    space_list.Append(
        base::DictValue()
            .Set("id", space.space_id)
            .Set("at", static_cast<double>(space.deleted_at))
            .Set("rows", std::move(rows))
            .Set("groups", std::move(space_groups))
            .Set("splits", std::move(space_splits))
            .Set("active", space.state.active_tab_id)
            .Set("pinnedCollapsed", space.state.pinned_collapsed)
            .Set("container", space.default_container));
  }
  base::ListValue group_list;
  for (const ClosedGroup& closed : groups) {
    group_list.Append(GroupValue(closed.group)
                          .Set("tabs", ListOf(closed.tab_ids))
                          .Set("whole", closed.whole));
  }
  base::ListValue split_list;
  for (const SplitRow& split : splits) {
    split_list.Append(SplitValue(split));
  }
  return base::WriteJson(base::DictValue()
                             .Set("spaces", std::move(space_list))
                             .Set("groups", std::move(group_list))
                             .Set("splits", std::move(split_list))
                             .Set("movedOut", ListOf(moved_out)))
      .value_or(std::string());
}

DeletedSpace* RecentState::FindSpace(std::string_view space_id) {
  const auto it = std::ranges::find(spaces, space_id, &DeletedSpace::space_id);
  return it == spaces.end() ? nullptr : &*it;
}

void RecentState::ForgetSpace(std::string_view space_id) {
  std::erase_if(spaces, [&](const DeletedSpace& space) {
    return space.space_id == space_id;
  });
}

std::optional<DeletedSpace> RecentState::TakeSpace(std::string_view space_id) {
  DeletedSpace* found = FindSpace(space_id);
  if (!found) {
    return std::nullopt;
  }
  DeletedSpace space = std::move(*found);
  std::erase_if(spaces,
                [&](const DeletedSpace& each) { return &each == found; });
  return space;
}

const DeletedSpace* RecentState::NewestSpace() const {
  return spaces.empty() ? nullptr : &spaces.back();
}

void RecentState::AddSpace(DeletedSpace space) {
  ForgetSpace(space.space_id);
  spaces.push_back(std::move(space));
  KeepNewest(spaces, kMaxSpaces);
}

void RecentState::NoteClosed(const std::vector<std::string>& ids,
                             std::vector<ClosedGroup> closed_groups,
                             std::vector<SplitRow> closed_splits) {
  for (ClosedGroup& group : groups) {
    std::erase_if(group.tab_ids, [&](const std::string& id) {
      return std::ranges::contains(ids, id);
    });
  }
  std::erase_if(splits, [&](const SplitRow& split) {
    return std::ranges::any_of(split.tab_ids, [&](const std::string& id) {
      return std::ranges::contains(ids, id);
    });
  });
  for (ClosedGroup& closed : closed_groups) {
    // Its rows closed one by one, or some at a time: one group again, as it was last.
    const auto old = std::ranges::find_if(groups, [&](const ClosedGroup& g) {
      return g.group.id == closed.group.id;
    });
    if (old != groups.end()) {
      closed.tab_ids.insert(closed.tab_ids.end(), old->tab_ids.begin(),
                            old->tab_ids.end());
      groups.erase(old);
    }
    groups.push_back(std::move(closed));
  }
  std::erase_if(groups, [](const ClosedGroup& group) {
    return group.tab_ids.empty();
  });
  std::ranges::move(closed_splits, std::back_inserter(splits));
  KeepNewest(groups, kMaxGroups);
  KeepNewest(splits, kMaxSplits);
}

std::vector<ClosedGroup> RecentState::GroupsOf(
    const std::vector<std::string>& ids) const {
  std::vector<ClosedGroup> out;
  for (const ClosedGroup& closed : groups) {
    ClosedGroup found;
    // In the order of `ids`: rows restored together keep theirs.
    for (const std::string& id : ids) {
      if (std::ranges::contains(closed.tab_ids, id)) {
        found.tab_ids.push_back(id);
      }
    }
    if (!found.tab_ids.empty()) {
      found.group = closed.group;
      found.whole = closed.whole;
      out.push_back(std::move(found));
    }
  }
  return out;
}

const SplitRow* RecentState::FindSplit(std::string_view split_id) const {
  const auto it = std::ranges::find(splits, split_id, &SplitRow::id);
  return it == splits.end() ? nullptr : &*it;
}

void RecentState::ClearBetween(int64_t begin, int64_t end) {
  std::erase_if(spaces, [&](const DeletedSpace& space) {
    return space.deleted_at >= begin && space.deleted_at < end;
  });
  groups.clear();
  splits.clear();
}

}  // namespace clu
