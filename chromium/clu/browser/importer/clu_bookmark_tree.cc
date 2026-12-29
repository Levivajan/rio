// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_bookmark_tree.h"

#include <optional>
#include <utility>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "clu/browser/importer/clu_import_rules.h"

namespace clu {

BookmarksResult BookmarksFromTree(const std::vector<RawBookmark>& raw, std::string_view key_profile) {
  BookmarksResult result;
  // The page of each bookmark that comes over, and the folders with one of them somewhere below.
  std::vector<std::optional<std::string>> urls(raw.size());
  std::vector<bool> used(raw.size(), false);
  size_t pages = 0;
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i].folder) {
      continue;
    }
    urls[i] = ImportUrl(raw[i].url);
    if (!urls[i] || pages >= kMaxImportItems) {
      AddSkippedItem(result.skipped_items, raw[i].title, raw[i].url,
                     urls[i] ? ImportSkipReason::kLimit : ImportSkipReason::kAddress);
      urls[i].reset();
      ++result.skipped;
      continue;
    }
    ++pages;
    // A parent that is not an earlier folder is a root, so a loop can't form.
    for (int at = raw[i].parent, below = static_cast<int>(i); at >= 0 && at < below && !used[at];
         below = at, at = raw[at].parent) {
      used[at] = true;
    }
  }
  if (pages == 0) {
    return result;
  }

  auto scope = [&](std::string_view key) { return base::StrCat({key_profile, "/", key}); };
  ImportNode top;
  top.key = scope("root");
  top.folder = true;
  top.title = kImportedBookmarksTitle;
  const std::string top_key = top.key;
  result.nodes.push_back(std::move(top));

  // Where each folder's children go: its own node, or its parent's when it was flattened.
  struct Place {
    std::string key;
    int depth = 1;
  };
  std::vector<Place> places(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) {
    const RawBookmark& r = raw[i];
    const bool rooted = r.parent < 0 || r.parent >= static_cast<int>(i) || !raw[r.parent].folder;
    const Place into = rooted ? Place{.key = top_key} : places[r.parent];
    const std::string key =
        scope(r.id.empty() ? base::StrCat({"at:", base::NumberToString(i)}) : base::StrCat({"guid:", r.id}));
    if (r.folder) {
      places[i] = into;
      if (!used[i] || into.depth >= kMaxImportFolderDepth || result.nodes.size() > kMaxImportItems) {
        continue;
      }
      ImportNode folder;
      folder.key = key;
      folder.parent_key = into.key;
      folder.folder = true;
      folder.title = ImportTitle(r.title);
      if (folder.title.empty()) {
        folder.title = kUntitledFolderTitle;
      }
      places[i] = Place{.key = key, .depth = into.depth + 1};
      ++result.folders;
      result.nodes.push_back(std::move(folder));
      continue;
    }
    if (!urls[i]) {
      continue;
    }
    if (result.nodes.size() > kMaxImportItems) {
      ++result.skipped;
      continue;
    }
    ImportNode tab;
    tab.key = key;
    tab.parent_key = into.key;
    tab.url = *urls[i];
    tab.title = ImportTitle(r.title);
    if (tab.title.empty()) {
      tab.title = ImportHost(tab.url);
    }
    ++result.bookmarks;
    result.nodes.push_back(std::move(tab));
  }
  return result;
}

}  // namespace clu
