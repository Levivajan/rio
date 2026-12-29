// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_IMPORT_RULES_H_
#define CLU_BROWSER_IMPORTER_CLU_IMPORT_RULES_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/values.h"

// Rules every importer shares. Pure.
namespace clu {

// Caps: 10,000 bookmarks or sidebar nodes per run, 50,000 history URLs, a 64 MB Bookmarks file, a 50 MB sidebar
// file, 8 MB of Local State, URLs of 8,192 characters, titles of 1,024.
inline constexpr size_t kMaxImportItems = 10'000;
inline constexpr size_t kMaxImportHistory = 50'000;
inline constexpr size_t kMaxBookmarksBytes = 64 * 1024 * 1024;
inline constexpr size_t kMaxSidebarBytes = 50 * 1024 * 1024;
inline constexpr size_t kMaxLocalStateBytes = 8 * 1024 * 1024;
inline constexpr size_t kMaxImportUrl = 8192;
inline constexpr size_t kMaxImportTitle = 1024;
// JSON nesting the readers accept; a deeper file is refused as damaged (base::JSONReader's own limit is 200).
inline constexpr size_t kMaxImportJsonDepth = 200;
// A folder at level 8 (the top "Imported from Chrome" folder is 1) holds tabs but no folder (kMaxFolderDepth).
inline constexpr int kMaxImportFolderDepth = 8;

// A URL an import keeps: http or https, at most 8,192 characters, in its canonical form; else nullopt.
std::optional<std::string> ImportUrl(const base::Value* raw);
std::optional<std::string> ImportUrl(std::string_view raw);
// Control and format characters become spaces, runs of white space collapse, trimmed, at most 1,024 UTF-16 units
// without splitting a surrogate pair; "" when nothing is left or `raw` is not a string.
std::string ImportTitle(const base::Value* raw);
std::string ImportTitle(std::string_view raw);
// An item an import left out, for the summary's list: its title (else its address) and why. Never a password or a value.
enum class ImportSkipReason {
  // Not a web page.
  kAddress,
  // Past a cap.
  kLimit,
  // A kind of item Rio has no place for.
  kKind,
  // A file or a row that couldn't be read.
  kUnreadable,
};
struct ImportSkippedItem {
  std::string title;
  ImportSkipReason reason = ImportSkipReason::kAddress;

  bool operator==(const ImportSkippedItem&) const = default;
};
// The list stops here; the counts go on.
inline constexpr size_t kMaxSkippedItems = 200;
// The contract's name: "address", "limit", "kind" or "unreadable".
std::string_view ImportSkipReasonName(ImportSkipReason reason);
// `title` cleaned; when nothing is left, `fallback` cut to a row's worth. Nothing is added past the cap or with neither.
void AddSkippedItem(std::vector<ImportSkippedItem>& items,
                    std::string_view title,
                    std::string_view fallback,
                    ImportSkipReason reason);
void AppendSkippedItems(std::vector<ImportSkippedItem>& items, std::vector<ImportSkippedItem> more);

// "Imported" or "Imported <digits>": the profile names a broken earlier sidebar import gave.
bool IsBrokenImportName(std::string_view name);
// The URL's host, or the URL itself when it has none.
std::string ImportHost(std::string_view url);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_IMPORT_RULES_H_
