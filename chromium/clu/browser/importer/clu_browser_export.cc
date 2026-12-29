// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_browser_export.h"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "crypto/hash.h"
#include "sql/database.h"
#include "sql/statement.h"
#include "third_party/boringssl/src/include/openssl/mem.h"
#include "third_party/zlib/google/zip_reader.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr int64_t kDayMs = 24 * 60 * 60 * 1000;
// Milliseconds between 1970-01-01 and 2001-01-01, the system browser's epoch.
constexpr int64_t kAppleEpochDeltaMs = 978'307'200'000;
// Entries a picked .zip may have before the search for the three files stops.
constexpr int kMaxZipEntries = 10'000;

void Wipe(std::string& text) {
  OPENSSL_cleanse(text.data(), text.size());
  text.clear();
}

// The files an export holds, as read.
struct ExportFiles {
  ExportFiles() = default;
  ExportFiles(const ExportFiles&) = delete;
  ExportFiles& operator=(const ExportFiles&) = delete;
  ~ExportFiles() { Wipe(passwords); }

  std::string bookmarks;
  std::string history;
  std::string passwords;
};

// Where a file of an export goes by its name, whatever folder it is in; null for the rest (cards, extensions).
std::string* SlotOf(ExportFiles& files, const base::FilePath& name) {
  const std::string base = base::ToLowerASCII(name.BaseName().value());
  std::string* slot = base == "bookmarks.html"  ? &files.bookmarks
                      : base == "history.json"  ? &files.history
                      : base == "passwords.csv" ? &files.passwords
                                                : nullptr;
  return slot && slot->empty() ? slot : nullptr;
}

bool ReadZip(const base::FilePath& path, ExportFiles& files) {
  zip::ZipReader reader;
  if (!reader.Open(path)) {
    return false;
  }
  int seen = 0;
  while (const zip::ZipReader::Entry* entry = reader.Next()) {
    if (++seen > kMaxZipEntries) {
      break;
    }
    std::string* slot = entry->is_directory || entry->is_encrypted ? nullptr : SlotOf(files, entry->path);
    if (slot && !reader.ExtractCurrentEntryToString(kMaxExportFileBytes, slot)) {
      Wipe(*slot);
    }
  }
  return reader.ok() || seen > kMaxZipEntries;
}

void ReadFolder(const base::FilePath& path, ExportFiles& files) {
  for (const char* name : {"Bookmarks.html", "History.json", "Passwords.csv"}) {
    const base::FilePath file = path.Append(name);
    std::string* slot = SlotOf(files, file);
    if (slot && base::PathExists(file) && !base::IsLink(file) &&
        !base::ReadFileToStringWithMaxSize(file, slot, kMaxExportFileBytes)) {
      Wipe(*slot);
    }
  }
}

// An attribute of a tag ("A HREF=\"...\" ADD_DATE=\"...\""), by its lower-case name; empty when it has none.
std::string_view Attribute(std::string_view tag, std::string_view name) {
  size_t at = tag.find_first_of(" \t\r\n");
  while (at != std::string_view::npos) {
    at = tag.find_first_not_of(" \t\r\n/", at);
    if (at == std::string_view::npos) {
      break;
    }
    const size_t end = std::min(tag.find_first_of("= \t\r\n", at), tag.size());
    const std::string_view key = tag.substr(at, end - at);
    size_t next = tag.find_first_not_of(" \t\r\n", end);
    if (next == std::string_view::npos || tag[next] != '=') {
      at = next == end && next != std::string_view::npos ? next + 1 : next;
      continue;
    }
    next = tag.find_first_not_of(" \t\r\n", next + 1);
    if (next == std::string_view::npos) {
      break;
    }
    std::string_view value;
    if (tag[next] == '"' || tag[next] == '\'') {
      const size_t close = std::min(tag.find(tag[next], next + 1), tag.size());
      value = tag.substr(next + 1, close - next - 1);
      at = close < tag.size() ? close + 1 : std::string_view::npos;
    } else {
      const size_t close = tag.find_first_of(" \t\r\n", next);
      value = tag.substr(next, close == std::string_view::npos ? close : close - next);
      at = close;
    }
    if (base::EqualsCaseInsensitiveASCII(key, name)) {
      return value;
    }
  }
  return std::string_view();
}

std::string HtmlText(std::string_view raw) {
  return base::UTF16ToUTF8(base::UnescapeForHTML(base::UTF8ToUTF16(raw)));
}

// The end of the tag that starts at `open`; a '>' inside a quoted attribute isn't it.
size_t TagEnd(std::string_view html, size_t open) {
  char quote = 0;
  for (size_t i = open + 1; i < html.size(); ++i) {
    const char c = html[i];
    if (quote) {
      quote = c == quote ? 0 : quote;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '>') {
      return i;
    }
  }
  return std::string_view::npos;
}

