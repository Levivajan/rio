// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_STORE_H_
#define CLU_BROWSER_MODEL_CLU_STORE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/strings/cstring_view.h"
#include "clu/browser/model/clu_archive_rules.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_repair.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "sql/database.h"
#include "sql/meta_table.h"

namespace sql {
class Statement;
}  // namespace sql

// One profile's Clu rows in SQLite:
// spaces, tab_nodes, space_tab_state, archived_tabs and the Clu settings. The file is <profile>/Clu/clu.db, so a
// deleted profile takes its rows along and an off-the-record profile has none.
//
// Blocking: CluModelService owns it through a base::SequenceBound on a MayBlock sequence and never calls it on the UI
// thread. Every reader validates rows and repairs or skips junk; a corrupt row never stops startup.
namespace clu {

// The settings key of the favorites whose unread badge is off (a JSON list of row ids), and its cap.
inline constexpr char kUnreadBadgeOffKey[] = "tabs.unreadBadgeOff";
inline constexpr size_t kMaxUnreadBadgeOff = 256;
// The settings key of the profile's containers (CluContainers::ToJson()).
inline constexpr char kContainersKey[] = "containers.state";
// The settings key of what the archive's rows leave out of the way back (RecentState::ToJson()).
inline constexpr char kRecentStateKey[] = "recent.state";

// The schema this Rio reads and writes, and the ladder that gets an older file there (CluStore::MigrateStep()):
//   1  the first schema (CreateSchema()).
//   2  archived_tabs remembers where an anchored tab was (section, parent_id, position, pinned_url, title_override,
//      custom_icon), so reopening it puts it back.
//   3  tab groups and containers: the tab_groups table, tab_nodes.group_id and container_id, and
//      archived_tabs.container_id.
// To change the schema: raise kCluStoreVersion, add one step, and never edit an earlier one or CreateSchema(). A file
// is copied to clu.db.v<its version> before it climbs.
inline constexpr int kCluStoreFirstVersion = 1;
inline constexpr int kCluStoreVersion = 3;
// The oldest schema version whose Rio can still use a file this one wrote (last_compatible_version in the meta table).
// Added tables and nullable columns leave it alone; a change an older Rio would misread raises it to the new version.
inline constexpr int kCluStoreCompatibleVersion = 1;
inline constexpr char kCluStoreDirName[] = "Clu";
inline constexpr char kCluStoreFileName[] = "clu.db";
inline constexpr char kDefaultSpaceName[] = "Home";

struct SpaceRow {
  SpaceRow();
  SpaceRow(const SpaceRow&);
  SpaceRow& operator=(const SpaceRow&);
  ~SpaceRow();

  std::string id;
  std::string name;
  // "letter", "emoji" or "symbol" (one of SPACE_SYMBOLS in icon_value). The columns are free text, so a symbol
  // needs no schema change: rows written before symbols existed read as they were.
  std::string icon_kind = "letter";
  std::string icon_value;
  std::string color = "blue";
  // Privacy per space (beta.spacePrivacy): the space's own idle time before Today tabs archive, in hours; 0 uses the
  // profile's tabs.archiveAfterHours, kArchiveNever keeps the space's tabs. Set only while the switch is on, and never stored in clu.db.
  int archive_after_hours = 0;
};

struct ArchiveRow {
  ArchiveRow();
  ArchiveRow(const ArchiveRow&);
  ArchiveRow& operator=(const ArchiveRow&);
  ArchiveRow(ArchiveRow&&);
  ArchiveRow& operator=(ArchiveRow&&);
  ~ArchiveRow();

  std::string id;
  std::string space_id;
  std::string title;
  std::string url;
  std::optional<std::string> nav_state;
  ArchiveReason reason = ArchiveReason::kClose;
  std::optional<std::string> group_id;
  int64_t archived_at = 0;
  // Where an anchored tab was, so it goes back there; Today for every other row.
  Section section = Section::kToday;
  std::string parent_id;
  int position = 0;
  std::optional<std::string> pinned_url;
  std::optional<std::string> title_override;
  std::optional<std::string> custom_icon;
  // The container the tab was in (TabNode::container_id), or empty.
  std::string container_id;
};

// What a closing tab leaves for its archive row (TabSnapshot in src/shared/archive.ts).
struct ArchiveSnapshot {
  ArchiveSnapshot();
  ArchiveSnapshot(const ArchiveSnapshot&);
  ArchiveSnapshot& operator=(const ArchiveSnapshot&);
  ArchiveSnapshot(ArchiveSnapshot&&);
  ArchiveSnapshot& operator=(ArchiveSnapshot&&);
  ~ArchiveSnapshot();

