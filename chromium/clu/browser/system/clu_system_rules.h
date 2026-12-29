// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SYSTEM_CLU_SYSTEM_RULES_H_
#define CLU_BROWSER_SYSTEM_CLU_SYSTEM_RULES_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"
#include "url/gurl.h"

// The macOS features' pure rules: what Spotlight indexes, how a Spotlight result, a
// Services request or a Dock drop finds its URL and space, the menu bar extra's items, the Shortcuts actions'
// Tidy order and the Focus filter. No Chromium state, so clu_unittests covers all of it.
namespace clu::system {

// ---- Spotlight (beta.spotlight) ---------------------------------------------------------------------------------

enum class SpotlightKind { kPinned, kOpen, kHistory };

struct SpotlightRow {
  std::string url;
  std::string title;
};

struct SpotlightHistoryRow {
  std::string url;
  std::string title;
  base::Time last_visit;
};

// One space's rows: its pinned tabs, its open (Today) tabs and the history of its profile.
struct SpotlightSpace {
  SpotlightSpace();
  SpotlightSpace(const SpotlightSpace&);
  SpotlightSpace& operator=(const SpotlightSpace&);
  ~SpotlightSpace();

  std::string id;
  std::string name;
  std::vector<SpotlightRow> pinned;
  std::vector<SpotlightRow> open;
  std::vector<SpotlightHistoryRow> history;
};

struct SpotlightItem {
  std::string id;
  std::string domain;
  SpotlightKind kind = SpotlightKind::kOpen;
  std::string url;
  std::string title;
  // "Work · Pinned", "Work · Today" (an open Today tab), "Work · Visited today", "Work · Yesterday", "Work · History".
  std::string description;
};

inline constexpr base::TimeDelta kSpotlightHistoryWindow = base::Days(30);
// A pinned or open item's expiry, renewed by every refresh, so an item a run left behind ages out.
inline constexpr base::TimeDelta kSpotlightRowExpiry = base::Days(3);
inline constexpr size_t kSpotlightMaxPerSpace = 600;
inline constexpr size_t kSpotlightMaxHistoryPerSpace = 400;
inline constexpr size_t kSpotlightMaxTitle = 300;
inline constexpr size_t kSpotlightMaxUrl = 2048;

// "rio.space.<space id>", one Spotlight domain per space, so a deleted space's items go with its domain.
std::string SpotlightDomain(std::string_view space_id);
// "<space id>|<url>": the item's unique identifier. Spotlight hands it back when the user opens the result.
std::string SpotlightItemId(std::string_view space_id, std::string_view url);

struct SpotlightTarget {
  std::string space_id;
  GURL url;
};
// The space and URL of a Spotlight result; nullopt for junk (no separator, an empty or odd space id, a URL that is
// not http or https).
std::optional<SpotlightTarget> ParseSpotlightItemId(std::string_view id);

// Every item to index: per space, pinned first, then open tabs, then history of the last 30 days (newest first), one
// item per URL within a space, web URLs only, titles cut to 300 bytes (the host stands in for an empty title), at
// most 600 items per space of which at most 400 history.
std::vector<SpotlightItem> BuildSpotlightItems(const std::vector<SpotlightSpace>& spaces, base::Time now);

// What changed since the last index: identifiers to delete (indexed before, not now).
std::vector<std::string> StaleSpotlightIds(const std::set<std::string>& before,
                                           const std::vector<SpotlightItem>& now);

// ---- Services and Dock drops (beta.shareToRio) ------------------------------------------------------------------

inline constexpr size_t kMaxServiceText = 8 * 1024;
inline constexpr char kDockBundleId[] = "com.apple.dock";

// The first http or https URL in the text a Services request sends: the whole text when it is one (scheme added to
// "example.com/path"), else the first whitespace-separated word that is one. Nullopt for text past 8 KB, text with no
// URL, and any other scheme (file:, javascript:, data:).
std::optional<GURL> FirstWebUrlInText(std::string_view text);
// A dropped or opened URL Rio takes: http or https with a host.
bool IsOpenableWebUrl(const GURL& url);
// The Apple event came from the Dock (a link dropped on the Dock icon).
bool IsDockSender(std::string_view sender_bundle_id);

// ---- the menu bar extra (beta.menuBarExtra) ---------------------------------------------------------------------

enum class MenuBarAction { kNone, kShowPlaying, kNewTab, kOpenRio };

struct MenuBarItem {
  MenuBarItem();
  MenuBarItem(std::string title, MenuBarAction action, bool enabled = true, bool separator = false);
  MenuBarItem(const MenuBarItem&);
  MenuBarItem& operator=(const MenuBarItem&);
  ~MenuBarItem();

  std::string title;
  MenuBarAction action = MenuBarAction::kNone;
  bool enabled = true;
  bool separator = false;
  // kNewTab: the space the tab opens in.
  std::string space_id;
  // "New Tab in": one item per space.
  std::vector<MenuBarItem> children;
};

struct MenuBarSpace {
  std::string id;
  std::string name;
};

struct NowPlaying {
  std::string title;
  std::string site;
};

inline constexpr size_t kMenuBarMaxTitle = 60;

// The menu: the current space (a disabled header), what plays (title, site) when a tab plays, a separator, "New Tab in"
// with every space, and "Open Rio". Without spaces only "Open Rio". Long names end in "...".
std::vector<MenuBarItem> BuildMenuBarItems(const std::optional<std::string>& space_name,
                                           const std::optional<NowPlaying>& playing,
                                           const std::vector<MenuBarSpace>& spaces);
// A title cut to `max` bytes at a UTF-8 boundary, ending in "..." when cut; whitespace collapsed.
std::string ShortTitle(std::string_view title, size_t max);

// ---- Shortcuts (beta.shortcuts) ---------------------------------------------------------------------------------

struct TidyRow {
  std::string id;
  std::string url;
  std::optional<std::string> split_id;
};

// Tidy Today Tabs from Shortcuts: Today's rows grouped by host, groups in the order their first tab shows, rows
// keeping their order within a group, both tabs of a split together where the first lands. Rows with no host group
// at the end.
std::vector<std::string> TidyOrderByHost(const std::vector<TidyRow>& rows);

// A space id from outside (a Spotlight result, a Shortcuts parameter): 1 to 128 printable ASCII characters without
// spaces or "|". Junk (empty, too long, control characters) is refused.
bool IsPlausibleSpaceId(std::string_view id);

// ---- Focus filters (beta.focusFilters) ---------------------------------------------------------------------------

struct FocusFilter {
  std::string space_id;
  bool hide_others = false;
};

// Whether the sidebar's space switcher leaves `space_id` out: a Focus filter with "Hide other spaces" is on and the
// space is not its space. The window's own space always shows.
bool HiddenByFocus(const std::optional<FocusFilter>& filter,
                   std::string_view space_id,
                   std::string_view window_space_id);

}  // namespace clu::system

#endif  // CLU_BROWSER_SYSTEM_CLU_SYSTEM_RULES_H_
