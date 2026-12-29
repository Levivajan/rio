// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_store.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <utility>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/cstring_view.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "clu/browser/model/clu_nav_state.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/ui/webui/bridge/validation.h"
#include "sql/error_delegate_util.h"
#include "sql/sqlite_result_code_values.h"
#include "sql/statement.h"
#include "sql/transaction.h"

namespace clu {

namespace {

constexpr char kProfileIdKey[] = "clu.profile_id";
constexpr char kArchiveAfterKey[] = "tabs.archiveAfterHours";
constexpr int kArchivePageMax = 100;
constexpr int kReopenScan = 50;
constexpr size_t kMaxArchiveTitle = 1024;

std::optional<std::string> Text(sql::Statement& s, int column) {
  if (s.GetColumnType(column) != sql::ColumnType::kText) {
    return std::nullopt;
  }
  return s.ColumnString(column);
}

std::optional<double> Number(sql::Statement& s, int column) {
  switch (s.GetColumnType(column)) {
    case sql::ColumnType::kInteger:
      return static_cast<double>(s.ColumnInt64(column));
    case sql::ColumnType::kFloat:
      return s.ColumnDouble(column);
    default:
      return std::nullopt;
  }
}

void BindOptional(sql::Statement& s,
                  int index,
                  const std::optional<std::string>& value) {
  if (value) {
    s.BindString(index, *value);
  } else {
    s.BindNull(index);
  }
}

void BindOrNull(sql::Statement& s, int index, const std::string& value) {
  if (value.empty()) {
    s.BindNull(index);
  } else {
    s.BindString(index, value);
  }
}

bool InsertNode(sql::Database& db, const TabNode& n) {
  sql::Statement s(db.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT OR REPLACE INTO tab_nodes (id, space_id, section, kind, "
      "parent_id, position, url, pinned_url, title, title_override, muted, "
      "collapsed, split_id, nav_state, last_active_at, created_at, "
      "custom_icon, group_id, container_id) VALUES (?, ?, ?, ?, ?, ?, ?, ?, "
      "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
  s.BindString(0, n.id);
  BindOrNull(s, 1, n.space_id);
  s.BindString(2, SectionName(n.section));
  s.BindString(3, KindName(n.kind));
  BindOrNull(s, 4, n.parent_id);
  s.BindInt(5, n.position);
  s.BindString(6, n.url);
  BindOptional(s, 7, n.pinned_url);
  s.BindString(8, n.title);
  BindOptional(s, 9, n.title_override);
  s.BindInt(10, n.muted ? 1 : 0);
  s.BindInt(11, n.collapsed ? 1 : 0);
  BindOptional(s, 12, n.split_id);
  BindOptional(s, 13, n.nav_state);
  s.BindInt64(14, n.last_active_at);
  s.BindInt64(15, n.created_at);
  BindOptional(s, 16, n.custom_icon);
  BindOrNull(s, 17, n.group_id);
  BindOrNull(s, 18, n.container_id);
  return s.Run();
}

bool InsertGroup(sql::Database& db, const TabGroup& group) {
  sql::Statement s(db.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT OR REPLACE INTO tab_groups (id, space_id, name, color, "
      "collapsed) VALUES (?, ?, ?, ?, ?)"));
  s.BindString(0, group.id);
  s.BindString(1, group.space_id);
  s.BindString(2, group.name);
  s.BindString(3, group.color);
  s.BindInt(4, group.collapsed ? 1 : 0);
  return s.Run();
}

bool InsertSplit(sql::Database& db, const SplitRow& split) {
  sql::Statement s(db.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT OR REPLACE INTO tab_splits (id, space_id, layout, "
      "focused_tab_id, created_at, updated_at) VALUES (?, ?, ?, ?, ?, ?)"));
  s.BindString(0, split.id);
  s.BindString(1, split.space_id);
  s.BindString(2, SplitLayoutJson(split));
  s.BindString(3, split.focused_tab_id);
  s.BindInt64(4, split.created_at);
  s.BindInt64(5, split.updated_at);
  return s.Run();
}

bool DeleteSplit(sql::Database& db, const std::string& id) {
  sql::Statement s(db.GetCachedStatement(
      SQL_FROM_HERE, "DELETE FROM tab_splits WHERE id = ?"));
  s.BindString(0, id);
  return s.Run();
}

// Near sidebar order for the split repair: pinned rows before Today, then by
// list and position. Folder children sort after root rows, so the pane order of
// a split rebuilt from tabs in folders is best-effort.
std::vector<SplitMember> SplitMembers(const std::vector<TabNode>& nodes) {
  std::vector<const TabNode*> tabs;
  for (const TabNode& node : nodes) {
    if (node.is_tab()) {
      tabs.push_back(&node);
    }
  }
  std::stable_sort(
      tabs.begin(), tabs.end(), [](const TabNode* a, const TabNode* b) {
        return std::tie(a->space_id, a->section, a->parent_id, a->position) <
               std::tie(b->space_id, b->section, b->parent_id, b->position);
      });
  std::vector<SplitMember> members;
  for (const TabNode* node : tabs) {
    members.push_back({.id = node->id,
                       .space_id = node->space_id,
                       .favorite = node->section == Section::kFavorite,
                       .split_id = node->split_id});
  }
  return members;
}

bool WriteSpaceState(sql::Database& db,
                     const std::string& space_id,
                     const SpaceTabState& state) {
  sql::Statement s(db.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT OR REPLACE INTO space_tab_state (space_id, active_tab_id, "
      "pinned_collapsed) VALUES (?, ?, ?)"));
  s.BindString(0, space_id);
  BindOrNull(s, 1, state.active_tab_id);
  s.BindInt(2, state.pinned_collapsed ? 1 : 0);
  return s.Run();
}

SpaceRow NewHome() {
  SpaceRow home;
  home.id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  home.name = kDefaultSpaceName;
  return home;
}

// "archivedAt:id", the newest-first paging key.
std::optional<std::pair<int64_t, std::string>> ParseCursor(
    const std::string& cursor) {
  const size_t colon = cursor.find(':');
  if (colon == std::string::npos || colon == 0 || colon > 17 ||
      cursor.size() - colon - 1 == 0 || cursor.size() - colon - 1 > 64) {
    return std::nullopt;
  }
  int64_t at = 0;
  if (!base::StringToInt64(std::string_view(cursor).substr(0, colon), &at)) {
    return std::nullopt;
  }
  return std::make_pair(at, cursor.substr(colon + 1));
}

}  // namespace

SpaceRow::SpaceRow() = default;
SpaceRow::SpaceRow(const SpaceRow&) = default;
SpaceRow& SpaceRow::operator=(const SpaceRow&) = default;
SpaceRow::~SpaceRow() = default;

ArchiveRow::ArchiveRow() = default;
ArchiveRow::ArchiveRow(const ArchiveRow&) = default;
ArchiveRow& ArchiveRow::operator=(const ArchiveRow&) = default;
ArchiveRow::ArchiveRow(ArchiveRow&&) = default;
ArchiveRow& ArchiveRow::operator=(ArchiveRow&&) = default;
ArchiveRow::~ArchiveRow() = default;

ArchiveSnapshot::ArchiveSnapshot() = default;
ArchiveSnapshot::ArchiveSnapshot(const ArchiveSnapshot&) = default;
ArchiveSnapshot& ArchiveSnapshot::operator=(const ArchiveSnapshot&) = default;
ArchiveSnapshot::ArchiveSnapshot(ArchiveSnapshot&&) = default;
ArchiveSnapshot& ArchiveSnapshot::operator=(ArchiveSnapshot&&) = default;
ArchiveSnapshot::~ArchiveSnapshot() = default;

StoreLoad::StoreLoad() = default;
StoreLoad::StoreLoad(StoreLoad&&) = default;
StoreLoad& StoreLoad::operator=(StoreLoad&&) = default;
StoreLoad::~StoreLoad() = default;

StoreWrite::StoreWrite() = default;
StoreWrite::StoreWrite(StoreWrite&&) = default;
StoreWrite& StoreWrite::operator=(StoreWrite&&) = default;
StoreWrite::~StoreWrite() = default;

StoreWrite::ArchiveBatch::ArchiveBatch() = default;
StoreWrite::ArchiveBatch::ArchiveBatch(std::vector<ArchiveSnapshot> snapshots,
                                       ArchiveReason reason,
                                       int64_t now)
    : snapshots(std::move(snapshots)), reason(reason), now(now) {}
StoreWrite::ArchiveBatch::ArchiveBatch(const ArchiveBatch&) = default;
StoreWrite::ArchiveBatch& StoreWrite::ArchiveBatch::operator=(
    const ArchiveBatch&) = default;
StoreWrite::ArchiveBatch::ArchiveBatch(ArchiveBatch&&) = default;
StoreWrite::ArchiveBatch& StoreWrite::ArchiveBatch::operator=(ArchiveBatch&&) =
    default;
StoreWrite::ArchiveBatch::~ArchiveBatch() = default;

ArchivePage::ArchivePage() = default;
ArchivePage::ArchivePage(ArchivePage&&) = default;
ArchivePage& ArchivePage::operator=(ArchivePage&&) = default;
ArchivePage::~ArchivePage() = default;

CluStore::CluStore(base::FilePath path)
    : path_(std::move(path)), db_(sql::Database::Tag("CluModel")) {
  // Errors are logged, never fatal: a corrupt file moves aside for the backup or a fresh file, a file that still cannot
  // be opened falls back to memory, and a failed write is kept by the model for the next one.
  db_.set_error_callback(base::BindRepeating(&CluStore::OnDatabaseError,
                                             base::Unretained(this)));
}

CluStore::~CluStore() = default;

void CluStore::OnDatabaseError(int error, sql::Statement* statement) {
  LOG(ERROR) << "clu: sqlite error " << error;
  // SQLITE_ERROR is a damaged schema or a statement this file cannot run (a table that is older, a feature Chromium's
  // SQLite leaves out). The next write asks the quick check which: one statement must not cost every other write its
  // handle.
  if (open_ && (error & 0xff) == static_cast<int>(sql::SqliteResultCode::kError)) {
    suspect_ = true;
    return;
  }
  // Corruption only gets worse: the poisoned handle fails every call quietly until the next write opens the file again
  // (WriteOrReopen()), and the quick check there moves it aside and brings the backup back (Open()). Inside Open() the check itself handles it.
  if (open_ && sql::IsErrorCatastrophic(error) && db_.is_open()) {
    db_.Poison();
  }
}

bool CluStore::OpenFile() {
  // A failed Open() can leave the handle open (a file that is not SQLite), and the next Open() would refuse it.
  if (!db_.Open(path_)) {
    db_.Close();
    return false;
  }
  if (QuickCheck()) {
    return true;
  }
  db_.Close();
  return false;
}

bool CluStore::QuickCheck() {
  // A file that is not SQLite, or one SQLite finds damaged, fails here. A damaged schema can fail the
  // prepare, and stepping an invalid statement is fatal in debug builds.
  sql::Statement check(db_.GetUniqueStatement("PRAGMA quick_check"));
  return check.is_valid() && check.Step() && check.ColumnString(0) == "ok";
}

bool CluStore::OpenMemory() {
  // A failed Open() can leave the handle open (or poisoned); OpenInMemory() refuses an open Database.
  meta_.Reset();
  db_.Close();
  persistent_ = false;
  read_only_ = false;
  return db_.OpenInMemory() && SettleVersion(0);
}

bool CluStore::Open(int64_t now) {
  if (open_) {
    return true;
  }
  if (!path_.empty() && base::CreateDirectory(path_.DirName())) {
    // No file but a backup: a recovery that a crash cut short, or a file someone took away.
    const bool taken =
        !base::PathExists(path_) && !NewestBackups().empty();
    if (!taken && OpenFile()) {
      persistent_ = true;
    } else if (base::DirectoryExists(path_)) {
      // Not a damaged database but something else in its place: leave it, and the rows stay in memory.
    } else {
      // The damaged file and its journals move aside as clu.db.corrupt-<time>, then the newest backup that passes the
      // check comes back, else Clu starts fresh. dataHealth.recovered says which, and a toast says it once.
      const std::string stamp = base::NumberToString(now);
      const std::string suffix = base::StrCat({".corrupt-", stamp});
      for (const char* ext : {"", "-journal", "-wal", "-shm"}) {
        const base::FilePath from(path_.value() + ext);
        if (base::PathExists(from)) {
          base::Move(from, base::FilePath(path_.value() + suffix + ext));
        }
      }
      for (const base::FilePath& backup : NewestBackups()) {
        if (base::CopyFile(backup, path_) && OpenFile()) {
          recovered_ = "backup";
          persistent_ = true;
          break;
        }
        base::DeleteFile(path_);
      }
      if (!persistent_) {
        // A backup that would not come back now (a full disk) may still be good, so the fresh file's own backups never
        // take its place.
        for (const base::FilePath& backup : NewestBackups()) {
          base::Move(backup, base::FilePath(
                                 base::StrCat({backup.value(), "-", stamp})));
        }
        if (OpenFile()) {
          recovered_ = "fresh";
          persistent_ = true;
        }
      }
      LOG(WARNING) << "clu: " << path_ << " was unreadable; "
                   << (recovered_ ? *recovered_ : std::string("memory"));
    }
    if (!persistent_) {
      LOG(ERROR) << "clu: cannot open " << path_ << "; rows stay in memory";
    }
  }
  if (!(persistent_ && SettleVersion(now)) && !OpenMemory()) {
    return false;
  }
  open_ = true;
  return true;
}

bool CluStore::SettleVersion(int64_t now) {
  // A file with tables and no meta table is a first version whose making was cut short.
  const bool fresh = !sql::MetaTable::DoesTableExist(&db_) &&
                     !db_.DoesTableExist("tab_nodes");
  if (!meta_.Init(&db_, kCluStoreFirstVersion, kCluStoreFirstVersion)) {
    return false;
  }
  const int version =
      std::max(meta_.GetVersionNumber(), kCluStoreFirstVersion);
  if (version > kCluStoreVersion) {
    // A newer Rio made this file. It is never erased and never written: this Rio shows its rows while the newer one
    // says it can read them, and otherwise starts from memory with the file left where it is.
    const int needs = meta_.GetCompatibleVersionNumber();
    LOG(WARNING) << "clu: " << path_ << " is version " << version
                 << " from a newer Rio (needs " << needs << ", this one is "
                 << kCluStoreVersion << "); it is left as it is";
    KeepAsItIs("newer");
    schema_current_ = true;
    return needs <= kCluStoreVersion;
  }
  if (version == kCluStoreVersion) {
    schema_current_ = true;
    return CreateSchema();
  }
  if (persistent_ && !fresh && !CopyBeforeMigration(version, now)) {
    KeepAsItIs("unsaved");
    return true;
  }
  for (int to = version + 1; to <= kCluStoreVersion; ++to) {
    bool ok = false;
    {
      // Out of scope without its Commit(), the step rolls back whole.
      sql::Transaction transaction(&db_);
      ok = transaction.Begin() &&
           (to > kCluStoreFirstVersion + 1 || CreateSchema()) &&
           MigrateStep(to) && !fail_migration_for_testing_ &&
           meta_.SetVersionNumber(to) &&
           meta_.SetCompatibleVersionNumber(kCluStoreCompatibleVersion) &&
           transaction.Commit();
    }
    if (!ok) {
      LOG(ERROR) << "clu: " << path_ << " could not go from version " << to - 1
                 << " to " << to << "; it is left as it was";
      if (!persistent_) {
        return false;
      }
      KeepAsItIs("unsaved");
      return true;
    }
  }
  schema_current_ = true;
  return true;
}

void CluStore::KeepAsItIs(const char* why) {
  recovered_ = why;
  persistent_ = false;
  read_only_ = true;
  schema_current_ = false;
  // SQLite itself refuses a write from here on, one the checks in this class missed too.
  if (!db_.Execute("PRAGMA query_only=1")) {
    LOG(ERROR) << "clu: query_only not set";
  }
}

bool CluStore::CopyBeforeMigration(int version, int64_t now) {
  // No transaction is open on this sequence, so the copy is a consistent file. One an earlier migration left stays.
  base::FilePath copy(base::StrCat(
      {path_.value(), ".v", base::NumberToString(version)}));
  if (base::PathExists(copy)) {
    copy = base::FilePath(
        base::StrCat({copy.value(), "-", base::NumberToString(now)}));
  }
  const base::FilePath tmp(copy.value() + ".tmp");
  if (base::CopyFile(path_, tmp) && base::Move(tmp, copy)) {
    return true;
  }
  base::DeleteFile(tmp);
  LOG(ERROR) << "clu: no copy of " << path_ << ", so it is not migrated";
  return false;
}

bool CluStore::AddColumn(base::cstring_view table,
                         base::cstring_view name,
                         base::cstring_view type) {
  // One is there already only when the version row was lost.
  return db_.DoesColumnExist(table, name) ||
         db_.Execute(
             base::StrCat({"ALTER TABLE ", table, " ADD COLUMN ", name, " ", type}));
}

bool CluStore::MigrateStep(int to) {
  // Added columns are nullable, so a version 1 Rio still reads and writes the tables.
  switch (to) {
    case 2:
      return AddColumn("archived_tabs", "section", "TEXT") &&
             AddColumn("archived_tabs", "parent_id", "TEXT") &&
             AddColumn("archived_tabs", "position", "INTEGER") &&
             AddColumn("archived_tabs", "pinned_url", "TEXT") &&
             AddColumn("archived_tabs", "title_override", "TEXT") &&
             AddColumn("archived_tabs", "custom_icon", "TEXT");
    case 3:
      // tab_nodes.group_id names a tab_groups row.
      return db_.Execute(
                 "CREATE TABLE IF NOT EXISTS tab_groups (id TEXT PRIMARY KEY, "
                 "space_id TEXT, name TEXT, color TEXT, collapsed INTEGER)") &&
             AddColumn("tab_nodes", "group_id", "TEXT") &&
             AddColumn("tab_nodes", "container_id", "TEXT") &&
             AddColumn("archived_tabs", "container_id", "TEXT");
    default:
      return false;
  }
}

bool CluStore::CreateSchema() {
  // No CHECK constraints: a row with a junk section must still load, so the repair can fix it.
  return db_.Execute(
             "CREATE TABLE IF NOT EXISTS spaces (id TEXT PRIMARY KEY, name "
             "TEXT, icon_kind TEXT, icon_value TEXT, color TEXT, position "
             "INTEGER, created_at INTEGER, updated_at INTEGER)") &&
         db_.Execute(
             "CREATE TABLE IF NOT EXISTS tab_nodes (id TEXT PRIMARY KEY, "
             "space_id TEXT, section TEXT, kind TEXT, parent_id TEXT, position "
             "INTEGER, url TEXT, pinned_url TEXT, title TEXT, title_override "
             "TEXT, muted INTEGER, collapsed INTEGER, split_id TEXT, nav_state "
             "TEXT, last_active_at INTEGER, created_at INTEGER, custom_icon "
             "TEXT)") &&
         db_.Execute(
             "CREATE INDEX IF NOT EXISTS tab_nodes_list ON tab_nodes "
             "(space_id, section, parent_id, position)") &&
         db_.Execute(
             "CREATE INDEX IF NOT EXISTS tab_nodes_idle ON tab_nodes (section, "
             "last_active_at)") &&
         db_.Execute(
             "CREATE TABLE IF NOT EXISTS space_tab_state (space_id TEXT "
             "PRIMARY KEY, active_tab_id TEXT, pinned_collapsed INTEGER)") &&
         db_.Execute(
             "CREATE TABLE IF NOT EXISTS archived_tabs (id TEXT PRIMARY KEY, "
             "space_id TEXT, title TEXT, url TEXT, nav_state TEXT, reason "
             "TEXT, "
             "group_id TEXT, archived_at INTEGER)") &&
         db_.Execute(
             "CREATE INDEX IF NOT EXISTS archived_tabs_recent ON archived_tabs "
             "(archived_at DESC)") &&
         db_.Execute(
             "CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, "
             "value_json TEXT, updated_at INTEGER)") &&
         // What an import made, so a re-import adds nothing.
         db_.Execute(
             "CREATE TABLE IF NOT EXISTS import_map (source TEXT NOT NULL, "
             "source_key TEXT NOT NULL, clu_id TEXT, PRIMARY KEY (source, "
             "source_key))") &&
         // tab_nodes.split_id
         // names the row.
         db_.Execute(
             "CREATE TABLE IF NOT EXISTS tab_splits (id TEXT PRIMARY KEY, "
             "space_id TEXT, layout TEXT, focused_tab_id TEXT, created_at "
             "INTEGER, updated_at INTEGER)");
}

std::optional<std::vector<SpaceRow>> CluStore::ReadSpaces() {
  std::vector<SpaceRow> spaces;
  sql::Statement s(db_.GetUniqueStatement(
      "SELECT id, name, icon_kind, icon_value, color FROM spaces ORDER BY "
      "position, created_at, id"));
  if (!s.is_valid()) {
    return std::nullopt;
  }
  while (s.Step()) {
    const std::optional<std::string> id = Text(s, 0);
    if (!id || !IsUuidV4(*id)) {
      LOG(WARNING) << "clu: space row with a bad id skipped";
      continue;
    }
    SpaceRow row;
    row.id = *id;
    row.name = CleanName(Text(s, 1).value_or(std::string()));
    if (row.name.empty()) {
      row.name = kDefaultSpaceName;
    }
    const std::optional<std::string> kind = Text(s, 2);
    const std::optional<std::string> value = Text(s, 3);
    if (kind == "emoji" && value && IsOneEmoji(*value)) {
      row.icon_kind = "emoji";
      row.icon_value = *value;
    } else if (kind == "symbol" && value && IsSpaceSymbol(*value)) {
      // A symbol this build does not bundle reads as the letter icon.
      row.icon_kind = "symbol";
      row.icon_value = *value;
    }
    row.color = Text(s, 4).value_or("blue");
    spaces.push_back(std::move(row));
  }
  if (!s.Succeeded()) {
    return std::nullopt;
  }
  return spaces;
}

std::vector<base::FilePath> CluStore::BackupPaths() const {
  return {base::FilePath(path_.value() + ".bak"),
          base::FilePath(path_.value() + ".bak.2"),
          base::FilePath(path_.value() + ".bak.3")};
}

base::FilePath CluStore::QuitBackupPath() const {
  return base::FilePath(path_.value() + ".bak.quit");
}

std::vector<base::FilePath> CluStore::NewestBackups() const {
  std::vector<base::FilePath> paths = BackupPaths();
  paths.push_back(QuitBackupPath());
  std::vector<std::pair<base::Time, base::FilePath>> found;
  for (base::FilePath& path : paths) {
    base::File::Info info;
    if (base::GetFileInfo(path, &info)) {
      found.emplace_back(info.last_modified, std::move(path));
    }
  }
  std::ranges::stable_sort(found, std::ranges::greater(),
                           &std::pair<base::Time, base::FilePath>::first);
  std::vector<base::FilePath> backups;
  for (auto& [time, path] : found) {
    backups.push_back(std::move(path));
  }
  return backups;
}

bool CluStore::WorthBackingUp(const base::FilePath& backup) {
  // Rio may have run for weeks since the launch's check.
  if (!QuickCheck()) {
    LOG(ERROR) << "clu: " << path_ << " is damaged; its backups stay";
    return false;
  }
  if (!HasRows(db_) && base::PathExists(backup)) {
    sql::Database last(sql::DatabaseOptions().set_read_only(true),
                       sql::Database::Tag("CluModel"));
    // Whatever stops the read, an empty file is not worth the backup's place.
    last.set_error_callback(base::DoNothing());
    if (!last.Open(backup) || HasRows(last)) {
      return false;
    }
  }
  return true;
}

bool CluStore::BackUpAtQuit() {
  if (!writable() || !persistent_ || path_.empty()) {
    return false;
  }
  const base::FilePath backup = QuitBackupPath();
  base::File::Info file;
  base::File::Info last;
  if (base::GetFileInfo(path_, &file) && base::GetFileInfo(backup, &last) &&
      last.last_modified >= file.last_modified) {
    return false;
  }
  if (!WorthBackingUp(backup)) {
    return false;
  }
  const base::FilePath tmp(backup.value() + ".tmp");
  if (!base::CopyFile(path_, tmp) || !base::Move(tmp, backup)) {
    base::DeleteFile(tmp);
    LOG(WARNING) << "clu: no backup of " << path_ << " at quit";
    return false;
  }
  return true;
}

// static
bool CluStore::HasRows(sql::Database& db) {
  for (base::cstring_view sql :
       {base::cstring_view("SELECT 1 FROM tab_nodes LIMIT 1"),
        base::cstring_view("SELECT 1 FROM archived_tabs LIMIT 1")}) {
    sql::Statement s(db.GetUniqueStatement(sql));
    if (s.is_valid() && s.Step()) {
      return true;
    }
  }
  return false;
}

bool CluStore::BackUpIfDue(int64_t now) {
  if (!writable() || !persistent_ || path_.empty()) {
    return false;
  }
  const std::vector<base::FilePath> backups = BackupPaths();
  base::File::Info info;
  if (base::GetFileInfo(backups[0], &info) &&
      now - info.last_modified.InMillisecondsSinceUnixEpoch() <
          base::Days(1).InMilliseconds()) {
    return false;
  }
  if (!WorthBackingUp(backups[0])) {
    return false;
  }
  // No transaction is open on this sequence and the journal is not a WAL, so the copy is a consistent file.
  const base::FilePath tmp(backups[0].value() + ".tmp");
  if (!base::CopyFile(path_, tmp)) {
    base::DeleteFile(tmp);
    LOG(WARNING) << "clu: no backup of " << path_ << " this time";
    return false;
  }
  for (size_t i = backups.size() - 1; i > 0; --i) {
    if (base::PathExists(backups[i - 1])) {
      base::Move(backups[i - 1], backups[i]);
    }
  }
  if (!base::Move(tmp, backups[0])) {
    base::DeleteFile(tmp);
    LOG(WARNING) << "clu: no backup of " << path_ << " this time";
    return false;
  }
  return true;
}

StoreLoad CluStore::Load(int64_t now) {
  StoreLoad load;
  if (!Open(now)) {
    load.persistent = false;
    load.recovered = recovered_;
    load.spaces.push_back(NewHome());
    load.profile_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
    return load;
  }
  load.persistent = persistent_;

  std::string profile_id;
  if (!meta_.GetValue(kProfileIdKey, &profile_id) || !IsUuidV4(profile_id)) {
    profile_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
    if (writable() && !meta_.SetValue(kProfileIdKey, profile_id)) {
      LOG(ERROR) << "clu: cannot store the profile id";
    }
  }
  load.profile_id = profile_id;
  std::vector<RawTabRow> raw;
  bool read_ok = true;
  {
    // A file that is kept as it is may be older than groups and containers.
    sql::Statement s(db_.GetUniqueStatement(
        schema_current_
            ? base::cstring_view(
                  "SELECT rowid, id, space_id, section, kind, parent_id, "
                  "position, url, pinned_url, title, title_override, muted, "
                  "collapsed, split_id, nav_state, last_active_at, created_at, "
                  "custom_icon, group_id, container_id FROM tab_nodes")
            : base::cstring_view(
                  "SELECT rowid, id, space_id, section, kind, parent_id, "
                  "position, url, pinned_url, title, title_override, muted, "
                  "collapsed, split_id, nav_state, last_active_at, created_at, "
                  "custom_icon, NULL, NULL FROM tab_nodes")));
    while (s.Step()) {
      RawTabRow row;
      row.rowid = s.ColumnInt64(0);
      row.id = Text(s, 1);
      row.space_id = Text(s, 2);
      row.section = Text(s, 3);
      row.kind = Text(s, 4);
      row.parent_id = Text(s, 5);
      row.position = Number(s, 6);
      row.url = Text(s, 7);
      row.pinned_url = Text(s, 8);
      row.title = Text(s, 9);
      row.title_override = Text(s, 10);
      row.muted = Number(s, 11);
      row.collapsed = Number(s, 12);
      row.split_id = Text(s, 13);
      row.nav_state = Text(s, 14);
      row.last_active_at = Number(s, 15);
      row.created_at = Number(s, 16);
      row.custom_icon = Text(s, 17);
      row.group_id = Text(s, 18);
      row.container_id = Text(s, 19);
      raw.push_back(std::move(row));
    }
    // A read that stopped partway is not the end of the table: the repair below must not rewrite tab_nodes from it.
    read_ok = s.Succeeded();
  }
  if (std::optional<std::vector<SpaceRow>> spaces = ReadSpaces()) {
    load.spaces = std::move(*spaces);
  } else {
    LOG(ERROR) << "clu: spaces read failed";
    read_ok = false;
  }
  std::vector<std::string> space_ids;
  for (const SpaceRow& space : load.spaces) {
    space_ids.push_back(space.id);
  }
  // The table is a mirror and tab rows are the user's: a space only they name is still a space. Moving its rows to the
  // first one would flatten its folders, and CluSpacesService may well know it.
  for (const RawTabRow& row : raw) {
    if (space_ids.size() >= kMaxSpaces) {
      break;
    }
    const std::optional<Section> section =
        row.section ? SectionFromName(*row.section) : std::nullopt;
    if (row.space_id && IsUuidV4(*row.space_id) && row.id &&
        IsUuidV4(*row.id) && section && *section != Section::kFavorite &&
        std::ranges::find(space_ids, *row.space_id) == space_ids.end()) {
      SpaceRow space;
      space.id = *row.space_id;
      space_ids.push_back(space.id);
      load.spaces.push_back(std::move(space));
    }
  }
  if (load.spaces.empty()) {
    load.spaces.push_back(NewHome());
    space_ids.push_back(load.spaces[0].id);
  }
  load.tree = RepairRows(raw, space_ids, now);
  for (const auto& [kind, count] : load.tree.kinds) {
    LOG(WARNING) << "clu: tab_nodes repair " << kind << " count " << count;
  }

  // After a restart an anchored tab is back at its pinned URL, without history.
  bool reset = false;
  for (TabNode& node : load.tree.nodes) {
    if (node.is_tab() && node.pinned_url && node.url != *node.pinned_url) {
      node.url = *node.pinned_url;
      reset = true;
    }
  }

  {
    sql::Statement s(db_.GetUniqueStatement(
        "SELECT space_id, active_tab_id, pinned_collapsed FROM "
        "space_tab_state"));
    std::set<std::string> tab_ids;
    for (const TabNode& node : load.tree.nodes) {
      if (node.is_tab()) {
        tab_ids.insert(node.id);
      }
    }
    while (s.Step()) {
      const std::optional<std::string> space_id = Text(s, 0);
      if (!space_id ||
          std::ranges::find(space_ids, *space_id) == space_ids.end()) {
        continue;
      }
      SpaceTabState state;
      const std::optional<std::string> active = Text(s, 1);
      if (active && tab_ids.contains(*active)) {
        state.active_tab_id = *active;
      }
      state.pinned_collapsed = Number(s, 2) == 1;
      load.space_states.emplace(*space_id, std::move(state));
    }
    read_ok = read_ok && s.Succeeded();
  }

  {
    sql::Statement s(db_.GetUniqueStatement(
        "SELECT value_json FROM settings WHERE key = ?"));
    s.BindString(0, kArchiveAfterKey);
    if (s.Step()) {
      if (const std::optional<std::string> json = Text(s, 0)) {
        const std::optional<base::Value> value =
            base::JSONReader::Read(*json, base::JSON_PARSE_RFC);
        if (value && (value->is_int() || value->is_double())) {
          load.archive_after_hours = value->GetDouble();
        }
      }
    }
  }
  {
    sql::Statement s(db_.GetUniqueStatement(
        "SELECT value_json FROM settings WHERE key = ?"));
    s.BindString(0, kUnreadBadgeOffKey);
    if (s.Step()) {
      if (const std::optional<std::string> json = Text(s, 0)) {
        const std::optional<base::Value> value =
            base::JSONReader::Read(*json, base::JSON_PARSE_RFC);
        if (value && value->is_list()) {
          for (const base::Value& id : value->GetList()) {
            if (load.unread_badge_off.size() >= kMaxUnreadBadgeOff) {
              break;
            }
            if (id.is_string() && !id.GetString().empty() &&
                id.GetString().size() <= 64) {
              load.unread_badge_off.push_back(id.GetString());
            }
          }
        }
      }
    }
  }

  for (const auto& [key, json] :
       {std::make_pair(kContainersKey, &load.containers_json),
        std::make_pair(kRecentStateKey, &load.recent_json)}) {
    sql::Statement s(db_.GetUniqueStatement(
        "SELECT value_json FROM settings WHERE key = ?"));
    s.BindString(0, key);
    if (s.Step()) {
      *json = Text(s, 0).value_or(std::string());
    }
  }
  if (schema_current_) {
    sql::Statement s(db_.GetUniqueStatement(
        "SELECT id, space_id, name, color, collapsed FROM tab_groups"));
    while (s.Step()) {
      TabGroup group;
      group.id = Text(s, 0).value_or(std::string());
      group.space_id = Text(s, 1).value_or(std::string());
      if (!IsUuidV4(group.id) ||
          !std::ranges::contains(space_ids, group.space_id)) {
        LOG(WARNING) << "clu: tab_groups row with a bad id or space skipped";
        continue;
      }
      group.name = CleanName(Text(s, 2).value_or(std::string()));
      if (group.name.empty()) {
        group.name = "Group";
      }
      const std::string color = Text(s, 3).value_or(std::string());
      group.color = IsGroupColor(color) ? color : "grey";
      group.collapsed = Number(s, 4) == 1;
      load.groups.push_back(std::move(group));
    }
    if (!s.Succeeded()) {
      // Rows without their group would leave it for good at the next write, so a partial read fails the repair too.
      read_ok = false;
    }
  }

  // Splits: junk rows rebuild from their tabs or dissolve, and every tab
  // carries the split that holds it.
  SplitRepairResult splits;
  {
    std::vector<RawSplitRow> rows;
    sql::Statement s(db_.GetUniqueStatement(
        "SELECT id, space_id, layout, focused_tab_id, created_at, updated_at "
        "FROM tab_splits"));
    while (s.Step()) {
      RawSplitRow row;
      row.id = Text(s, 0);
      row.space_id = Text(s, 1);
      row.layout = Text(s, 2);
      row.focused_tab_id = Text(s, 3);
      row.created_at = static_cast<int64_t>(Number(s, 4).value_or(0));
      row.updated_at = static_cast<int64_t>(Number(s, 5).value_or(0));
      rows.push_back(std::move(row));
    }
    read_ok = read_ok && s.Succeeded();
    splits = RepairSplits(rows, SplitMembers(load.tree.nodes));
  }
  if (!splits.member_fixes.empty() || !splits.dropped.empty() ||
      !splits.rewritten.empty()) {
    LOG(WARNING) << "clu: tab_splits repair: " << splits.dropped.size()
                 << " dropped, " << splits.rewritten.size() << " rebuilt, "
                 << splits.member_fixes.size() << " tabs fixed";
    std::map<std::string, std::optional<std::string>> fixes(
        splits.member_fixes.begin(), splits.member_fixes.end());
    for (TabNode& node : load.tree.nodes) {
      if (const auto it = fixes.find(node.id); it != fixes.end()) {
        node.split_id = it->second;
      }
    }
  }
  // A failed read repairs only the rows in memory, like tab_nodes below.
  if (read_ok && writable() && (!splits.member_fixes.empty() || !splits.dropped.empty() ||
                  !splits.rewritten.empty())) {
    sql::Transaction transaction(&db_);
    bool ok = transaction.Begin();
    for (const std::string& id : splits.dropped) {
      ok = ok && DeleteSplit(db_, id);
    }
    for (const SplitRow& split : splits.splits) {
      if (std::ranges::find(splits.rewritten, split.id) !=
          splits.rewritten.end()) {
        ok = ok && InsertSplit(db_, split);
      }
    }
    for (const auto& [id, split_id] : splits.member_fixes) {
      sql::Statement fix(db_.GetCachedStatement(
          SQL_FROM_HERE, "UPDATE tab_nodes SET split_id = ? WHERE id = ?"));
      BindOptional(fix, 0, split_id);
      fix.BindString(1, id);
      ok = ok && fix.Run();
    }
    if (ok) {
      transaction.Commit();
    } else {
      transaction.Rollback();
      LOG(ERROR) << "clu: tab_splits repair not written";
    }
  }
  load.splits = std::move(splits.splits);

  // Every repair, and the pinned URL reset, lands in one transaction: the stored rows become exactly the tree just
  // read.
  if (!read_ok) {
    LOG(ERROR) << "clu: tab_nodes read failed; the stored rows are left as "
                  "they are";
  } else if (writable() && (!load.tree.kinds.empty() || !load.tree.deleted.empty() ||
             reset)) {
    sql::Transaction transaction(&db_);
    bool ok = transaction.Begin();
    if (ok) {
      ok = db_.Execute("DELETE FROM tab_nodes");
      for (const TabNode& node : load.tree.nodes) {
        ok = ok && InsertNode(db_, node);
      }
      ok = ok && db_.Execute(
                     "DELETE FROM space_tab_state WHERE space_id NOT IN "
                     "(SELECT id FROM spaces)");
      for (const auto& [space_id, state] : load.space_states) {
        ok = ok && WriteSpaceState(db_, space_id, state);
      }
    }
    if (ok) {
      transaction.Commit();
    } else {
      transaction.Rollback();
      LOG(ERROR) << "clu: tab_nodes repair not written";
    }
  }
  load.recovered = recovered_;
  // Not over the backups a damaged file just came back from.
  if (!recovered_) {
    BackUpIfDue(now);
  }
  return load;
}

bool CluStore::Write(StoreWrite write) {
  if (!open_ || write.empty()) {
    return false;
  }
  if (read_only_) {
    // Nothing is saved this session, and the user was told: the caller has nothing to keep for a retry.
    return true;
  }
  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }
  bool ok = !fail_writes_for_testing_;
  if (write.replace_tabs) {
    ok = ok && db_.Execute("DELETE FROM tab_nodes") &&
         db_.Execute("DELETE FROM space_tab_state") &&
         db_.Execute("DELETE FROM tab_splits") &&
         db_.Execute("DELETE FROM tab_groups");
  }
  for (const std::string& id : write.archive_deletes) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE, "DELETE FROM archived_tabs WHERE id = ?"));
    s.BindString(0, id);
    ok = ok && s.Run();
  }
  for (StoreWrite::ArchiveBatch& batch : write.archive) {
    std::vector<std::string> written;
    ok = ok && InsertArchive(std::move(batch.snapshots), batch.reason,
                             batch.now, &written);
  }
  for (const std::string& id : write.deletes) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE, "DELETE FROM tab_nodes WHERE id = ?"));
    s.BindString(0, id);
    ok = ok && s.Run();
  }
  for (const TabNode& node : write.upserts) {
    ok = ok && InsertNode(db_, node);
  }
  for (const auto& [space_id, state] : write.spaces) {
    ok = ok && WriteSpaceState(db_, space_id, state);
  }
  for (const std::string& id : write.split_deletes) {
    ok = ok && DeleteSplit(db_, id);
  }
  for (const SplitRow& split : write.split_upserts) {
    ok = ok && InsertSplit(db_, split);
  }
  for (const std::string& id : write.group_deletes) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE, "DELETE FROM tab_groups WHERE id = ?"));
    s.BindString(0, id);
    ok = ok && s.Run();
  }
  for (const TabGroup& group : write.group_upserts) {
    ok = ok && InsertGroup(db_, group);
  }
  if (!ok) {
    transaction.Rollback();
    LOG(ERROR) << "clu: tab write rolled back";
    return false;
  }
  return transaction.Commit();
}

