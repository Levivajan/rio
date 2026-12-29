// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_TAB_TREE_H_
#define CLU_BROWSER_MODEL_CLU_TAB_TREE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/function_ref.h"
#include "base/types/expected.h"
#include "clu/browser/model/clu_tab_node.h"

// The sidebar tree of one profile in memory: favorites, then per space a pinned tree with folders to depth 8 and a
// Today list. Every structural change checks the move rules before it touches anything, so
// a refused change leaves the tree as it was. Positions stay dense in every list. Changes are recorded so the store
// can write exactly the rows that changed, in one transaction (CluStore::Write).
namespace clu {

struct NewTab {
  NewTab();
  NewTab(const NewTab&);
  NewTab& operator=(const NewTab&);
  ~NewTab();

  // A fresh UUID when empty. A live page keeps its Clu tab id as its row id.
  std::string id;
  std::string url;
  std::string title;
  std::optional<std::string> nav_state;
  bool muted = false;
  std::optional<int64_t> last_active_at;
  // The container the page is in (TabNode::container_id).
  std::string container_id;
};

// The rows a change touched since the last TakeChanges(): written or deleted rows and space states.
struct TreeChanges {
  TreeChanges();
  TreeChanges(const TreeChanges&);
  TreeChanges& operator=(const TreeChanges&);
  TreeChanges(TreeChanges&&);
  TreeChanges& operator=(TreeChanges&&);
  ~TreeChanges();

  bool empty() const {
    return upserts.empty() && deletes.empty() && spaces.empty() &&
           group_upserts.empty() && group_deletes.empty();
  }

  std::set<std::string> upserts;
  std::set<std::string> deletes;
  std::set<std::string> spaces;
  std::set<std::string> group_upserts;
  std::set<std::string> group_deletes;
};

// A tab row that left the tree: the list it was in, before the removal, and its place there.
struct RemovedRow {
  RemovedRow();
  RemovedRow(const RemovedRow&);
  RemovedRow& operator=(const RemovedRow&);
  ~RemovedRow();

  TabNode node;
  std::vector<std::string> siblings;
  int index = 0;
};

class CluTabTree {
 public:
  CluTabTree();
  CluTabTree(const CluTabTree&) = delete;
  CluTabTree& operator=(const CluTabTree&) = delete;
  ~CluTabTree();

  // Spaces in sidebar order. Rows of a space that is not here are never placed (the store repairs them at load).
  void SetSpaces(std::vector<std::string> space_ids);
  const std::vector<std::string>& spaces() const { return spaces_; }
  bool HasSpace(std::string_view space_id) const;

  // Replaces the tree with repaired rows (CluTabRepair), space states and tab groups. Records no changes, except for
  // groups it had to mend: a row whose group is unknown or in another list leaves it, split-up members come together
  // and a group without rows goes.
  void Load(std::vector<TabNode> nodes,
            std::map<std::string, SpaceTabState> states,
            std::vector<TabGroup> groups = {});

  const TabNode* Get(std::string_view id) const;
  std::vector<const TabNode*> All() const;
  size_t size() const { return nodes_.size(); }

  const std::vector<std::string>& Favorites() const;
  const std::vector<std::string>& Pinned(std::string_view space_id) const;
  const std::vector<std::string>& Today(std::string_view space_id) const;
  const std::vector<std::string>& Children(std::string_view folder_id) const;
  // The list `node` sits in.
  const std::vector<std::string>& ListOf(const TabNode& node) const;

  // Folder level (a root folder is 1); 0 for anything else.
  int Depth(std::string_view id) const;
  // Folder levels a node brings along: 0 for a tab, 1 for a folder without subfolders.
  int Height(std::string_view id) const;
  // The tab ids under `id` in sidebar order (`id` itself for a tab).
  std::vector<std::string> TabsUnder(std::string_view id) const;
  // Tab rows of the list `node` sits in, folders left out, in order.
  std::vector<std::string> SiblingTabs(const TabNode& node) const;

  base::expected<std::string, TreeError> InsertTab(const NewTab& init,
                                                   const DropTarget& target,
                                                   int64_t now);
  // A folder in a space's pinned tree. An empty name is "Untitled". `index` defaults to the end of the list.
  base::expected<std::string, TreeError> CreateFolder(
      std::string_view space_id,
      std::string_view parent_id,
      std::string_view name,
      std::optional<int> index,
      int64_t now,
      std::string_view id = {});

