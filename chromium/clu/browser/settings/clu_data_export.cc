// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_data_export.h"

#include <string>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "url/gurl.h"

namespace clu {

namespace {

// One line of text: whitespace runs (newlines too) become one space, and Markdown's link and emphasis characters
// are escaped, so a junk title cannot break the list.
std::string Text(std::string_view raw) {
  const std::string line = base::CollapseWhitespaceASCII(
      std::string(raw), /*trim_sequences_with_line_breaks=*/false);
  std::string out;
  out.reserve(line.size());
  for (char c : line) {
    if (c == '\\' || c == '[' || c == ']' || c == '*' || c == '_' ||
        c == '`' || c == '<' || c == '>') {
      out.push_back('\\');
    }
    out.push_back(c);
  }
  return out;
}

// The URL as a link target, or empty for a row with no valid URL (left out). Parentheses would end the target.
std::string Target(std::string_view raw) {
  const GURL url(raw);
  if (!url.is_valid()) {
    return {};
  }
  std::string spec = url.spec();
  base::ReplaceSubstringsAfterOffset(&spec, 0, "(", "%28");
  base::ReplaceSubstringsAfterOffset(&spec, 0, ")", "%29");
  return spec;
}

void AppendRows(const CluTabTree& tree,
                const std::vector<std::string>& ids,
                int depth,
                std::string& out) {
  const std::string indent(static_cast<size_t>(depth) * 2, ' ');
  for (const std::string& id : ids) {
    const TabNode* node = tree.Get(id);
    if (!node) {
      continue;
    }
    if (node->is_folder()) {
      const std::string name = Text(node->title_override.value_or(""));
      base::StrAppend(&out, {indent, "- ", name.empty() ? kDefaultFolderName : name, "\n"});
      AppendRows(tree, tree.Children(id), depth + 1, out);
      continue;
    }
    // An anchored row exports the page it belongs to, not wherever it was browsed to.
    const std::string target = Target(node->pinned_url.value_or(node->url));
    if (target.empty()) {
      continue;
    }
    std::string title = Text(node->title_override.value_or(node->title));
    if (title.empty()) {
      title = Text(target);
    }
    base::StrAppend(&out, {indent, "- [", title, "](", target, ")\n"});
  }
}

// "### <heading>" and the list, or nothing when no row made it in.
std::string List(const CluTabTree& tree,
                 const std::vector<std::string>& ids,
                 std::string_view heading) {
  std::string rows;
  AppendRows(tree, ids, 0, rows);
  return rows.empty() ? std::string()
                      : base::StrCat({"\n", heading, "\n\n", rows});
}

void AppendTabRows(const CluTabTree& tree,
                   const std::vector<std::string>& ids,
                   const std::string& space_id,
                   std::vector<ProfileTabRow>& out) {
  for (const std::string& id : ids) {
    const TabNode* node = tree.Get(id);
    if (!node) {
      continue;
    }
    if (node->is_folder()) {
      AppendTabRows(tree, tree.Children(id), space_id, out);
      continue;
    }
    if (out.size() == kMaxProfileTabRows) {
      return;
    }
    out.push_back({.id = id,
                   .title = node->title_override.value_or(node->title),
                   .url = node->pinned_url.value_or(node->url),
                   .space_id = space_id});
  }
}

}  // namespace

std::string FavoritesMarkdown(const CluTabTree& tree,
                              std::string_view heading) {
  std::string rows;
  AppendRows(tree, tree.Favorites(), 0, rows);
  return rows.empty() ? std::string()
                      : base::StrCat({"\n## ", Text(heading), "\n\n", rows});
}

std::string SpaceMarkdown(const CluTabTree& tree,
                          std::string_view space_id,
                          std::string_view name) {
  const std::string title = Text(name);
  return base::StrCat({"\n## ", title.empty() ? "Untitled Space" : title, "\n",
                       List(tree, tree.Pinned(space_id), "### Pinned"),
                       List(tree, tree.Today(space_id), "### Today")});
}

std::vector<ProfileTabRow> ProfileTabRows(
    const CluTabTree& tree,
    const std::vector<std::string>& space_ids) {
  std::vector<ProfileTabRow> rows;
  AppendTabRows(tree, tree.Favorites(), std::string(), rows);
  for (const std::string& space_id : space_ids) {
    AppendTabRows(tree, tree.Pinned(space_id), space_id, rows);
  }
  return rows;
}

}  // namespace clu