// Keeps the newest `kMaxImportHistory` rows, one per page.
void FinishHistory(std::map<std::string, ImportedVisit> pages, HistoryReadResult& result) {
  for (auto& [url, row] : pages) {
    result.rows.push_back(std::move(row));
  }
  std::ranges::stable_sort(result.rows, std::ranges::greater(), &ImportedVisit::last_visit_at);
  if (result.rows.size() > kMaxImportHistory) {
    result.skipped += static_cast<int>(result.rows.size() - kMaxImportHistory);
    result.rows.resize(kMaxImportHistory);
  }
}

void AddVisit(std::map<std::string, ImportedVisit>& pages,
              const std::string& url,
              const std::string& title,
              int count,
              int64_t at) {
  ImportedVisit& row = pages[url];
  row.visit_count = std::min(1'000'000, (row.url.empty() ? 0 : row.visit_count) + std::max(1, count));
  if (row.url.empty() || at > row.last_visit_at) {
    row.last_visit_at = at;
    row.title = title.empty() ? row.title : title;
  }
  row.url = url;
}

// The file gives its bookmarks no id: each gets one from its folder's and its own title or address (a repeat in one
// folder counts up), so another import of the same file, or of a later one, finds what it already brought.
void NameByPlace(std::vector<RawBookmark>& raw) {
  std::map<std::string, int> seen;
  for (RawBookmark& r : raw) {
    const std::string place =
        base::StrCat({r.parent < 0 ? std::string() : raw[r.parent].id, r.folder ? "/" : "|", r.folder ? r.title : r.url});
    const int repeat = seen[place]++;
    const auto hash = crypto::hash::Sha256(repeat ? base::StrCat({place, "#", base::NumberToString(repeat)}) : place);
    r.id = base::HexEncodeLower(base::span(hash).first<16>());
  }
}

// The rows of a CSV: quoted fields may hold commas, quotes (doubled) and line breaks.
std::vector<std::vector<std::string>> CsvRows(std::string_view csv, size_t max_rows) {
  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> row;
  std::string field;
  bool quoted = false;
  auto end_row = [&] {
    row.push_back(std::move(field));
    field.clear();
    if (row.size() > 1 || !row[0].empty()) {
      rows.push_back(std::move(row));
    }
    row.clear();
  };
  for (size_t i = 0; i < csv.size() && rows.size() < max_rows; ++i) {
    const char c = csv[i];
    if (quoted) {
      if (c != '"') {
        field += c;
      } else if (i + 1 < csv.size() && csv[i + 1] == '"') {
        field += '"';
        ++i;
      } else {
        quoted = false;
      }
    } else if (c == '"' && field.empty()) {
      quoted = true;
    } else if (c == ',') {
      row.push_back(std::move(field));
      field.clear();
    } else if (c == '\n') {
      end_row();
    } else if (c != '\r') {
      field += c;
    }
  }
  if (rows.size() < max_rows && (!field.empty() || !row.empty())) {
    end_row();
  }
  Wipe(field);
  return rows;
}

}  // namespace

BrowserExport::BrowserExport() = default;
BrowserExport::BrowserExport(BrowserExport&&) = default;
BrowserExport& BrowserExport::operator=(BrowserExport&&) = default;
BrowserExport::~BrowserExport() = default;

std::vector<RawBookmark> ParseBookmarksHtml(std::string_view html) {
  std::vector<RawBookmark> out;
  // The folder each open <DL> lists, and the folder the next <DL> belongs to.
  std::vector<int> open;
  int next = -1;
  auto text_until = [&](size_t from, std::string_view close) {
    size_t at = from;
    while ((at = html.find("</", at)) != std::string_view::npos) {
      if (base::EqualsCaseInsensitiveASCII(html.substr(at + 2, close.size()), close)) {
        break;
      }
      at += 2;
    }
    return html.substr(from, at == std::string_view::npos ? at : at - from);
  };
  size_t at = 0;
  // Past four times the item cap nothing more would come over.
  while ((at = html.find('<', at)) != std::string_view::npos && out.size() < kMaxImportItems * 4) {
    if (html.substr(at).starts_with("<!--")) {
      const size_t end = html.find("-->", at);
      if (end == std::string_view::npos) {
        break;
      }
      at = end + 3;
      continue;
    }
    const size_t end = TagEnd(html, at);
    if (end == std::string_view::npos) {
      break;
    }
    const std::string_view tag = html.substr(at + 1, end - at - 1);
    const std::string name = base::ToLowerASCII(tag.substr(0, tag.find_first_of(" \t\r\n")));
    at = end + 1;
    const int parent = open.empty() ? -1 : open.back();
    if (name == "dl") {
      open.push_back(next >= 0 ? next : parent);
      next = -1;
    } else if (name == "/dl") {
      if (!open.empty()) {
        open.pop_back();
      }
      next = -1;
    } else if (name == "h3") {
      const std::string_view title = text_until(at, "h3");
      out.push_back({.parent = parent, .folder = true, .title = HtmlText(title)});
      next = static_cast<int>(out.size()) - 1;
      at += title.size();
    } else if (name == "a") {
      const std::string_view href = Attribute(tag, "href");
      const std::string_view title = text_until(at, "a");
      at += title.size();
      if (!href.empty()) {
        out.push_back({.parent = parent, .url = HtmlText(href), .title = HtmlText(title)});
      }
    }
  }
  return out;
}