StoreWriteResult CluStore::WriteOrReopen(StoreWrite write, int64_t now) {
  if (IsDamaged()) {
    return Reopen(now);
  }
  if (Write(std::move(write))) {
    return StoreWriteResult::kWritten;
  }
  return IsDamaged() ? Reopen(now) : StoreWriteResult::kFailed;
}

bool CluStore::IsDamaged() {
  if (std::exchange(suspect_, false) && persistent_ && db_.is_open() &&
      !QuickCheck()) {
    return true;
  }
  return WentBad();
}

StoreWriteResult CluStore::Reopen(int64_t now) {
  LOG(ERROR) << "clu: " << path_ << " went bad while Rio runs; opening it again";
  meta_.Reset();
  db_.Close();
  open_ = false;
  persistent_ = false;
  schema_current_ = false;
  suspect_ = false;
  recovered_.reset();
  Open(now);
  return persistent_ ? StoreWriteResult::kReopened
                     : StoreWriteResult::kReopenedInMemory;
}

std::vector<std::string> CluStore::AddArchive(
    std::vector<ArchiveSnapshot> snapshots,
    ArchiveReason reason,
    int64_t now) {
  std::vector<std::string> written;
  if (!writable()) {
    return written;
  }
  sql::Transaction transaction(&db_);
  if (!transaction.Begin() ||
      !InsertArchive(std::move(snapshots), reason, now, &written) ||
      !transaction.Commit()) {
    written.clear();
  }
  return written;
}

