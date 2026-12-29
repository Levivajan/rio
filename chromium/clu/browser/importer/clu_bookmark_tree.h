// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_BOOKMARK_TREE_H_
#define CLU_BROWSER_IMPORTER_CLU_BOOKMARK_TREE_H_

#include <string>
#include <string_view>
#include <vector>

#include "clu/browser/importer/clu_chrome_bookmarks.h"

// The one shape the Firefox, bookmarks-file and plist readers hand their bookmarks over in, and the rules every import
// has for them: only pages Rio opens, titles cleaned, folders past level 8 flattened into their parent, folders with no
// page in them left out, at most 10,000 items. Pure; it never recurses, however deep a hostile file nests.
namespace clu {

// The pinned folder another browser's bookmarks land in.
inline constexpr char kImportedBookmarksTitle[] = "Imported bookmarks";

struct RawBookmark {
  // Stable across runs within its source; empty makes one from its place.
  std::string id;
  // Its folder's index in the list, which comes before it; -1 for a root.
  int parent = -1;
  bool folder = false;
  std::string url;
  std::string title;
};

// Preorder nodes under one "Imported bookmarks" folder; none when there is no page to bring.
BookmarksResult BookmarksFromTree(const std::vector<RawBookmark>& raw, std::string_view key_profile);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_BOOKMARK_TREE_H_