HistoryReadResult ParseHistoryJson(std::string_view json, int64_t now_ms) {
  HistoryReadResult result;
  const std::optional<base::Value> data = base::JSONReader::Read(json, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::ListValue* list = data && data->is_dict() ? data->GetDict().FindList("history") : nullptr;
  if (!list) {
    result.error = kHistoryUnreadable;
    return result;
  }
  std::map<std::string, ImportedVisit> pages;
  for (const base::Value& value : *list) {
    const base::DictValue* item = value.GetIfDict();
    const std::optional<double> us = item ? item->FindDouble("time_usec") : std::nullopt;
    const std::optional<std::string> url = item ? ImportUrl(item->Find("url")) : std::nullopt;
    if (!url || !us || !(*us > 0 && *us < 9e15)) {
      ++result.skipped;
      continue;
    }
    const int64_t at = static_cast<int64_t>(*us / 1000);
    if (at < now_ms - kImportHistoryDays * kDayMs || at > now_ms) {
      continue;
    }
    AddVisit(pages, *url, ImportTitle(item->Find("title")), item->FindInt("visit_count").value_or(1), at);
  }
  FinishHistory(std::move(pages), result);
  return result;
}

std::vector<SidebarLogin> ParsePasswordsCsv(std::string_view csv, int64_t now_ms, int* bad) {
  std::vector<SidebarLogin> out;
  if (csv.starts_with("\xEF\xBB\xBF")) {
    csv.remove_prefix(3);
  }
  std::vector<std::vector<std::string>> rows = CsvRows(csv, kMaxSidebarLogins + 1);
  if (rows.empty()) {
    return out;
  }
  int url_at = -1;
  int user_at = -1;
  int password_at = -1;
  for (size_t i = 0; i < rows[0].size(); ++i) {
    const std::string name = base::ToLowerASCII(base::TrimWhitespaceASCII(rows[0][i], base::TRIM_ALL));
    int* at = name == "url" || name == "website" || name == "origin" ? &url_at
              : name == "username" || name == "user name"            ? &user_at
              : name == "password"                                   ? &password_at
                                                                     : nullptr;
    if (at && *at < 0) {
      *at = static_cast<int>(i);
    }
  }
  for (size_t r = 1; r < rows.size(); ++r) {
    std::vector<std::string>& row = rows[r];
    const auto cell = [&](int at) { return at >= 0 && static_cast<size_t>(at) < row.size() ? row[at] : std::string(); };
    const GURL url(cell(url_at));
    std::string password = cell(password_at);
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || password.empty()) {
      ++*bad;
    } else {
      SidebarLogin login;
      GURL::Replacements strip;
      strip.ClearUsername();
      strip.ClearPassword();
      strip.ClearRef();
      strip.ClearQuery();
      login.origin_url = url.ReplaceComponents(strip).spec();
      login.signon_realm = url.DeprecatedGetOriginAsURL().spec();
      login.username = cell(user_at);
      login.password = password;
      login.date_created = ToChromeTime(now_ms);
      out.push_back(std::move(login));
    }
    Wipe(password);
    for (std::string& field : row) {
      Wipe(field);
    }
  }
  return out;
}

