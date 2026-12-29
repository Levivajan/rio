// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_plan.h"

#include <array>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "clu/browser/importer/clu_sidebar_file.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_space_rules.h"

namespace clu {

namespace {

constexpr std::array<std::string_view, 12> kColors = {
    "slate", "red",  "orange", "amber",  "lime",   "green",
    "teal",  "cyan", "blue",   "indigo", "violet", "pink"};

// The id a previous run made for `key`, when that row still exists with the same kind.
const TabNode* Alive(const std::map<std::string, std::string>& import_map,
                     const CluTabTree& tree,
                     const std::string& key,
                     bool folder) {
  const auto it = import_map.find(key);
  if (it == import_map.end()) {
    return nullptr;
  }
  const TabNode* node = tree.Get(it->second);
  return node && node->is_folder() == folder ? node : nullptr;
}

TabNode NewRow(const ImportNode& n, const std::string& id, int64_t now) {
  TabNode row;
  row.id = id;
  row.kind = n.folder ? NodeKind::kFolder : NodeKind::kTab;
  if (n.folder) {
    row.title_override = n.title;
    row.collapsed = n.collapsed;
    row.custom_icon = n.icon;
  } else {
    row.url = n.url;
    row.pinned_url = n.url;
    row.title = n.title;
    row.title_override = n.title_override;
    row.container_id = n.container_id;
  }
  row.created_at = now;
  row.last_active_at = now;
  return row;
}

}  // namespace

ImportRows::ImportRows() = default;
ImportRows::ImportRows(ImportRows&&) = default;
ImportRows& ImportRows::operator=(ImportRows&&) = default;
ImportRows::~ImportRows() = default;

ImportRows PlanPinnedRows(const std::vector<ImportNode>& nodes,
                          const std::string& space_id,
                          const std::map<std::string, std::string>& import_map,
                          const CluTabTree& tree,
                          const NewIdCallback& new_id,
                          int64_t now) {
  ImportRows out;
  // Where each source key's children go: the folder row (made now or kept), its space and its level.
  struct Place {
    std::string folder_id;
    std::string space_id;
    int depth = 0;
  };
  std::map<std::string, Place> places;
  // Positions of new rows per list, after the rows already there.
  std::map<std::string, int> next_position;
  auto position_in = [&](const std::string& list_key) {
    return next_position[list_key]++;
  };

  for (const ImportNode& n : nodes) {
    Place parent{std::string(), space_id, 0};
    if (!n.parent_key.empty()) {
      const auto it = places.find(n.parent_key);
      // A parent that was skipped (a junk row) takes its subtree along.
      if (it == places.end()) {
        continue;
      }
      parent = it->second;
    }
    if (const TabNode* kept = Alive(import_map, tree, n.key, n.folder)) {
      if (n.folder) {
        places[n.key] = {kept->id, kept->space_id, tree.Depth(kept->id)};
      }
      continue;
    }
    if (n.folder && parent.depth + 1 > kMaxFolderDepth) {
      // Too deep: its children go into the parent, in order.
      places[n.key] = parent;
      continue;
    }
    const std::string id = new_id.Run();
    TabNode row = NewRow(n, id, now);
    row.section = Section::kPinned;
    row.space_id = parent.space_id;
    row.parent_id = parent.folder_id;
    row.position = position_in(parent.space_id + "/" + parent.folder_id);
    if (n.folder) {
      places[n.key] = {id, parent.space_id, parent.depth + 1};
    } else {
      ++out.tabs;
    }
    out.mapped.emplace_back(n.key, id);
    out.rows.push_back(std::move(row));
  }
  return out;
}

ImportRows PlanBookmarkRows(const std::vector<ImportNode>& nodes,
                            const std::string& space_id,
                            const std::map<std::string, std::string>& import_map,
                            const CluTabTree& tree,
                            const NewIdCallback& new_id,
                            int64_t now) {
  // Only rows that stay count: a Today row archives and a pinned row goes back to its pinned URL.
  std::set<std::string> urls;
  for (const TabNode* row : tree.All()) {
    if (!row->is_tab() || row->section == Section::kToday) {
      continue;
    }
    if (row->pinned_url) {
      urls.insert(*row->pinned_url);
    }
    if (row->section == Section::kFavorite) {
      urls.insert(row->url);
    }
  }
  std::vector<ImportNode> kept;
  kept.reserve(nodes.size());
  int duplicates = 0;
  for (const ImportNode& n : nodes) {
    if (!n.folder && !Alive(import_map, tree, n.key, /*folder=*/false) &&
        urls.contains(n.url)) {
      ++duplicates;
      continue;
    }
    ImportNode node = n;
    node.collapsed = node.folder;
    kept.push_back(std::move(node));
  }
  // Drop folders with no tab left below them, the root included, unless an earlier run made them. Children follow
  // their parent, so walking backwards settles every subfolder before its parent.
  std::set<std::string> live;
  std::set<std::string> empty;
  for (auto it = kept.rbegin(); it != kept.rend(); ++it) {
    if (it->folder && !live.contains(it->key) &&
        !Alive(import_map, tree, it->key, /*folder=*/true)) {
      empty.insert(it->key);
      continue;
    }
    if (!it->parent_key.empty()) {
      live.insert(it->parent_key);
    }
  }
  std::erase_if(kept, [&](const ImportNode& n) {
    return n.folder && empty.contains(n.key);
  });
  ImportRows out =
      PlanPinnedRows(kept, space_id, import_map, tree, new_id, now);
  out.duplicates += duplicates;
  return out;
}

ImportRows PlanFavoriteRows(const std::vector<ImportNode>& nodes,
                            const std::map<std::string, std::string>& import_map,
                            const CluTabTree& tree,
                            const NewIdCallback& new_id,
                            int64_t now) {
  ImportRows out;
  // The same page in two containers is two accounts, so it is two favorites.
  std::set<std::pair<std::string, std::string>> urls;
  for (const std::string& id : tree.Favorites()) {
    if (const TabNode* f = tree.Get(id)) {
      urls.emplace(f->container_id, f->pinned_url.value_or(f->url));
      urls.emplace(f->container_id, f->url);
    }
  }
  size_t count = tree.Favorites().size();
  for (const ImportNode& n : nodes) {
    if (n.folder || Alive(import_map, tree, n.key, /*folder=*/false)) {
      continue;
    }
    if (!urls.emplace(n.container_id, n.url).second) {
      ++out.duplicates;
      continue;
    }
    if (count >= static_cast<size_t>(kMaxFavorites)) {
      ++out.over_cap;
      continue;
    }
    const std::string id = new_id.Run();
    TabNode row = NewRow(n, id, now);
    row.section = Section::kFavorite;
    row.position = static_cast<int>(count++);
    ++out.tabs;
    out.mapped.emplace_back(n.key, id);
    out.rows.push_back(std::move(row));
  }
  return out;
}

ImportRows PlanTodayRows(const std::vector<ImportNode>& nodes,
                         const std::string& space_id,
                         const std::map<std::string, std::string>& import_map,
                         const CluTabTree& tree,
                         const NewIdCallback& new_id,
                         int64_t now) {
  ImportRows out;
  int position = 0;
  for (const ImportNode& n : nodes) {
    if (n.folder || Alive(import_map, tree, n.key, /*folder=*/false)) {
      continue;
    }
    const std::string id = new_id.Run();
    TabNode row = NewRow(n, id, now);
    // A Today row has no pinned URL.
    row.pinned_url.reset();
    row.section = Section::kToday;
    row.space_id = space_id;
    row.position = position++;
    ++out.tabs;
    out.mapped.emplace_back(n.key, id);
    out.rows.push_back(std::move(row));
  }
  return out;
}

SidebarRoom RoomForSidebar(const SidebarPlan& plan,
                           const CluSpaceList& list,
                           const std::set<std::string>& going,
                           base::FunctionRef<std::optional<std::string>(std::string_view)> mapped) {
  std::set<std::string> new_profiles;
  for (const SidebarProfilePlan& p : plan.profiles) {
    const std::optional<std::string> id = mapped(base::StrCat({"profile:", p.key}));
    if (!id || !list.FindProfile(*id) || going.contains(*id)) {
      new_profiles.insert(p.key);
    }
  }
  // The import reuses a mapped space only while it is in its imported profile; one the user moved to another profile is
  // made again, so it counts as new here too.
  size_t new_spaces = 0;
  for (const SidebarSpacePlan& s : plan.spaces) {
    const std::optional<std::string> id = mapped(s.key);
    const SpaceEntry* space = id ? list.FindSpace(*id) : nullptr;
    if (!space || new_profiles.contains(s.profile_key) ||
        space->profile_id != mapped(base::StrCat({"profile:", s.profile_key}))) {
      ++new_spaces;
    }
  }
  size_t spaces = 0;
  for (const SpaceEntry& space : list.spaces()) {
    spaces += going.contains(space.profile_id) ? 0 : 1;
  }
  size_t profiles = 0;
  for (const ProfileEntry& profile : list.profiles()) {
    profiles += going.contains(profile.id) ? 0 : 1;
  }
  if (spaces + new_spaces > kMaxSpaces) {
    return SidebarRoom::kTooManySpaces;
  }
  return profiles + new_profiles.size() > kMaxProfiles ? SidebarRoom::kTooManyProfiles : SidebarRoom::kFits;
}

std::string_view ImportSpaceColor(size_t space_count) {
  return kColors[space_count % kColors.size()];
}

}  // namespace clu