bool CluStore::InsertArchive(std::vector<ArchiveSnapshot> snapshots,
                             ArchiveReason reason,
                             int64_t now,
                             std::vector<std::string>* written) {
  // A row the tab policy refuses is dropped on purpose, which is not a failure.
  std::erase_if(snapshots, [](const ArchiveSnapshot& s) {
    return !IsUuidV4(s.archive_id) || !IsRestorableTabUrl(s.url);
  });
  // Members of one split archived together form a group that restores as a split. The group is the
  // split's own id: RecentState keeps how the split stood under that id.
  std::map<std::string, int> split_counts;
  for (const ArchiveSnapshot& s : snapshots) {
    if (s.split_id) {
      ++split_counts[*s.split_id];
    }
  }
  for (ArchiveSnapshot& snap : snapshots) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "INSERT OR REPLACE INTO archived_tabs (id, space_id, title, url, "
        "nav_state, reason, group_id, archived_at, section, parent_id, "
        "position, pinned_url, title_override, custom_icon, container_id) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    std::optional<std::string> nav;
    if (snap.nav_state) {
      if (std::optional<NavState> parsed = ParseNavState(*snap.nav_state)) {
        nav = CappedNavStateJson(std::move(*parsed));
      }
    }
    std::string title;
    base::TruncateUTF8ToByteSize(CleanTitle(snap.title), kMaxArchiveTitle,
                                 &title);
    s.BindString(0, snap.archive_id);
    BindOrNull(s, 1, IsUuidV4(snap.space_id) ? snap.space_id : std::string());
    s.BindString(2, title);
    s.BindString(3, snap.url);
    BindOptional(s, 4, nav);
    s.BindString(5, ArchiveReasonName(reason));
    std::optional<std::string> group;
    if (snap.split_id) {
      if (split_counts[*snap.split_id] >= 2) {
        group = snap.split_id;
      }
    }
    BindOptional(s, 6, group);
    s.BindInt64(7, now);
    if (snap.section == Section::kToday) {
      for (int column = 8; column <= 13; ++column) {
        s.BindNull(column);
      }
    } else {
      s.BindString(8, SectionName(snap.section));
      BindOrNull(s, 9, snap.parent_id);
      s.BindInt(10, snap.position);
      BindOptional(s, 11, snap.pinned_url);
      BindOptional(s, 12, snap.title_override);
      BindOptional(s, 13, snap.custom_icon);
    }
    BindOrNull(s, 14, snap.container_id);
    if (!s.Run()) {
      return false;
    }
    written->push_back(snap.archive_id);
  }
  return true;
}

