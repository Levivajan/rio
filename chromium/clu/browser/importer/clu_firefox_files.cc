// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_firefox_files.h"

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

#include "base/containers/fixed_flat_map.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/values.h"
#include "clu/browser/importer/clu_bookmark_tree.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "sql/database.h"
#include "sql/statement.h"

namespace clu {

namespace {

std::string TextOf(const base::DictValue& dict, std::string_view key) {
  const std::string* text = dict.FindString(key);
  return text ? *text : std::string();
}

constexpr size_t kMaxIniBytes = 1024 * 1024;
constexpr size_t kMaxFirefoxProfiles = 100;
constexpr size_t kMaxContainersBytes = 1024 * 1024;
constexpr char kLz4Magic[] = "mozLz40";
constexpr int64_t kDayMs = 24 * 60 * 60 * 1000;

// The bookmark roots by their fixed guid, in the order they come over.
constexpr struct {
  const char* guid;
  const char* title;
} kBookmarkRoots[] = {
    {"toolbar_____", "Bookmarks bar"},
    {"menu________", "Bookmarks menu"},
    {"unfiled_____", "Other bookmarks"},
    {"mobile______", "Mobile bookmarks"},
};

// A database copied out of the profile and opened, or null. The copy goes with it.
struct CopiedDatabase {
  base::ScopedTempDir dir;
  sql::Database db{sql::Database::Tag("CluModel")};
};

std::unique_ptr<CopiedDatabase> OpenCopy(const base::FilePath& file, const base::FilePath& temp_root) {
  auto copied = std::make_unique<CopiedDatabase>();
  if (temp_root.empty() || !base::PathExists(file) || base::DirectoryExists(file) || base::IsLink(file) ||
      !base::CreateDirectory(temp_root) || !copied->dir.CreateUniqueTempDirUnderPath(temp_root)) {
    return nullptr;
  }
  const base::FilePath copy = copied->dir.GetPath().Append(file.BaseName());
  if (!CopyImportDatabase(file, copy)) {
    return nullptr;
  }
  // A damaged file makes statements fail; without a callback a debug build would stop there.
  copied->db.set_error_callback(base::BindRepeating([](int, sql::Statement*) {}));
  return copied->db.Open(copy) ? std::move(copied) : nullptr;
}

int64_t UnixUsToChromeUs(int64_t us) {
  return us > 0 ? us + kChromeEpochDeltaMs * 1000 : 0;
}

const base::DictValue* DictAt(const base::ListValue& list, size_t i) {
  return i < list.size() ? list[i].GetIfDict() : nullptr;
}

}  // namespace

std::vector<FirefoxProfile> ParseFirefoxProfiles(std::string_view ini, const base::FilePath& data_dir) {
  struct Section {
    std::string name;
    std::map<std::string, std::string> values;
  };
  std::vector<Section> sections;
  for (std::string_view line :
       base::SplitStringPiece(ini, "\r\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (line.starts_with('[') && line.ends_with(']')) {
      sections.push_back({.name = std::string(line.substr(1, line.size() - 2))});
    } else if (const size_t eq = line.find('='); eq != std::string_view::npos && !sections.empty()) {
      sections.back().values.emplace(line.substr(0, eq), line.substr(eq + 1));
    }
  }
  auto value = [](const Section& s, const char* key) {
    const auto it = s.values.find(key);
    return it == s.values.end() ? std::string() : it->second;
  };
  // The installed app's own default beats the list's.
  std::string first;
  for (const Section& s : sections) {
    if (s.name.starts_with("Install") && first.empty()) {
      first = value(s, "Default");
    }
  }
  std::vector<FirefoxProfile> out;
  std::vector<std::pair<int, FirefoxProfile>> found;
  for (const Section& s : sections) {
    const std::string path = value(s, "Path");
    if (!s.name.starts_with("Profile") || path.empty() || !base::IsStringUTF8(path) ||
        found.size() >= kMaxFirefoxProfiles) {
      continue;
    }
    const base::FilePath given(path);
    const bool relative = value(s, "IsRelative") != "0";
    if (given.ReferencesParent() || given.IsAbsolute() == relative) {
      continue;
    }
    FirefoxProfile profile;
    profile.path = relative ? data_dir.Append(given) : given;
    profile.dir = profile.path.BaseName().value();
    profile.name = ImportTitle(value(s, "Name"));
    if (profile.name.empty()) {
      profile.name = profile.dir;
    }
    if (std::ranges::any_of(found, [&](const auto& f) { return f.second.dir == profile.dir; })) {
      continue;
    }
    const int rank = !first.empty() && path == first ? 0 : value(s, "Default") == "1" ? 1 : 2;
    found.emplace_back(rank, std::move(profile));
  }
  std::ranges::stable_sort(found, {}, [](const auto& f) { return f.first; });
  for (auto& [rank, profile] : found) {
    out.push_back(std::move(profile));
  }
  return out;
}

std::vector<FirefoxProfile> ReadFirefoxProfiles(const base::FilePath& data_dir) {
  std::string ini;
  if (!base::ReadFileToStringWithMaxSize(data_dir.Append("profiles.ini"), &ini, kMaxIniBytes)) {
    return {};
  }
  std::vector<FirefoxProfile> profiles = ParseFirefoxProfiles(ini, data_dir);
  std::erase_if(profiles, [](const FirefoxProfile& p) { return !base::DirectoryExists(p.path); });
  return profiles;
}

BookmarksResult ReadFirefoxBookmarks(const base::FilePath& profile,
                                     std::string_view key_profile,
                                     const base::FilePath& temp_root) {
  BookmarksResult failed;
  failed.error = kBookmarksDamaged;
  std::unique_ptr<CopiedDatabase> copy = OpenCopy(profile.Append("places.sqlite"), temp_root);
  if (!copy) {
    return failed;
  }
  // type 1 is a page, 2 a folder; separators (3) are nothing to bring.
  sql::Statement s(copy->db.GetUniqueStatement(
      "SELECT b.id, b.type, b.parent, b.title, b.guid, p.url, p.title FROM moz_bookmarks b "
      "LEFT JOIN moz_places p ON b.fk = p.id WHERE b.type IN (1, 2) ORDER BY b.parent, b.position, b.id LIMIT ?"));
  if (!s.is_valid()) {
    return failed;
  }
  s.BindInt64(0, static_cast<int64_t>(kMaxImportItems) * 4);
  struct Row {
    int64_t id = 0;
    RawBookmark bookmark;
  };
  std::map<int64_t, std::vector<Row>> children;
  std::map<std::string, int64_t> ids;
  while (s.Step()) {
    Row row;
    row.id = s.ColumnInt64(0);
    row.bookmark.folder = s.ColumnInt(1) == 2;
    row.bookmark.title = s.ColumnString(3);
    row.bookmark.id = s.ColumnString(4);
    row.bookmark.url = s.ColumnString(5);
    if (row.bookmark.title.empty() && !row.bookmark.folder) {
      row.bookmark.title = s.ColumnString(6);
    }
    if (row.bookmark.folder) {
      ids.emplace(row.bookmark.id, row.id);
    }
    children[s.ColumnInt64(2)].push_back(std::move(row));
  }
  if (!s.Succeeded()) {
    return failed;
  }
  std::vector<RawBookmark> raw;
  // Depth first in order. Each folder's children are taken once, so a loop in a damaged file ends.
  struct Step {
    Row row;
    int parent;
  };
  std::vector<Step> stack;
  auto push = [&](int64_t id, int parent) {
    auto node = children.extract(id);
    if (node) {
      for (auto it = node.mapped().rbegin(); it != node.mapped().rend(); ++it) {
        stack.push_back({std::move(*it), parent});
      }
    }
  };
  for (const auto& root : kBookmarkRoots) {
    const auto id = ids.find(root.guid);
    if (id == ids.end()) {
      continue;
    }
    raw.push_back({.id = root.guid, .folder = true, .title = root.title});
    push(id->second, static_cast<int>(raw.size()) - 1);
    while (!stack.empty()) {
      Step step = std::move(stack.back());
      stack.pop_back();
      step.row.bookmark.parent = step.parent;
      const bool folder = step.row.bookmark.folder;
      raw.push_back(std::move(step.row.bookmark));
      if (folder) {
        push(step.row.id, static_cast<int>(raw.size()) - 1);
      }
    }
  }
  return BookmarksFromTree(raw, key_profile);
}

HistoryReadResult ReadFirefoxHistory(const base::FilePath& profile,
                                     int64_t now_ms,
                                     const base::FilePath& temp_root) {
  HistoryReadResult result;
  std::unique_ptr<CopiedDatabase> copy = OpenCopy(profile.Append("places.sqlite"), temp_root);
  if (!copy) {
    result.error = kHistoryUnreadable;
    return result;
  }
  sql::Statement s(copy->db.GetUniqueStatement(
      "SELECT url, title, visit_count, typed, last_visit_date FROM moz_places "
      "WHERE hidden = 0 AND visit_count > 0 AND last_visit_date >= ? AND last_visit_date <= ? "
      "AND (url LIKE 'http://%' OR url LIKE 'https://%') ORDER BY last_visit_date DESC LIMIT ?"));
  if (!s.is_valid()) {
    result.error = kHistoryUnreadable;
    return result;
  }
  s.BindInt64(0, (now_ms - kImportHistoryDays * kDayMs) * 1000);
  s.BindInt64(1, now_ms * 1000);
  s.BindInt64(2, static_cast<int64_t>(kMaxImportHistory));
  while (s.Step()) {
    const std::optional<std::string> url = ImportUrl(s.ColumnString(0));
    if (!url) {
      ++result.skipped;
      continue;
    }
    ImportedVisit row;
    row.url = *url;
    row.title = ImportTitle(s.ColumnString(1));
    row.visit_count = static_cast<int>(std::clamp<int64_t>(s.ColumnInt64(2), 1, 1'000'000));
    // Only whether it was ever typed is kept, not how often.
    row.typed_count = s.ColumnInt64(3) > 0 ? 1 : 0;
    row.last_visit_at = s.ColumnInt64(4) / 1000;
    result.rows.push_back(std::move(row));
  }
  if (!s.Succeeded()) {
    result.rows.clear();
    result.skipped = 0;
    result.error = kHistoryUnreadable;
  }
  return result;
}

std::vector<SidebarCookie> ReadFirefoxCookies(const base::FilePath& profile,
                                              int64_t now_ms,
                                              const base::FilePath& temp_root,
                                              SidebarSecretsSkips* skips) {
  std::vector<SidebarCookie> out;
  std::unique_ptr<CopiedDatabase> copy = OpenCopy(profile.Append("cookies.sqlite"), temp_root);
  if (!copy) {
    return out;
  }
  // originAttributes names a container, a partition or both. A container's cookies say which (source_container); the
  // partitioned ones stay behind. The plain jar comes first, so the cap takes from the containers.
  constexpr std::string_view kContainer = "^userContextId=";
  sql::Statement s(copy->db.GetUniqueStatement(
      "SELECT host, name, value, path, expiry, lastAccessed, creationTime, isSecure, isHttpOnly, sameSite, "
      "originAttributes FROM moz_cookies WHERE originAttributes = '' OR originAttributes GLOB '^userContextId=[0-9]*' "
      "ORDER BY originAttributes <> '', rowid"));
  if (!s.is_valid()) {
    return out;
  }
  while (s.Step()) {
    SidebarCookie c;
    if (const std::string attributes = s.ColumnString(10); !attributes.empty()) {
      // Digits to the end: anything after them is a partition too.
      if (!base::StringToInt(std::string_view(attributes).substr(kContainer.size()), &c.source_container) ||
          c.source_container <= 0) {
        continue;
      }
    }
    c.host_key = s.ColumnString(0);
    c.name = s.ColumnString(1);
    c.value = s.ColumnString(2);
    // Seconds, or milliseconds since the file's version 16: seconds stay under this until the year 5138.
    int64_t expiry_ms = s.ColumnInt64(4);
    if (expiry_ms < 100'000'000'000) {
      expiry_ms *= 1000;
    }
    if (expiry_ms <= now_ms) {
      continue;
    }
    if (out.size() >= kMaxSidebarCookies) {
      ++skips->over_cap;
      continue;
    }
    if (c.host_key.empty() || c.host_key.size() > 255 || c.name.size() > 4096 ||
        (c.name.empty() && c.value.empty()) || expiry_ms > int64_t{1} << 52) {
      ++skips->bad_rows;
      continue;
    }
    c.path = s.ColumnString(3);
    c.persistent = true;
    c.expires_utc = ToChromeTime(expiry_ms);
    c.last_access_utc = UnixUsToChromeUs(s.ColumnInt64(5));
    c.creation_utc = UnixUsToChromeUs(s.ColumnInt64(6));
    c.secure = s.ColumnBool(7);
    c.httponly = s.ColumnBool(8);
    // 0 is None, 1 Lax, 2 Strict as in Chromium; None without Secure is a cookie that never said.
    const int same_site = s.ColumnInt(9);
    c.samesite = same_site == 1 || same_site == 2 || (same_site == 0 && c.secure) ? same_site : -1;
    c.priority = 1;
    out.push_back(std::move(c));
  }
  return out;
}

std::optional<std::string> DecodeMozLz4(base::span<const uint8_t> file) {
  // The magic's 8 bytes include its final 0.
  if (file.size() < 12 || base::as_string_view(file.first<8>()) != std::string_view(kLz4Magic, 8)) {
    return std::nullopt;
  }
  const size_t size = base::U32FromLittleEndian(file.subspan<8, 4>());
  if (size == 0 || size > kMaxSessionBytes) {
    return std::nullopt;
  }
  const base::span<const uint8_t> in = file.subspan<12>();
  std::string out;
  out.reserve(size);
  size_t at = 0;
  // A length of 15 goes on in the next bytes, up to the first that isn't 255.
  auto length = [&](size_t n) -> std::optional<size_t> {
    if (n != 15) {
      return n;
    }
    while (at < in.size() && n <= size) {
      const uint8_t more = in[at++];
      n += more;
      if (more != 255) {
        return n;
      }
    }
    return std::nullopt;
  };
  while (at < in.size()) {
    const uint8_t token = in[at++];
    const std::optional<size_t> literals = length(token >> 4);
    if (!literals || *literals > in.size() - at || *literals > size - out.size()) {
      return std::nullopt;
    }
    out += base::as_string_view(in.subspan(at, *literals));
    at += *literals;
    if (at == in.size()) {
      // The last sequence is literals only.
      break;
    }
    if (in.size() - at < 2) {
      return std::nullopt;
    }
    const size_t offset = in[at] | (size_t{in[at + 1]} << 8);
    at += 2;
    const std::optional<size_t> match = length(token & 15);
    if (!match || offset == 0 || offset > out.size() || *match + 4 > size - out.size()) {
      return std::nullopt;
    }
    // The match may overlap what it writes, so it goes byte by byte.
    for (size_t i = 0; i < *match + 4; ++i) {
      out.push_back(out[out.size() - offset]);
    }
  }
  return out.size() == size ? std::optional<std::string>(std::move(out)) : std::nullopt;
}

OpenTabsResult ParseFirefoxSession(base::span<const uint8_t> file, std::string_view key_profile) {
  OpenTabsResult result;
  const std::optional<std::string> text = DecodeMozLz4(file);
  const std::optional<base::Value> data =
      text ? base::JSONReader::Read(*text, base::JSON_PARSE_RFC, kMaxImportJsonDepth) : std::nullopt;
  const base::ListValue* windows = data && data->is_dict() ? data->GetDict().FindList("windows") : nullptr;
  if (!windows) {
    result.unreadable = true;
    return result;
  }
  for (const base::Value& window : *windows) {
    const base::ListValue* tabs = window.is_dict() ? window.GetDict().FindList("tabs") : nullptr;
    if (!tabs) {
      continue;
    }
    for (const base::Value& value : *tabs) {
      const base::DictValue* tab = value.GetIfDict();
      const base::ListValue* entries = tab ? tab->FindList("entries") : nullptr;
      if (!entries || entries->empty()) {
        continue;
      }
      // Counted from 1.
      const int size = static_cast<int>(std::min<size_t>(entries->size(), 1'000'000));
      const int index = std::clamp(tab->FindInt("index").value_or(size), 1, size) - 1;
      const base::DictValue* page = DictAt(*entries, static_cast<size_t>(index));
      const std::string* url = page ? page->FindString("url") : nullptr;
      const std::string* title = page ? page->FindString("title") : nullptr;
      if (url) {
        AddOpenTab(result, key_profile, *url, title ? *title : std::string(),
                   std::max(0, tab->FindInt("userContextId").value_or(0)));
      } else {
        ++result.skipped;
      }
    }
  }
  return result;
}

std::vector<SidebarContainerPlan> ReadFirefoxContainers(const base::FilePath& profile) {
  std::string text;
  const base::FilePath file = profile.Append("containers.json");
  if (!base::PathExists(file) || base::IsLink(file) || base::DirectoryExists(file) ||
      !base::ReadFileToStringWithMaxSize(file, &text, kMaxContainersBytes)) {
    return {};
  }
  const std::optional<base::Value> value = base::JSONReader::Read(text, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::ListValue* list = value && value->is_dict() ? value->GetDict().FindList("identities") : nullptr;
  return list ? ParseFirefoxContainers(*list) : std::vector<SidebarContainerPlan>();
}

std::vector<SidebarContainerPlan> ParseFirefoxContainers(const base::ListValue& identities) {
  constexpr auto kNames = base::MakeFixedFlatMap<std::string_view, std::string_view>({
      {"user-context-personal", "Personal"},
      {"user-context-work", "Work"},
      {"user-context-banking", "Banking"},
      {"user-context-shopping", "Shopping"},
      {"userContextPersonal.label", "Personal"},
      {"userContextWork.label", "Work"},
      {"userContextBanking.label", "Banking"},
      {"userContextShopping.label", "Shopping"},
  });
  constexpr auto kColors = base::MakeFixedFlatMap<std::string_view, std::string_view>({
      {"blue", "blue"},
      {"green", "green"},
      {"orange", "orange"},
      {"pink", "pink"},
      {"purple", "purple"},
      {"red", "red"},
      {"toolbar", "grey"},
      {"turquoise", "cyan"},
      {"yellow", "yellow"},
  });
  std::vector<SidebarContainerPlan> out;
  for (const base::Value& value : identities) {
    const base::DictValue* identity = value.GetIfDict();
    // The ones that aren't public are the browser's own.
    if (!identity || !identity->FindBool("public").value_or(false)) {
      continue;
    }
    SidebarContainerPlan container;
    container.id = identity->FindInt("userContextId").value_or(0);
    container.name = ImportTitle(TextOf(*identity, "name"));
    for (const char* key : {"l10nId", "l10nID"}) {
      if (const auto it = kNames.find(TextOf(*identity, key)); container.name.empty() && it != kNames.end()) {
        container.name = std::string(it->second);
      }
    }
    if (const auto it = kColors.find(TextOf(*identity, "color")); it != kColors.end()) {
      container.color = std::string(it->second);
    }
    if (container.id > 0 && !container.name.empty() &&
        !std::ranges::contains(out, container.id, &SidebarContainerPlan::id)) {
      out.push_back(std::move(container));
    }
  }
  return out;
}

std::optional<base::FilePath> FirefoxSessionFile(const base::FilePath& profile) {
  for (const char* name : {"sessionstore-backups/recovery.jsonlz4", "sessionstore.jsonlz4",
                           "sessionstore-backups/previous.jsonlz4"}) {
    const base::FilePath file = profile.Append(name);
    if (base::PathExists(file) && !base::IsLink(file) && !base::DirectoryExists(file)) {
      return file;
    }
  }
  return std::nullopt;
}

OpenTabsResult ReadFirefoxTabs(const base::FilePath& profile, std::string_view key_profile) {
  const std::optional<base::FilePath> file = FirefoxSessionFile(profile);
  if (!file) {
    return OpenTabsResult();
  }
  std::string data;
  if (!base::ReadFileToStringWithMaxSize(*file, &data, kMaxSessionBytes)) {
    OpenTabsResult failed;
    failed.unreadable = true;
    return failed;
  }
  return ParseFirefoxSession(base::as_byte_span(data), key_profile);
}

}  // namespace clu
