// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_IMPORT_PLAN_H_
#define CLU_BROWSER_IMPORTER_CLU_IMPORT_PLAN_H_

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/model/clu_tab_node.h"

namespace clu {

class CluSpaceList;
class CluTabTree;
struct SidebarPlan;

// Imported trees to tab rows of one profile's model. The import map says which source keys a previous run made: a key
// whose row still exists with the same kind is skipped (re-import adds nothing) and stays the parent of its new
// children; a key whose row is gone is made again. Folders that would sit deeper than 8 levels (an imported folder
// moved down by the user, say) are flattened into their parent. Pure: the tree is only read.
struct ImportRows {
  ImportRows();
  ImportRows(const ImportRows&) = delete;
  ImportRows& operator=(const ImportRows&) = delete;
  ImportRows(ImportRows&&);
  ImportRows& operator=(ImportRows&&);
  ~ImportRows();

  // For CluModelService::AddImportedRows(), positions dense per list.
  std::vector<TabNode> rows;
  // {source key, row id} for the import map.
  std::vector<std::pair<std::string, std::string>> mapped;
  // New tab rows (folders not counted).
  int tabs = 0;
  // Favorites the profile already had (by URL) or that came twice; bookmarks of a page the profile already has a row for.
  int duplicates = 0;
  // Favorites past the 12-favorite cap.
  int over_cap = 0;
};

using NewIdCallback = base::RepeatingCallback<std::string()>;

// Pinned rows: `nodes` in preorder land in `space_id`'s pinned tree, roots at the end of its pinned root.
ImportRows PlanPinnedRows(const std::vector<ImportNode>& nodes,
                          const std::string& space_id,
                          const std::map<std::string, std::string>& import_map,
                          const CluTabTree& tree,
                          const NewIdCallback& new_id,
                          int64_t now);

// The other browser's bookmarks file, as one pinned folder in `space_id`: every folder lands collapsed, so
// the space shows the one "Imported bookmarks" row however many bookmarks the file holds. A bookmark of a page the
// profile keeps a row for (a favorite's URL or pinned URL, a pinned row's pinned URL, never a Today row) is a
// duplicate, never a second row, and a folder left with no tab below it is dropped. Rows a previous run made are kept
// as the user left them. Like every imported row, none has a page until it is clicked.
ImportRows PlanBookmarkRows(const std::vector<ImportNode>& nodes,
                            const std::string& space_id,
                            const std::map<std::string, std::string>& import_map,
                            const CluTabTree& tree,
                            const NewIdCallback& new_id,
                            int64_t now);

// Favorites: tabs only (folders in `nodes` are ignored), appended up to the cap, skipping URLs the profile's
// favorites already hold.
ImportRows PlanFavoriteRows(const std::vector<ImportNode>& nodes,
                            const std::map<std::string, std::string>& import_map,
                            const CluTabTree& tree,
                            const NewIdCallback& new_id,
                            int64_t now);

// Today rows: tabs only (folders in `nodes` are ignored), at the end of `space_id`'s Today list in order.
ImportRows PlanTodayRows(const std::vector<ImportNode>& nodes,
                         const std::string& space_id,
                         const std::map<std::string, std::string>& import_map,
                         const CluTabTree& tree,
                         const NewIdCallback& new_id,
                         int64_t now);

// Whether the profiles and spaces `plan` would make fit under Rio's caps. `mapped` answers the Rio id an earlier import
// gave a source key. The profiles in `going` leave first, with their spaces, so they count as free room and as not made.
enum class SidebarRoom { kFits, kTooManySpaces, kTooManyProfiles };
SidebarRoom RoomForSidebar(const SidebarPlan& plan,
                           const CluSpaceList& list,
                           const std::set<std::string>& going,
                           base::FunctionRef<std::optional<std::string>(std::string_view)> mapped);

// The space colors a sidebar import gives new spaces, in turn (SPACE_COLORS order).
std::string_view ImportSpaceColor(size_t space_count);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_IMPORT_PLAN_H_