std::optional<ArchiveRow> CluStore::ReadArchiveRow(sql::Statement& s) {
  const std::optional<std::string> id = Text(s, 0);
  auto junk = [&](const char* why) -> std::optional<ArchiveRow> {
    const std::string key = id.value_or("?").substr(0, 64);
    if (logged_junk_.insert(key).second) {
      LOG(WARNING) << "clu: unreadable archive row skipped (" << why << ")";
    }
    return std::nullopt;
  };
  if (!id || id->empty()) {
    return junk("id");
  }
  const std::optional<std::string> reason_name = Text(s, 5);
  const std::optional<ArchiveReason> reason =
      reason_name ? ArchiveReasonFromName(*reason_name) : std::nullopt;
  if (!reason) {
    return junk("reason");
  }
  const std::optional<std::string> url = Text(s, 3);
  if (!url || url->empty() || url->size() > kMaxUrlLength) {
    return junk("url");
  }
  const std::optional<double> archived_at = Number(s, 7);
  if (!archived_at) {
    return junk("archived_at");
  }
  ArchiveRow row;
  row.id = *id;
  const std::optional<std::string> space_id = Text(s, 1);
  row.space_id = space_id && IsUuidV4(*space_id) ? *space_id : std::string();
  std::string title;
  base::TruncateUTF8ToByteSize(CleanTitle(Text(s, 2).value_or(std::string())),
                               kMaxArchiveTitle, &title);
  row.title = title.empty() ? DisplayHost(*url) : title;
  row.url = *url;
  if (const std::optional<std::string> nav = Text(s, 4)) {
    // A corrupt nav state reads as none: the row restores at its URL.
    if (std::optional<NavState> parsed = ParseNavState(*nav)) {
      row.nav_state = SerializeNavState(*parsed);
    }
  }
  row.reason = *reason;
  row.group_id = Text(s, 6);
  if (row.group_id && row.group_id->empty()) {
    row.group_id.reset();
  }
  row.archived_at = static_cast<int64_t>(*archived_at);
  // Where it was. Junk here reads as a Today row, which can always come back.
  const std::optional<std::string> section = Text(s, 8);
  const std::optional<std::string> pinned_url = Text(s, 11);
  if (section && pinned_url && IsRestorableTabUrl(*pinned_url)) {
    row.section = SectionFromName(*section).value_or(Section::kToday);
  }
  if (row.section != Section::kToday) {
    row.parent_id = Text(s, 9).value_or(std::string());
    row.position = static_cast<int>(
        std::clamp(Number(s, 10).value_or(0), 0.0, 100000.0));
    row.pinned_url = pinned_url;
    if (const std::optional<std::string> name = Text(s, 12)) {
      const std::string clean = CleanName(*name);
      if (!clean.empty()) {
        row.title_override = clean;
      }
    }
    if (const std::optional<std::string> icon = Text(s, 13);
        icon && icon->size() <= 64) {
      row.custom_icon = icon;
    }
  }
  const std::optional<std::string> container_id = Text(s, 14);
  row.container_id =
      container_id && IsUuidV4(*container_id) ? *container_id : std::string();
  return row;
}

