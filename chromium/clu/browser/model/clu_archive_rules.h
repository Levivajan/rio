// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_ARCHIVE_RULES_H_
#define CLU_BROWSER_MODEL_CLU_ARCHIVE_RULES_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "clu/browser/model/clu_tab_node.h"

// The archive module's rules (src/main/archive): the auto-archive selection, the closed stack behind Cmd+Shift+T and the
// per-window recent-tab list. Pure, on an injected `now`, so clu_unittests drives every threshold.
namespace clu {

enum class ArchiveReason { kClose, kClear, kAuto, kDelete, kMini };

std::string_view ArchiveReasonName(ArchiveReason reason);
std::optional<ArchiveReason> ArchiveReasonFromName(std::string_view name);

// "Archive tabs after" (tabs.archiveAfterHours): 12, 24, 168 or 720 hours, or never. Anything else reads as
// 12. ARCHIVE_NEVER in src/shared/archive.ts.
inline constexpr int kDefaultArchiveAfterHours = 12;
inline constexpr int kArchiveNever = -1;
int ArchiveAfterHours(std::optional<double> stored);
bool IsArchiveAfterHours(double hours);
// Nullopt for kArchiveNever: the sweep leaves those tabs alone.
std::optional<int64_t> ArchiveAfterMs(int hours);
// The toast for tabs the sweep archived while nobody was looking: "Auto archived 1 tab".
std::string AutoArchivedText(size_t count);

// Retention: rows at least 90 days old, or beyond 5000 per profile, are pruned in the sweep.
inline constexpr int64_t kArchiveRetentionMs = int64_t{90} * 24 * 60 * 60 * 1000;
inline constexpr int kArchiveMaxRows = 5000;
// The sweep runs every 5 minutes, at launch, and when the setting changes.
inline constexpr int64_t kSweepIntervalMs = 5 * 60 * 1000;
// How often a waiting "Auto archived N tabs" looks for someone at the window.
inline constexpr base::TimeDelta kArchiveNoticePoll = base::Seconds(5);

// A Today tab as the sweep sees it.
struct SweepTab {
  SweepTab();
  SweepTab(const SweepTab&);
  SweepTab& operator=(const SweepTab&);
  ~SweepTab();

  std::string id;
  Section section = Section::kToday;
  int64_t last_active_at = 0;
  std::optional<std::string> split_id;
  // Active in a window, visible (a shown split pane, Peek, PiP), audible or captured: never archived now, rechecked
  // on the next sweep.
  bool held = false;
};

// sweep() in src/main/archive/sweeper.ts: Today tabs idle for at least `threshold_ms` archive, a split as one unit by
// its newest member. A negative idle time (a clock change) waits. A tab that was never active idles from the first
// sweep that saw it (`first_seen`, kept by the caller between sweeps), not from 1970.
std::vector<std::string> SelectIdleTabs(const std::vector<SweepTab>& tabs,
                                        int64_t now,
                                        int64_t threshold_ms,
                                        std::map<std::string, int64_t>& first_seen);

// A tab group some or all of whose rows closed: reopening them puts them back in it,
// or makes it again when it went with them.
struct ClosedGroup {
  ClosedGroup();
  ClosedGroup(const ClosedGroup&);
  ClosedGroup& operator=(const ClosedGroup&);
  ~ClosedGroup();

  TabGroup group;
  // The closed rows of it, in list order.
  std::vector<std::string> tab_ids;
  // No row stayed behind.
  bool whole = false;
};

// One Cmd+Shift+T entry: archive rows of a Today close or a Clear batch, or an anchored close with its last URL and
// history.
struct ClosedEntry {
  ClosedEntry();
  ClosedEntry(const ClosedEntry&);
  ClosedEntry& operator=(const ClosedEntry&);
  ~ClosedEntry();

  // kSpace: a deleted space (`space_id`), of this profile or another one.
  enum class Kind { kRows, kAnchored, kSpace };
  Kind kind = Kind::kRows;
  std::vector<std::string> archive_ids;
  std::string space_id;
  // The tab groups of those rows.
  std::vector<ClosedGroup> groups;
  std::string tab_id;
  std::string url;
  std::optional<std::string> nav_state;
  int seq = 0;
};

// The closed stack of one profile: in memory, at most 50 entries, newest last. Auto-archived rows never enter.
class ClosedStack {
 public:
  static constexpr size_t kMaxEntries = 50;

  ClosedStack();
  ClosedStack(const ClosedStack&) = delete;
  ClosedStack& operator=(const ClosedStack&) = delete;
  ~ClosedStack();

  // Rows with reason close, clear, delete or mini; any other reason is ignored.
  void PushRows(std::vector<std::string> archive_ids,
                ArchiveReason reason,
                std::vector<ClosedGroup> groups = {});
  void PushAnchored(std::string tab_id,
                    std::string url,
                    std::optional<std::string> nav_state);
  void PushSpace(std::string space_id);
  // Pops the newest entry.
  std::optional<ClosedEntry> Pop();
  bool empty() const { return entries_.empty(); }
  const std::deque<ClosedEntry>& entries() const { return entries_; }

 private:
  std::deque<ClosedEntry> entries_;
  int seq_ = 0;
};

// The recent tabs of one window, most recent first, across spaces (src/main/archive/mru.ts).
class TabMru {
 public:
  TabMru();
  TabMru(const TabMru&) = delete;
  TabMru& operator=(const TabMru&) = delete;
  ~TabMru();

  // Seeds the list from last_active_at once (never-active tabs are not recent; ties by id).
  void SeedIfEmpty(const std::vector<std::pair<std::string, int64_t>>& tabs);
  void Touch(std::string_view tab_id);
  void Remove(std::string_view tab_id);
  const std::vector<std::string>& list() const { return list_; }

 private:
  bool seeded_ = false;
  std::vector<std::string> list_;
};

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_ARCHIVE_RULES_H_
