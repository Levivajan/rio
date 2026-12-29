// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_SESSION_FILE_H_
#define CLU_BROWSER_IMPORTER_CLU_SESSION_FILE_H_

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_import_rules.h"

// The open tabs of a Chromium-based browser's last session (its Sessions/Session_* file: "SNSS", a version, then
// commands of a 16-bit size, an id and a payload). A damaged file gives the tabs its readable commands name; an
// encrypted or foreign one gives an error. Pure but for the two functions that take a path, which block.
namespace clu {

inline constexpr size_t kMaxSessionBytes = 64 * 1024 * 1024;
// Open tabs past this count are skipped and counted.
inline constexpr size_t kMaxImportOpenTabs = 500;

struct OpenTabsResult {
  OpenTabsResult();
  OpenTabsResult(const OpenTabsResult&) = delete;
  OpenTabsResult& operator=(const OpenTabsResult&) = delete;
  OpenTabsResult(OpenTabsResult&&);
  OpenTabsResult& operator=(OpenTabsResult&&);
  ~OpenTabsResult();

  // The file is there and couldn't be read.
  bool unreadable = false;
  // Window by window in tab order; keys "<key_profile>/tab:<url>", so a second import of the same tab finds it.
  std::vector<ImportNode> tabs;
  int skipped = 0;
  std::vector<ImportSkippedItem> skipped_items;
};

// Adds a tab unless its page is there already in that container (SidebarContainerPlan::id) or the cap is reached; a page
// Rio can't open counts as skipped.
void AddOpenTab(OpenTabsResult& result,
                std::string_view key_profile,
                std::string_view url,
                std::string_view title,
                int source_container = 0);

OpenTabsResult ParseSessionFile(base::span<const uint8_t> data, std::string_view key_profile);

// The newest Session_* file of a profile (an older browser's "Current Session" else).
std::optional<base::FilePath> LastSessionFile(const base::FilePath& profile);
// A profile with no session file has no tabs and no error.
OpenTabsResult ReadOpenTabs(const base::FilePath& profile, std::string_view key_profile);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_SESSION_FILE_H_