ArchivePage CluStore::ListArchive(const std::string& query,
                                  const std::string& cursor,
                                  int limit) {
  ArchivePage page;
  if (!open_ || !schema_current_) {
    return page;
  }
  limit = std::clamp(limit, 1, kArchivePageMax);
  std::optional<std::pair<int64_t, std::string>> after;
  if (!cursor.empty()) {
    after = ParseCursor(cursor);
    if (!after) {
      return page;
    }
  }
  const std::string trimmed(
      base::TrimWhitespaceASCII(query.substr(0, 1024), base::TRIM_ALL));
  const std::string pattern = LikePattern(trimmed);
  sql::Statement s(db_.GetCachedStatement(
      SQL_FROM_HERE,
      "SELECT id, space_id, title, url, nav_state, reason, group_id, "
      "archived_at, section, parent_id, position, pinned_url, title_override, "
      "custom_icon, container_id FROM archived_tabs WHERE (? = 0 OR archived_at < ? OR "
      "(archived_at = ? AND id < ?)) AND (? = '' OR title LIKE ? ESCAPE '\\' "
      "OR url LIKE ? ESCAPE '\\') ORDER BY archived_at DESC, id DESC LIMIT ?"));
  s.BindInt(0, after ? 1 : 0);
  s.BindInt64(1, after ? after->first : 0);
  s.BindInt64(2, after ? after->first : 0);
  s.BindString(3, after ? after->second : std::string());
  s.BindString(4, trimmed);
  s.BindString(5, pattern);
  s.BindString(6, pattern);
  s.BindInt(7, limit);
  int read = 0;
  std::string last_id;
  int64_t last_at = 0;
  while (s.Step()) {
    ++read;
    // The cursor follows the last row read, junk or not, so a skipped row never stops paging.
    last_id = Text(s, 0).value_or(std::string());
    last_at = static_cast<int64_t>(Number(s, 7).value_or(0));
    if (std::optional<ArchiveRow> row = ReadArchiveRow(s)) {
      page.rows.push_back(std::move(*row));
    }
  }
  if (read == limit && !last_id.empty()) {
    page.next_cursor =
        base::StrCat({base::NumberToString(last_at), ":", last_id});
  }
  return page;
}