BrowserExport ReadBrowserExport(const base::FilePath& picked, std::string_view key_profile, int64_t now_ms) {
  BrowserExport out;
  ExportFiles files;
  base::File::Info info;
  if (!base::GetFileInfo(picked, &info)) {
    out.error = kExportUnreadable;
    return out;
  }
  if (info.is_directory) {
    ReadFolder(picked, files);
  } else if (picked.MatchesExtension(".html") || picked.MatchesExtension(".htm")) {
    if (!base::ReadFileToStringWithMaxSize(picked, &files.bookmarks, kMaxExportFileBytes)) {
      out.error = kExportUnreadable;
      return out;
    }
  } else if (!picked.MatchesExtension(".zip")) {
    out.error = kExportUnsupported;
    return out;
  } else if (!ReadZip(picked, files)) {
    out.error = kExportUnreadable;
    return out;
  }
  if (files.bookmarks.empty() && files.history.empty() && files.passwords.empty()) {
    out.error = kExportUnsupported;
    return out;
  }
  if (!files.bookmarks.empty()) {
    std::vector<RawBookmark> raw = ParseBookmarksHtml(files.bookmarks);
    NameByPlace(raw);
    out.bookmarks = BookmarksFromTree(raw, key_profile);
  }
  if (!files.history.empty()) {
    out.history = ParseHistoryJson(files.history, now_ms);
  }
  if (!files.passwords.empty()) {
    out.logins = ParsePasswordsCsv(files.passwords, now_ms, &out.bad_logins);
  }
  return out;
}

base::FilePath SystemBrowserDir(const base::FilePath& root) {
  return root.empty() ? root : root.Append("Library/Safari");
}

SystemBrowserAccess CheckSystemBrowser(const base::FilePath& root) {
  if (root.empty()) {
    return SystemBrowserAccess::kNone;
  }
  const base::File file(SystemBrowserDir(root).Append("Bookmarks.plist"),
                        base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (file.IsValid()) {
    return SystemBrowserAccess::kReadable;
  }
  return file.error_details() == base::File::FILE_ERROR_ACCESS_DENIED ? SystemBrowserAccess::kDenied
                                                                       : SystemBrowserAccess::kNone;
}

BookmarksResult ReadSystemBrowserBookmarks(const base::FilePath& dir, std::string_view key_profile) {
  std::string data;
  std::optional<std::vector<RawBookmark>> raw;
  if (base::ReadFileToStringWithMaxSize(dir.Append("Bookmarks.plist"), &data, kMaxExportFileBytes)) {
    raw = ParseBookmarksPlist(base::as_byte_span(data));
  }
  if (!raw) {
    BookmarksResult failed;
    failed.error = kBookmarksDamaged;
    return failed;
  }
  return BookmarksFromTree(*raw, key_profile);
}

HistoryReadResult ReadSystemBrowserHistory(const base::FilePath& dir,
                                           int64_t now_ms,
                                           const base::FilePath& temp_root) {
  HistoryReadResult result;
  result.error = kHistoryUnreadable;
  const base::FilePath file = dir.Append("History.db");
  base::ScopedTempDir temp;
  if (temp_root.empty() || !base::PathExists(file) || base::IsLink(file) || !base::CreateDirectory(temp_root) ||
      !temp.CreateUniqueTempDirUnderPath(temp_root)) {
    return result;
  }
  const base::FilePath copy = temp.GetPath().Append("History.db");
  sql::Database db(sql::Database::Tag("CluModel"));
  // A damaged file makes statements fail; without a callback a debug build would stop there.
  db.set_error_callback(base::BindRepeating([](int, sql::Statement*) {}));
  if (!CopyImportDatabase(file, copy) || !db.Open(copy)) {
    return result;
  }
  // visit_time counts seconds from 2001.
  sql::Statement s(db.GetUniqueStatement(
      "SELECT i.url, v.title, i.visit_count, MAX(v.visit_time) AS at FROM history_visits v "
      "JOIN history_items i ON v.history_item = i.id WHERE v.visit_time >= ? AND v.visit_time <= ? "
      "GROUP BY i.id ORDER BY at DESC LIMIT ?"));
  if (!s.is_valid()) {
    return result;
  }
  s.BindDouble(0, (now_ms - kImportHistoryDays * kDayMs - kAppleEpochDeltaMs) / 1000.0);
  s.BindDouble(1, (now_ms - kAppleEpochDeltaMs) / 1000.0);
  s.BindInt64(2, static_cast<int64_t>(kMaxImportHistory));
  std::map<std::string, ImportedVisit> pages;
  while (s.Step()) {
    const std::optional<std::string> url = ImportUrl(s.ColumnString(0));
    if (!url) {
      ++result.skipped;
      continue;
    }
    AddVisit(pages, *url, ImportTitle(s.ColumnString(1)),
             static_cast<int>(std::clamp<int64_t>(s.ColumnInt64(2), 1, 1'000'000)),
             static_cast<int64_t>(s.ColumnDouble(3) * 1000) + kAppleEpochDeltaMs);
  }
  if (!s.Succeeded()) {
    result.skipped = 0;
    return result;
  }
  result.error.reset();
  FinishHistory(std::move(pages), result);
  return result;
}

}  // namespace clu