  // The archive row id, made by the caller so the closed stack can name the row before the write lands.
  std::string archive_id;
  std::string space_id;
  std::string title;
  std::string url;
  std::optional<std::string> nav_state;
  std::optional<std::string> split_id;
  // Where an anchored tab was (ArchiveRow).
  Section section = Section::kToday;
  std::string parent_id;
  int position = 0;
  std::optional<std::string> pinned_url;
  std::optional<std::string> title_override;
  std::optional<std::string> custom_icon;
  std::string container_id;
};

struct StoreLoad {
  StoreLoad();
  StoreLoad(const StoreLoad&) = delete;
  StoreLoad& operator=(const StoreLoad&) = delete;
  StoreLoad(StoreLoad&&);
  StoreLoad& operator=(StoreLoad&&);
  ~StoreLoad();

  // False when the file could not be opened and the rows live in memory for this run (dataHealth.persistent).
  bool persistent = true;
  // The profile's Clu id (ProfileState.id), made on first open.
  std::string profile_id;
  // In sidebar order; never empty. A space that only tab rows name (the spaces table could not be read, or lost it)
  // comes last, without a name. With no space at all it is a new "Home", which reaches the file with ReplaceSpaces().
  std::vector<SpaceRow> spaces;
  // Repaired rows, anchored tabs already back at their pinned URL.
  RepairResult tree;
  std::map<std::string, SpaceTabState> space_states;
  // tabs.archiveAfterHours as stored, if it is a number.
  std::optional<double> archive_after_hours;
  // tabs.unreadBadgeOff: the favorites whose Show Unread Badge is off. Strings only, at most
  // kMaxUnreadBadgeOff of them; ids of rows that are gone are dropped by the next write.
  std::vector<std::string> unread_badge_off;
  // "backup" or "fresh" when clu.db was unreadable this launch and moved aside. "newer" when a newer Rio made the
  // file, "unsaved" when it could not be brought to this Rio's schema: both leave the file as it is, show its rows
  // when they can be read, and save nothing (`persistent` is false).
  std::optional<std::string> recovered;
  // Repaired tab_splits rows (RepairSplits); the tree's split ids already match
  // them.
  std::vector<SplitRow> splits;
  // Readable tab_groups rows of these spaces. CluTabTree::Load() mends what their rows disagree with.
  std::vector<TabGroup> groups;
  // containers.state as stored (JSON text, clu/browser/containers reads it), or empty.
  std::string containers_json;
  // recent.state as stored, or empty.
  std::string recent_json;
};

struct StoreWrite {
  StoreWrite();
  StoreWrite(const StoreWrite&) = delete;
  StoreWrite& operator=(const StoreWrite&) = delete;
  StoreWrite(StoreWrite&&);
  StoreWrite& operator=(StoreWrite&&);
  ~StoreWrite();

  // Tabs leaving for the archive in this write: their archive rows land in the same transaction as the tab_nodes
  // deletes, so a failed write loses neither.
  struct ArchiveBatch {
    ArchiveBatch();
    ArchiveBatch(std::vector<ArchiveSnapshot> snapshots,
                 ArchiveReason reason,
                 int64_t now);
    ArchiveBatch(const ArchiveBatch&);
    ArchiveBatch& operator=(const ArchiveBatch&);
    ArchiveBatch(ArchiveBatch&&);
    ArchiveBatch& operator=(ArchiveBatch&&);
    ~ArchiveBatch();

    std::vector<ArchiveSnapshot> snapshots;
    ArchiveReason reason = ArchiveReason::kClose;
    int64_t now = 0;
  };

  bool empty() const {
    return !replace_tabs && upserts.empty() && deletes.empty() &&
           spaces.empty() && archive.empty() && archive_deletes.empty() &&
           split_upserts.empty() && split_deletes.empty() &&
           group_upserts.empty() && group_deletes.empty();
  }