std::vector<ArchiveRow> CluStore::GetArchive(
    const std::vector<std::string>& ids) {
  std::vector<ArchiveRow> rows;
  if (!open_ || !schema_current_) {
    return rows;
  }
  for (const std::string& id : ids) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "SELECT id, space_id, title, url, nav_state, reason, group_id, "
        "archived_at, section, parent_id, position, pinned_url, title_override, "
        "custom_icon, container_id FROM archived_tabs WHERE id = ?"));
    s.BindString(0, id);
    if (s.Step()) {
      if (std::optional<ArchiveRow> row = ReadArchiveRow(s)) {
        rows.push_back(std::move(*row));
      }
    }
  }
  return rows;
}

int CluStore::RemoveArchive(const std::vector<std::string>& ids) {
  if (!writable() || ids.empty()) {
    return 0;
  }
  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return 0;
  }
  int removed = 0;
  for (const std::string& id : ids) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE, "DELETE FROM archived_tabs WHERE id = ?"));
    s.BindString(0, id);
    if (s.Run()) {
      removed += static_cast<int>(db_.GetLastChangeCount());
    }
  }
  return transaction.Commit() ? removed : 0;
}

int CluStore::RemoveArchiveBetween(int64_t begin, int64_t end) {
  if (!writable() || end <= begin) {
    return 0;
  }
  sql::Statement s(db_.GetCachedStatement(
      SQL_FROM_HERE,
      "DELETE FROM archived_tabs WHERE archived_at >= ? AND archived_at < ?"));
  s.BindInt64(0, begin);
  s.BindInt64(1, end);
  return s.Run() ? static_cast<int>(db_.GetLastChangeCount()) : 0;
}

