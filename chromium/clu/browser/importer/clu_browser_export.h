// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_BROWSER_EXPORT_H_
#define CLU_BROWSER_IMPORTER_CLU_BROWSER_EXPORT_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "clu/browser/importer/clu_arc_secrets.h"
#include "clu/browser/importer/clu_bookmark_tree.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_chrome_history.h"

// What a browser exports itself, from a file or folder the user picked: a bookmarks .html file (every browser writes
// one), or macOS's own browser's export, a .zip or the folder it unpacks to with Bookmarks.html, History.json and
// Passwords.csv; and that browser's Bookmarks.plist and History.db, which macOS lets Rio read once it has Full Disk
// Access. A zip is read in memory, its three files only, so no password lands on disk. Blocking.
namespace clu {

inline constexpr char kExportUnreadable[] = "The file couldn’t be read.";
inline constexpr char kExportUnsupported[] =
    "There is nothing to import there. Choose a bookmarks .html file, or the .zip file or folder a browser exported.";
inline constexpr size_t kMaxExportFileBytes = 64 * 1024 * 1024;

struct BrowserExport {
  BrowserExport();
  BrowserExport(const BrowserExport&) = delete;
  BrowserExport& operator=(const BrowserExport&) = delete;
  BrowserExport(BrowserExport&&);
  BrowserExport& operator=(BrowserExport&&);
  ~BrowserExport();

  std::optional<std::string> error;
  BookmarksResult bookmarks;
  HistoryReadResult history;
  std::vector<SidebarLogin> logins;
  // Password rows with no web address or no password.
  int bad_logins = 0;
};

BrowserExport ReadBrowserExport(const base::FilePath& picked, std::string_view key_profile, int64_t now_ms);

// The Netscape bookmark file format: <H3> names a folder whose <DL> follows, <A HREF> is a page.
std::vector<RawBookmark> ParseBookmarksHtml(std::string_view html);
// {"history": [{"url", "title", "visit_count", "time_usec"}]}: the last 90 days, one row per page, newest first.
HistoryReadResult ParseHistoryJson(std::string_view json, int64_t now_ms);
// A CSV (RFC 4180) with url, username and password columns, found by name.
std::vector<SidebarLogin> ParsePasswordsCsv(std::string_view csv, int64_t now_ms, int* bad);
// Bookmarks.plist, binary or XML; nullopt when it isn't one.
std::optional<std::vector<RawBookmark>> ParseBookmarksPlist(base::span<const uint8_t> plist);

// <root>/Library/Safari.
base::FilePath SystemBrowserDir(const base::FilePath& root);
enum class SystemBrowserAccess { kNone, kReadable, kDenied };
// Whether its Bookmarks.plist opens. macOS refuses without a prompt until Rio has Full Disk Access.
SystemBrowserAccess CheckSystemBrowser(const base::FilePath& root);
// System Settings at Privacy & Security, Full Disk Access.
void OpenFullDiskAccessSettings();
BookmarksResult ReadSystemBrowserBookmarks(const base::FilePath& dir, std::string_view key_profile);
HistoryReadResult ReadSystemBrowserHistory(const base::FilePath& dir,
                                           int64_t now_ms,
                                           const base::FilePath& temp_root);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_BROWSER_EXPORT_H_
