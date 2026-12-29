// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_RECENT_STATE_H_
#define CLU_BROWSER_MODEL_CLU_RECENT_STATE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "clu/browser/model/clu_archive_rules.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/multitask/clu_split_rules.h"

// What the archive's rows leave out of the way back: the folders, order, groups
// and splits of a deleted space, the groups and splits closed tabs were in, and the rows on their way to another
// profile. One JSON value in clu.db's settings (kRecentStateKey), so Cmd+Shift+T and the archive bring the same back
// after a restart as before it. A tab here is only an id and its place: its URL, title and history stay in its archive
// row alone, and go with it.
//
// Pure, so clu_unittests covers every junk value.
namespace clu {

// A deleted space's rows as CluModelService::DeleteSpaceRows() found them.
struct DeletedSpace {
  DeletedSpace();
  DeletedSpace(const DeletedSpace&) = delete;
  DeletedSpace& operator=(const DeletedSpace&) = delete;
  DeletedSpace(DeletedSpace&&);
  DeletedSpace& operator=(DeletedSpace&&);
  ~DeletedSpace();

  std::string space_id;
  int64_t deleted_at = 0;
  // A tab without a URL is one read back from the file.
  std::vector<TabNode> nodes;
  std::vector<TabGroup> groups;
  std::vector<SplitRow> splits;
  SpaceTabState state;
  std::string default_container;
};

struct RecentState {
  static constexpr size_t kMaxSpaces = 20;
  static constexpr size_t kMaxGroups = 100;
  static constexpr size_t kMaxSplits = 100;

  RecentState();
  RecentState(const RecentState&) = delete;
  RecentState& operator=(const RecentState&) = delete;
  RecentState(RecentState&&);
  RecentState& operator=(RecentState&&);
  ~RecentState();

  // Junk entries are skipped, and spaces deleted before the archive's retention, whose tabs are gone from it.
  static RecentState FromJson(std::string_view json, int64_t now);
  std::string ToJson() const;

  DeletedSpace* FindSpace(std::string_view space_id);
  void ForgetSpace(std::string_view space_id);
  std::optional<DeletedSpace> TakeSpace(std::string_view space_id);
  // Null while there is none.
  const DeletedSpace* NewestSpace() const;
  void AddSpace(DeletedSpace space);

  // Rows closed: the groups and the split they were in. A row counts in the last group and split it closed in only.
  void NoteClosed(const std::vector<std::string>& ids,
                  std::vector<ClosedGroup> closed_groups,
                  std::vector<SplitRow> closed_splits);
  // The groups the archive rows `ids` closed in, with the rows among `ids` only.
  std::vector<ClosedGroup> GroupsOf(const std::vector<std::string>& ids) const;
  const SplitRow* FindSplit(std::string_view split_id) const;

  // Browsing data from `begin` to `end` is cleared. Groups and splits carry no time, so all of them go.
  void ClearBetween(int64_t begin, int64_t end);

  // Oldest first, each list at most its cap.
  std::vector<DeletedSpace> spaces;
  std::vector<ClosedGroup> groups;
  std::vector<SplitRow> splits;
  // Rows a cross-profile move took out of this profile, from then until this file has let go of them. A crash in between
  // leaves them in both profiles, and the next launch ends the move (CluModelService::EndMovesTo()).
  std::vector<std::string> moved_out;
};

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_RECENT_STATE_H_