std::map<std::string, std::string> CluStore::GetImportMap(
    const std::string& source,
    const std::vector<std::string>& keys) {
  std::map<std::string, std::string> out;
  if (!open_) {
    return out;
  }
  for (const std::string& key : keys) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "SELECT clu_id FROM import_map WHERE source = ? AND source_key = ?"));
    s.BindString(0, source);
    s.BindString(1, key);
    if (s.Step()) {
      out.emplace(key, s.ColumnString(0));
    }
  }
  return out;
}

bool CluStore::PutImportMap(
    const std::string& source,
    std::vector<std::pair<std::string, std::string>> rows) {
  if (!writable() || rows.empty()) {
    return false;
  }
  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }
  for (const auto& [key, clu_id] : rows) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "INSERT OR REPLACE INTO import_map (source, source_key, clu_id) "
        "VALUES (?, ?, ?)"));
    s.BindString(0, source);
    s.BindString(1, key);
    s.BindString(2, clu_id);
    if (!s.Run()) {
      return false;
    }
  }
  return transaction.Commit();
}

int CluStore::Prune(int64_t now) {
  if (!writable()) {
    return 0;
  }
  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return 0;
  }
  int removed = 0;
  {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE, "DELETE FROM archived_tabs WHERE archived_at <= ?"));
    s.BindInt64(0, now - kArchiveRetentionMs);
    if (s.Run()) {
      removed += static_cast<int>(db_.GetLastChangeCount());
    }
  }
  {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "DELETE FROM archived_tabs WHERE id IN (SELECT id FROM archived_tabs "
        "ORDER BY archived_at DESC, id DESC LIMIT -1 OFFSET ?)"));
    s.BindInt(0, kArchiveMaxRows);
    if (s.Run()) {
      removed += static_cast<int>(db_.GetLastChangeCount());
    }
  }
  if (!transaction.Commit()) {
    return 0;
  }
  if (removed > 0) {
    LOG(WARNING) << "clu: archive pruned " << removed << " rows";
  }
  return removed;
}