  // Copies `ids` (tabs, and folders with what they hold) to the end of `parent_id` in `space_id`'s pinned tree: each
  // tab at its pinned URL with the name it shows, in the container it is in. Rows the tree refuses (a folder too deep,
  // a URL the policy blocks) are left out; the rest still land.
  void CopyPinned(std::vector<std::string> ids,
                  const std::string& space_id,
                  const std::string& parent_id,
                  int64_t now);

  // Every move rule, without changing anything.
  base::expected<void, TreeError> ValidateMove(std::string_view id,
                                               const DropTarget& target) const;
  base::expected<void, TreeError> Move(std::string_view id,
                                       const DropTarget& target,
                                       int64_t now);
  // Moves the nodes, in the given order, to one place, all or none. `target.index` counts the target list without
  // the moved nodes; they land together before the row at that index now (multi-select).
  base::expected<void, TreeError> MoveMany(const std::vector<std::string>& ids,
                                           const DropTarget& target,
                                           int64_t now);

  // Deletes a tab row; nullopt for an unknown id or a folder.
  std::optional<RemovedRow> RemoveTab(std::string_view id);
  // Deletes a folder and its subfolders. Their tabs go, flattened and in order, to the top of Today with the Today
  // clock starting now. Returns those tab ids.
  base::expected<std::vector<std::string>, TreeError> DeleteFolder(
      std::string_view id,
      int64_t now);

  // Every row of a space (its pinned tree with folders, and Today) leaves the tree as it was, parents and positions
  // kept, in an order AddNodes() can take back; the space's state comes along in `state`. Rows go as deletes, so the
  // store drops them. Moving a space to another profile (spaces.setProfile) takes its rows from one profile's tree
  // and adds them to the other's.
  // Its tab groups go too, into `groups`.
  std::vector<TabNode> TakeSpace(std::string_view space_id,
                                 SpaceTabState* state,
                                 std::vector<TabGroup>* groups = nullptr);
  // A tab, or a folder with everything under it, leaves the tree the same way (a cross-profile move). Empty for an
  // unknown id. A tab leaves its group; the groups inside a folder come along in `groups`.
  std::vector<TabNode> TakeSubtree(std::string_view id,
                                   std::vector<TabGroup>* groups = nullptr);
  // Rows from TakeSpace() or TakeSubtree() join as they are: each list keeps the order of their positions, after any
  // rows already there. Rows whose id the tree has, whose space is not here, or whose folder is missing are skipped.
  // Returns the ids added.
  // `groups` are the tab groups the rows name.
  std::vector<std::string> AddNodes(std::vector<TabNode> nodes,
                                    std::vector<TabGroup> groups = {});
  void SetSpaceState(std::string_view space_id, SpaceTabState state);
  // The space's state goes (its rows have left).
  void ForgetSpace(std::string_view space_id);

  // ---- tab groups (clu_tab_tree_groups.cc) ---------------------------------------

  const TabGroup* GetGroup(std::string_view group_id) const;
  std::vector<const TabGroup*> Groups() const;
  // The rows of a group in list order.
  std::vector<std::string> GroupTabs(std::string_view group_id) const;
  // A group of these rows, in the given order. It stands where the first of them in Today is, else where the first is;
  // rows of its space's other lists move there. Folders, favorites and rows of other spaces are left out, and a row
  // of a split brings the whole split. An empty name is "Group N", an unknown color the first one the space's groups
  // do not use. kBadTarget when no row is left or `group_id` is taken.
  base::expected<std::string, TreeError> CreateGroup(
      const std::vector<std::string>& tab_ids,
      std::string_view name,
      std::string_view color,
      int64_t now,
      std::string_view group_id = {});
  // The rows go to the end of the group, wherever they were in its space.
  base::expected<void, TreeError> AddToGroup(
      std::string_view group_id,
      const std::vector<std::string>& tab_ids,
      int64_t now);
  // The rows leave their groups and land right after them.
  void RemoveFromGroups(const std::vector<std::string>& tab_ids, int64_t now);
  // The whole group moves; `target.index` counts the target list without its rows. Favorites refuse it. Inside another
  // group it lands after that group.
  base::expected<void, TreeError> MoveGroup(std::string_view group_id,
                                            const DropTarget& target,
                                            int64_t now);
  // The group goes, its rows stay where they are.
  bool Ungroup(std::string_view group_id);
  // Name, color or collapsed to change in place; records the group as changed. Null for an unknown id.
  TabGroup* MutableGroup(std::string_view group_id);
  std::string NextGroupName(std::string_view space_id) const;
  std::string NextGroupColor(std::string_view space_id) const;

