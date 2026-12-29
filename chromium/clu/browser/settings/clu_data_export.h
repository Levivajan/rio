// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SETTINGS_CLU_DATA_EXPORT_H_
#define CLU_BROWSER_SETTINGS_CLU_DATA_EXPORT_H_

#include <string>
#include <string_view>
#include <vector>

// Advanced's Export Data: the sidebar as a Markdown file of links: a section per space with its pinned tabs (folders
// as nested lists) and its Today tabs, and each profile's favorites before its first space. Pure text over a
// profile's tab tree, so clu_unittests covers it; the settings handler loads the profiles and writes the file.
namespace clu {

class CluTabTree;

// The file's name in Downloads ("Rio Data Export (1).md" when it exists) and its first line.
inline constexpr char kDataExportFileName[] = "Rio Data Export.md";
inline constexpr char kDataExportTitle[] = "# Rio Data Export\n";

// "## <heading>" and a list of the tree's favorites; empty when it has none.
std::string FavoritesMarkdown(const CluTabTree& tree, std::string_view heading);
// "## <name>" (or "## Untitled Space") with "### Pinned" and "### Today" lists; a list without rows is left out.
std::string SpaceMarkdown(const CluTabTree& tree,
                          std::string_view space_id,
                          std::string_view name);

// A row of Settings > Shortcuts for a profile the window doesn't show: a favorite, or a pinned tab of `space_id`.
struct ProfileTabRow {
  std::string id;
  std::string title;
  std::string url;
  std::string space_id;
};
inline constexpr size_t kMaxProfileTabRows = 1000;

// The tree's favorites, then the pinned tabs of `space_ids` in that order, folders opened. Titles and URLs are as the
// sidebar shows them; the first kMaxProfileTabRows.
std::vector<ProfileTabRow> ProfileTabRows(
    const CluTabTree& tree,
    const std::vector<std::string>& space_ids);

}  // namespace clu

#endif  // CLU_BROWSER_SETTINGS_CLU_DATA_EXPORT_H_
