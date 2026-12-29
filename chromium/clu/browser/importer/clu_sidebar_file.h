// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_SIDEBAR_FILE_H_
#define CLU_BROWSER_IMPORTER_CLU_SIDEBAR_FILE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "clu/browser/theme/clu_theme_math.h"

// The sidebar-file parser: another browser's sidebar file to a plan of
// source profiles, their favorites, and spaces with pinned trees. The file is only read. In the UI this importer is
// "Sidebar file from another browser".
//
// Layout read: one of `sidebar.containers` holds `spaces`, `items` and `topAppsContainerIDs` (of several with
// `spaces`, the one with the most items; its place in the list varies), each a flat alternating
// array `[key, value, ...]` read in pairs (an odd tail is ignored). A space's `containerIDs` alternates
// `["pinned", id, "unpinned", id]`. Items link down through `childrenIds`.
//
// Mapping: one plan profile per source profile key (`default`, or `custom:<directoryBasename>`) that a space uses, in
// first-seen order (profile folders no space uses are left out). This machine is the `machineID` the first
// space's profile names; another machine's favorites containers are left out. Pinned `tab` items become pinned tabs (`title` is the user's rename, `savedTitle` the page title, else the
// host), `list` items become folders (collapsed when `isCollapsed: true` or `isExpanded: false`), and a split view's
// tabs become consecutive tabs in its place plus a split of them (`splits`). A profile's favorites are the tabs under its favorites container,
// and a space's Today tabs the tabs under its unpinned container (folders and split views there are flattened). The space emoji is kept when it is an emoji of at most 8 UTF-16 units;
// the space's window theme becomes a SpaceTheme (up to 3 colors from its background, then anywhere in it).
//
// Skip counts: `unsupported` items of any other kind (notes, welcome items) and
// unreadable spaces; `missing` child or container ids with no item; `cycles` ids already visited (a visited set
// breaks childrenIds cycles); `bad_urls` tabs whose URL isn't http(s); `over_cap` nodes past 10,000. Pure, iterative.
namespace clu {

inline constexpr char kSidebarUnsupported[] =
    "This sidebar file format isn't supported";
inline constexpr char kSidebarTooLarge[] =
    "This sidebar file is too large to import.";
inline constexpr char kSidebarUnreadable[] =
    "The sidebar file couldn’t be read.";

struct SidebarSkips {
  int unsupported = 0;
  int missing = 0;
  int cycles = 0;
  int bad_urls = 0;
  int over_cap = 0;
  // Counted when writing: favorites the profile already has, and favorites past the 12-favorite cap.
  int duplicates = 0;
  // Counted when writing: a source profile's History file that couldn't be read.
  int history_files = 0;
  // Archived tabs with no web address or past the archive's size, and an archive that couldn't be read.
  int archive = 0;

  int total() const {
    return unsupported + missing + cycles + bad_urls + over_cap + duplicates +
           history_files + archive;
  }
};

// A split view's tabs in pane order, at least 2 (a split left with one readable tab is none).
struct SidebarSplitPlan {
  SidebarSplitPlan();
  SidebarSplitPlan(const SidebarSplitPlan&);
  SidebarSplitPlan& operator=(const SidebarSplitPlan&);
  SidebarSplitPlan(SidebarSplitPlan&&);
  SidebarSplitPlan& operator=(SidebarSplitPlan&&);
  ~SidebarSplitPlan();

  // Keys "item:<id>" of tabs in `pinned` or `today`.
  std::vector<std::string> keys;
  // `layoutOrientation: "vertical"`: the panes are stacked, else side by side.
  bool stacked = false;
  // Each pane's share, summing to 1, in `keys` order; empty when the file gives none.
  std::vector<double> sizes;
  // The pane that had the focus; empty when the file doesn't say, or that pane stays behind.
  std::string focused_key;
};

struct SidebarSpacePlan {
  SidebarSpacePlan();
  SidebarSpacePlan(const SidebarSpacePlan&);
  SidebarSpacePlan& operator=(const SidebarSpacePlan&);
  SidebarSpacePlan(SidebarSpacePlan&&);
  SidebarSpacePlan& operator=(SidebarSpacePlan&&);
  ~SidebarSpacePlan();

  // "space:<id>", stable across runs.
  std::string key;
  std::string profile_key;
  // As the file has it, cleaned; empty gives Clu's default name.
  std::string name;
  std::optional<std::string> emoji;
  // Without an emoji, a symbol icon as the closest of SPACE_SYMBOLS (ClosestSpaceSymbol()).
  std::optional<std::string> symbol;
  std::optional<SpaceTheme> theme;
  // What its new tabs open in (SidebarContainerPlan::id), 0 for none.
  int source_container = 0;
  // Preorder; keys "item:<id>".
  std::vector<ImportNode> pinned;
  // Tabs only, top to bottom; keys "item:<id>".
  std::vector<ImportNode> today;
  // The split views of `pinned` and `today`.
  std::vector<SidebarSplitPlan> splits;
};

struct SidebarProfilePlan {
  SidebarProfilePlan();
  SidebarProfilePlan(const SidebarProfilePlan&);
  SidebarProfilePlan& operator=(const SidebarProfilePlan&);
  SidebarProfilePlan(SidebarProfilePlan&&);
  SidebarProfilePlan& operator=(SidebarProfilePlan&&);
  ~SidebarProfilePlan();