  // This write holds every tab, space state and split there is: what the file has goes first. For a file that came back
  // from a backup while Rio runs (StoreWriteResult::kReopened).
  bool replace_tabs = false;
  std::vector<TabNode> upserts;
  std::vector<std::string> deletes;
  std::vector<std::pair<std::string, SpaceTabState>> spaces;
  std::vector<ArchiveBatch> archive;
  // Archive rows that are tabs again: they go in the transaction that writes the tab, before `archive` lands, so a
  // restore that never reaches the disk leaves its archive row.
  std::vector<std::string> archive_deletes;
  // tab_splits rows.
  std::vector<SplitRow> split_upserts;
  std::vector<std::string> split_deletes;
  // tab_groups rows.
  std::vector<TabGroup> group_upserts;
  std::vector<std::string> group_deletes;
};

enum class StoreWriteResult {
  kWritten,
  // Rolled back: the caller keeps the changes for the next write.
  kFailed,
  // The file had gone bad and was opened again, itself or its newest backup or a new one. Nothing of the write is in
  // it: the caller writes everything it has (StoreWrite::replace_tabs).
  kReopened,
  // The same, and no file could be opened: the rows live in memory from here on.
  kReopenedInMemory,
};

struct ArchivePage {
  ArchivePage();
  ArchivePage(const ArchivePage&) = delete;
  ArchivePage& operator=(const ArchivePage&) = delete;
  ArchivePage(ArchivePage&&);
  ArchivePage& operator=(ArchivePage&&);
  ~ArchivePage();

  std::vector<ArchiveRow> rows;
  std::optional<std::string> next_cursor;
};

class CluStore {
 public:
  // An empty `path` keeps everything in memory (tests, and the fallback when the file cannot be opened).
  explicit CluStore(base::FilePath path);
  CluStore(const CluStore&) = delete;
  CluStore& operator=(const CluStore&) = delete;
  ~CluStore();

  // Opens or creates the file, migrates, reads and repairs every row in one transaction, resets anchored tabs to
  // their pinned URL, and makes the default space ("Home") when there is none. A file that fails SQLite's quick
  // check is moved aside as clu.db.corrupt-<now> and the newest readable backup comes back, else a fresh file
  // (StoreLoad::recovered); a file that passed is backed up (BackUpIfDue()).
  StoreLoad Load(int64_t now);
  // Copies the file to clu.db.bak when that is a day old, keeping the two before it as .bak.2 and .bak.3. Never from a
  // damaged file or one that is not saved to, and never an empty one over a backup with rows. True when it copied.
  bool BackUpIfDue(int64_t now);
  // Rio quits: the file as it is now goes to clu.db.bak.quit, beside the daily copies and under the same rules, unless
  // it did not change since. A file damaged between two launches then loses nothing of the day.
  bool BackUpAtQuit();

  // Writes the rows one structural change touched, and the archive rows of tabs that left, in one transaction. False
  // when nothing was written (the caller keeps the changes for the next write).
  bool Write(StoreWrite write);
  // Write(), and a file SQLite found damaged since the launch is opened again as Load() opens one: moved aside, and the
  // newest readable backup in its place.
  StoreWriteResult WriteOrReopen(StoreWrite write, int64_t now);

  // One row per snapshot whose URL the tab policy allows, in one transaction; snapshots of one split (two or more
  // members) share its id as their group, so they restore as that split. Returns the ids written.
  std::vector<std::string> AddArchive(std::vector<ArchiveSnapshot> snapshots,
                                      ArchiveReason reason,
                                      int64_t now);
  // Newest first; `query` matches title and URL literally; `cursor` is the previous page's next_cursor.
  ArchivePage ListArchive(const std::string& query,
                          const std::string& cursor,
                          int limit);
  // Readable rows with these ids, in the order given; junk rows are skipped and logged once.
  std::vector<ArchiveRow> GetArchive(const std::vector<std::string>& ids);
  int RemoveArchive(const std::vector<std::string>& ids);
  // Clear browsing data with "Archived tabs": rows archived in [begin, end), epoch ms.
  int RemoveArchiveBetween(int64_t begin, int64_t end);
  // The import map: the Clu id each source key of `source` was imported as, for the keys that have one.
  std::map<std::string, std::string> GetImportMap(
      const std::string& source,
      const std::vector<std::string>& keys);
  // Records {source key, Clu id} rows in one transaction.
  bool PutImportMap(const std::string& source,
                    std::vector<std::pair<std::string, std::string>> rows);
  // Rows at least 90 days old and the oldest beyond 5000.
  int Prune(int64_t now);
  // What Cmd+Shift+T brings back with the closed stack empty: the newest readable row with reason close, clear,
  // delete or mini whose URL the policy allows, widened to its Clear or delete batch (the rows that left at the same
  // time, the Today rows of a mixed close included) or its split group, in insertion order. Never an auto row, and
  // never one of `skip`: rows another restore has already brought back while their delete is on its way here.
  std::vector<ArchiveRow> NewestReopenable(
      const std::set<std::string>& skip = {});