  // A row to change in place (title, URL, mute, icon, collapsed, nav state, last_active_at). Records the row as
  // changed. Null for an unknown id. Structural fields (section, space, parent, position) go through Move().
  TabNode* Mutable(std::string_view id);

  const SpaceTabState& SpaceState(std::string_view space_id) const;
  SpaceTabState& MutableSpaceState(std::string_view space_id);

  // Favorites left to right, then the space's visible pinned rows, then Today. Folder rows do not count; a
  // collapsed folder (or a collapsed Pinned section) hides its tabs except `active_tab_id`, which counts at that
  // place, and a closed folder's tabs in `loaded` (folders.loadedTabs). Ids in `skip` (a pending Clear) are left out.
  std::vector<std::string> SidebarOrder(
      std::string_view space_id,
      std::string_view active_tab_id,
      const std::set<std::string>& skip = {},
      const std::set<std::string>& loaded = {}) const;

  TreeChanges TakeChanges();
  // Changes taken for a write that failed go back, under any change made since (a row deleted since stays deleted).
  void RestoreChanges(const TreeChanges& changes);
  // Every row and space state counts as changed, for a file that starts over.
  void TouchAll();

 private:
  struct Place {
    std::string key;
    Section section = Section::kToday;
    std::string space_id;
    std::string parent_id;
  };

  base::expected<Place, TreeError> PlaceOf(const DropTarget& target) const;
  bool IsWithin(std::string_view id, std::string_view ancestor_id) const;
  std::vector<std::string> Descendants(std::string_view folder_id) const;
  std::vector<std::string>& ListAt(const std::string& key);
  const std::vector<std::string>& ListAtOrEmpty(const std::string& key) const;
  void Take(const std::string& key, std::string_view id);
  void Put(const std::string& key, const std::string& id, int index);
  void Renumber(const std::string& key);
  void Touch(const std::string& id);
  // Moves one node to `index` of the list `to` (counted without it) and into `group_id` (empty: none).
  void ApplyMove(TabNode& node,
                 const Place& to,
                 int index,
                 const std::string& group_id,
                 int64_t now);
  // Moves the rows together before the row at `index` of the list `to` counted without them, all into `group_id`.
  void MoveRows(const std::vector<std::string>& ids,
                const Place& to,
                int index,
                const std::string& group_id,
                int64_t now);
  // The rows of the list at `key` that are not in `ids`.
  std::vector<std::string> ListWithout(const std::string& key,
                                       const std::vector<std::string>& ids) const;
  const std::string& GroupOf(std::string_view id) const;
  // The group a row dropped at `index` of `rest` joins (groupForDrop() in src/shared/groups.ts).
  std::string GroupForDrop(const std::vector<std::string>& rest,
                           int index,
                           const std::string& wanted) const;
  // `index`, or the first place after the group it would split.
  int PastGroup(const std::vector<std::string>& rest, int index) const;
  // `ids` that are pinned or Today tabs, once each, with the rest of every split they are in.
  std::vector<std::string> Groupable(const std::vector<std::string>& ids) const;
  // After every structural change: members of one group sit together in one list, a row's group exists, a group's
  // space is its rows', and a group without rows goes.
  void TidyGroups();
  void DropGroup(const std::string& group_id);

  std::vector<std::string> spaces_;
  std::map<std::string, TabNode, std::less<>> nodes_;
  std::map<std::string, std::vector<std::string>, std::less<>> lists_;
  std::map<std::string, SpaceTabState, std::less<>> space_states_;
  std::map<std::string, TabGroup, std::less<>> groups_;
  TreeChanges changes_;
};

// The list key of a node (containerKey in tabStore.repair.ts). Folder children are keyed by folder id, so a folder
// moves with its list.
std::string ContainerKey(Section section,
                         std::string_view space_id,
                         std::string_view parent_id);
std::string ContainerKeyOf(const TabNode& node);

// Next active tab after `closed_id` leaves: the row that takes its place in `siblings`, else the one above, else
// the window's most recent tab (`mru`, most recent first) that `usable` accepts, else none. `removed` holds every row
// leaving in the same batch.
std::optional<std::string> NextActive(
    const std::vector<std::string>& siblings,
    std::string_view closed_id,
    const std::set<std::string>& removed,
    const std::vector<std::string>& mru,
    base::FunctionRef<bool(std::string_view)> usable);

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_TAB_TREE_H_