  // "default" or "custom:<directoryBasename>".
  std::string key;
  // Tabs only, in order.
  std::vector<ImportNode> favorites;
  // The source profile's own name (Local State's profile.info_cache), set by the import service; empty when it has
  // none.
  std::string name;
};

// A tab the other browser archived: StorableArchiveItems.json beside the sidebar file, or an entry of its spaces.
struct SidebarArchiveItem {
  // "archive:<id>", stable across runs.
  std::string key;
  // The space it was in ("space:<id>"); empty when the file doesn't say.
  std::string space_key;
  std::string url;
  std::string title;
  // Epoch ms.
  int64_t archived_at = 0;
  // Its own sweep archived it, not the user.
  bool automatic = false;

  bool operator==(const SidebarArchiveItem&) const = default;
};

// A container of the other browser that a space or a tab of the plan uses.
struct SidebarContainerPlan {
  // Its own number for it, from 1.
  int id = 0;
  std::string name;
  // One of kGroupColors, or empty for one Rio picks.
  std::string color;

  bool operator==(const SidebarContainerPlan&) const = default;
};

struct SidebarPlan {
  SidebarPlan();
  SidebarPlan(const SidebarPlan&) = delete;
  SidebarPlan& operator=(const SidebarPlan&) = delete;
  SidebarPlan(SidebarPlan&&);
  SidebarPlan& operator=(SidebarPlan&&);
  ~SidebarPlan();

  // Set when the file is not a supported sidebar file; nothing else is then.
  std::optional<std::string> error;
  std::vector<SidebarProfilePlan> profiles;
  std::vector<SidebarSpacePlan> spaces;
  SidebarSkips skipped;
  std::vector<ImportSkippedItem> skipped_items;
  // Only from a browser that keeps its archive with its spaces (clu_space_files.h), in the file's order.
  std::vector<SidebarArchiveItem> archive;
  std::vector<SidebarContainerPlan> containers;
};

// The spaces the user picked (keys of SidebarSpacePlan), and the profiles those use: the rest leaves the plan, with
// what was counted for the whole file kept as it is.
void KeepSpaces(SidebarPlan& plan, const std::vector<std::string>& keys);

struct SidebarArchive {
  SidebarArchive();
  SidebarArchive(const SidebarArchive&) = delete;
  SidebarArchive& operator=(const SidebarArchive&) = delete;
  SidebarArchive(SidebarArchive&&);
  SidebarArchive& operator=(SidebarArchive&&);
  ~SidebarArchive();

  bool unreadable = false;
  // Newest first.
  std::vector<SidebarArchiveItem> items;
  int skipped = 0;
  std::vector<ImportSkippedItem> skipped_items;
};
// The shares of a split's panes out of the file's width factors, which can leave a pane out; empty when they say
// nothing usable.
std::vector<double> PaneSizes(const std::vector<std::string>& keys, const std::map<std::string, double>& factors);

// What Rio also has a setting for, out of the source's own: how long a Today tab stays before it archives, how wide its
// sidebar is, and whether its toolbar shows full addresses. nullopt for one it never stored, or that Rio has no value for.
struct SidebarSettings {
  // One of Rio's own choices: 12, 24, 168 or 720.
  std::optional<int> archive_after_hours;
  std::optional<int> sidebar_width;
  std::optional<bool> full_url;

  bool operator==(const SidebarSettings&) const = default;
};
// `preferences` is the source's preferences plist (binary or XML), `windows` its StorableWindows.json; either may be
// empty or junk.
SidebarSettings ParseSidebarSettings(base::span<const uint8_t> preferences, std::string_view windows);
// The archive time and the toolbar switch in the plist (clu_browser_plist_mac.mm).
void ReadSidebarPreferences(base::span<const uint8_t> plist, SidebarSettings& settings);
// "twelveHours", "sevenDays" and so on; longer than Rio's longest is the longest. nullopt for an unknown name.
std::optional<int> ArchiveHoursFromName(std::string_view name);

// Tabs archived in the `max_age_ms` before `now_ms` (Rio's archive keeps no older one), at most `max_items`. Older ones
// are left out without counting: Rio would drop them at once.
SidebarArchive ParseSidebarArchive(std::string_view text, int64_t now_ms, int64_t max_age_ms, size_t max_items);

// Newest first, without those older than that, and at most `max_items`; the ones past it are counted and named.
void LimitArchive(std::vector<SidebarArchiveItem>& items,
                  int64_t now_ms,
                  int64_t max_age_ms,
                  size_t max_items,
                  int& skipped,
                  std::vector<ImportSkippedItem>& skipped_items);

SidebarPlan ParseSidebarFile(std::string_view text);

// Channels 0 to 255 as the hue and saturation a space theme keeps; nullopt for a number that isn't one.
std::optional<ThemeColor> ThemeColorFromRgb(double red, double green, double blue);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_SIDEBAR_FILE_H_