  // The profile's spaces as CluSpacesService holds them, in switcher order, replacing the stored ones in one
  // transaction. The rows are a mirror: Local State is the source, and the mirror lets the profile's spaces come back
  // when Local State is lost (CluSpaceList::AdoptProfile()). Load() also keeps only space states of these spaces.
  bool ReplaceSpaces(std::vector<SpaceRow> spaces, int64_t now);

  // A Clu setting of this profile (`value_json` is JSON text).
  bool SetSetting(const std::string& key,
                  const std::string& value_json,
                  int64_t now);

  // A round trip through the store's sequence (tests wait for earlier writes with it).
  void Noop() {}

  // For tests: Write() fails as a full disk would, after its transaction began.
  void SetFailWritesForTesting(bool fail) { fail_writes_for_testing_ = fail; }

  // For tests: the next call finds the file damaged, as after a catastrophic SQLite error.
  void PoisonForTesting() { db_.Poison(); }

  // For tests: a migration step fails before it commits.
  void SetFailMigrationForTesting(bool fail) {
    fail_migration_for_testing_ = fail;
  }

  // For tests: the database, to seed junk rows.
  sql::Database& database_for_testing() { return db_; }

 private:
  bool Open(int64_t now);
  // A catastrophic error closed the file under a store that was saving to it.
  bool WentBad() const { return open_ && persistent_ && !db_.is_open(); }
  // WentBad(), or the quick check fails after an error that may have been damage (`suspect_`).
  bool IsDamaged();
  StoreWriteResult Reopen(int64_t now);
  // Opens the file and runs SQLite's quick check; false (and closed) when either fails.
  bool OpenFile();
  bool QuickCheck();
  // Closes what is open; the rows live in memory, in this Rio's schema.
  bool OpenMemory();
  // Reads the file's version and brings it to kCluStoreVersion, or leaves it untouched (`read_only_`, `recovered_`).
  // False when its tables cannot be read by this Rio at all.
  bool SettleVersion(int64_t now);
  void KeepAsItIs(const char* why);
  // The step from `to` - 1 to `to`, inside the caller's transaction.
  bool MigrateStep(int to);
  bool AddColumn(base::cstring_view table,
                 base::cstring_view name,
                 base::cstring_view type);
  bool CopyBeforeMigration(int version, int64_t now);
  // The daily copies clu.db.bak, .bak.2 and .bak.3, newest first.
  std::vector<base::FilePath> BackupPaths() const;
  base::FilePath QuitBackupPath() const;
  // Every backup there is, the last one made first.
  std::vector<base::FilePath> NewestBackups() const;
  // Whether the open file is worth the place of `backup`: whole, and not empty where `backup` has rows.
  bool WorthBackingUp(const base::FilePath& backup);
  // Whether a tab, a folder or an archived tab is in `db`.
  static bool HasRows(sql::Database& db);
  // The first schema, frozen: later changes are migration steps.
  bool CreateSchema();
  // The file can be written: open, and not one that is kept as it is.
  bool writable() const { return open_ && !read_only_; }
  void OnDatabaseError(int error, sql::Statement* statement);
  // AddArchive() inside the caller's transaction. False when a row could not be written.
  bool InsertArchive(std::vector<ArchiveSnapshot> snapshots,
                     ArchiveReason reason,
                     int64_t now,
                     std::vector<std::string>* written);
  std::optional<ArchiveRow> ReadArchiveRow(sql::Statement& statement);
  // The spaces table in order. Null when a read failed: what came before the failure is not the whole table.
  std::optional<std::vector<SpaceRow>> ReadSpaces();

  const base::FilePath path_;
  sql::Database db_;
  // Archive rows already logged as junk, so each is logged once.
  std::set<std::string> logged_junk_;
  sql::MetaTable meta_;
  bool open_ = false;
  bool persistent_ = false;
  // The file stays as it is ("newer" and "unsaved"): SQLite refuses every write, and the calls below skip theirs.
  bool read_only_ = false;
  // Its tables are the ones this Rio knows. False only for a file that could not be migrated.
  bool schema_current_ = false;
  std::optional<std::string> recovered_;
  // SQLite answered SQLITE_ERROR since the last check (OnDatabaseError()).
  bool suspect_ = false;
  bool fail_writes_for_testing_ = false;
  bool fail_migration_for_testing_ = false;
};

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_STORE_H_