std::vector<ArchiveRow> CluStore::NewestReopenable(
    const std::set<std::string>& skip) {
  std::vector<ArchiveRow> out;
  if (!open_ || !schema_current_) {
    return out;
  }
  std::optional<ArchiveRow> newest;
  {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "SELECT id, space_id, title, url, nav_state, reason, group_id, "
        "archived_at, section, parent_id, position, pinned_url, title_override, "
        "custom_icon, container_id FROM archived_tabs WHERE reason IN ('close', 'clear', "
        "'delete', 'mini') ORDER BY archived_at DESC, rowid DESC LIMIT ?"));
    s.BindInt(0, kReopenScan + static_cast<int>(skip.size()));
    // A row the tab policy refuses would come back on every press, so the fallback looks past it.
    while (s.Step()) {
      std::optional<ArchiveRow> row = ReadArchiveRow(s);
      if (row && !skip.contains(row->id) && IsRestorableTabUrl(row->url)) {
        newest = std::move(row);
        break;
      }
    }
  }
  if (!newest) {
    return out;
  }
  const bool batch = newest->reason == ArchiveReason::kClear ||
                     newest->reason == ArchiveReason::kDelete;
  if (batch) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "SELECT id, space_id, title, url, nav_state, reason, group_id, "
        "archived_at, section, parent_id, position, pinned_url, title_override, "
        "custom_icon, container_id FROM archived_tabs WHERE archived_at = ? AND reason IN "
        "('close', 'clear', 'delete') ORDER BY rowid"));
    s.BindInt64(0, newest->archived_at);
    while (s.Step()) {
      if (std::optional<ArchiveRow> row = ReadArchiveRow(s)) {
        out.push_back(std::move(*row));
      }
    }
  } else if (newest->group_id) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "SELECT id, space_id, title, url, nav_state, reason, group_id, "
        "archived_at, section, parent_id, position, pinned_url, title_override, "
        "custom_icon, container_id FROM archived_tabs WHERE group_id = ? AND archived_at = ? "
        "AND reason IN ('close', 'clear', 'delete', 'mini') ORDER BY rowid"));
    // Panes of one split that closed at two times are two steps back.
    s.BindString(0, *newest->group_id);
    s.BindInt64(1, newest->archived_at);
    while (s.Step()) {
      if (std::optional<ArchiveRow> row = ReadArchiveRow(s)) {
        out.push_back(std::move(*row));
      }
    }
  }
  std::erase_if(out,
                [&](const ArchiveRow& row) { return skip.contains(row.id); });
  if (out.empty()) {
    out.push_back(std::move(*newest));
  }
  return out;
}

bool CluStore::ReplaceSpaces(std::vector<SpaceRow> spaces, int64_t now) {
  if (!writable()) {
    return false;
  }
  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }
  // A space that left the list goes, unless rows of it are still here: they are on their way out, and a crash before
  // they are gone must not read as rows of no space.
  std::set<std::string> listed;
  for (const SpaceRow& space : spaces) {
    listed.insert(space.id);
  }
  std::vector<int64_t> gone;
  bool ok = true;
  {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "SELECT rowid, id FROM spaces WHERE id IS NULL OR id NOT IN (SELECT "
        "space_id FROM tab_nodes WHERE space_id IS NOT NULL)"));
    while (s.Step()) {
      const std::optional<std::string> id = Text(s, 1);
      if (!id || !listed.contains(*id)) {
        gone.push_back(s.ColumnInt64(0));
      }
    }
    ok = s.Succeeded();
  }
  for (const int64_t rowid : gone) {
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE, "DELETE FROM spaces WHERE rowid = ?"));
    s.BindInt64(0, rowid);
    ok = ok && s.Run();
  }
  // created_at stays what it was: it breaks position ties and says when the space was made.
  for (size_t i = 0; ok && i < spaces.size(); ++i) {
    const SpaceRow& space = spaces[i];
    // Two statements: Chromium's SQLite is built without ON CONFLICT DO UPDATE (SQLITE_OMIT_UPSERT).
    sql::Statement add(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "INSERT OR IGNORE INTO spaces (id, created_at) VALUES (?, ?)"));
    add.BindString(0, space.id);
    add.BindInt64(1, now);
    ok = add.Run();
    sql::Statement s(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "UPDATE spaces SET name = ?, icon_kind = ?, icon_value = ?, color = ?, "
        "position = ?, updated_at = ? WHERE id = ?"));
    s.BindString(0, space.name);
    s.BindString(1, space.icon_kind);
    if (space.icon_kind == "emoji" || space.icon_kind == "symbol") {
      s.BindString(2, space.icon_value);
    } else {
      s.BindNull(2);
    }
    s.BindString(3, space.color);
    s.BindInt(4, static_cast<int>(i));
    s.BindInt64(5, now);
    s.BindString(6, space.id);
    ok = ok && s.Run();
  }
  if (!ok) {
    transaction.Rollback();
    LOG(ERROR) << "clu: space mirror write rolled back";
    return false;
  }
  return transaction.Commit();
}

bool CluStore::SetSetting(const std::string& key,
                          const std::string& value_json,
                          int64_t now) {
  if (!writable()) {
    return false;
  }
  sql::Statement s(db_.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT OR REPLACE INTO settings (key, value_json, updated_at) VALUES "
      "(?, ?, ?)"));
  s.BindString(0, key);
  s.BindString(1, value_json);
  s.BindInt64(2, now);
  return s.Run();
}

}  // namespace clu
