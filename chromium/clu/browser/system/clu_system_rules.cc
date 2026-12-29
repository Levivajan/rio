// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/system/clu_system_rules.h"

#include <algorithm>
#include <map>

#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"

namespace clu::system {

namespace {

constexpr char kDomainPrefix[] = "rio.space.";
constexpr size_t kMaxSpaceId = 128;

// The result's second line after the space's name.
std::string KindLabel(SpotlightKind kind, base::Time visit, base::Time now) {
  switch (kind) {
    case SpotlightKind::kPinned:
      return "Pinned";
    case SpotlightKind::kOpen:
      return "Today";
    case SpotlightKind::kHistory: {
      const base::Time today = now.LocalMidnight();
      if (visit >= today) {
        return "Visited today";
      }
      if (visit >= (today - base::Hours(12)).LocalMidnight()) {
        return "Yesterday";
      }
      return "History";
    }
  }
  return "";
}

}  // namespace

MenuBarItem::MenuBarItem() = default;
MenuBarItem::MenuBarItem(std::string title, MenuBarAction action, bool enabled, bool separator)
    : title(std::move(title)), action(action), enabled(enabled), separator(separator) {}
MenuBarItem::MenuBarItem(const MenuBarItem&) = default;
MenuBarItem& MenuBarItem::operator=(const MenuBarItem&) = default;
MenuBarItem::~MenuBarItem() = default;

SpotlightSpace::SpotlightSpace() = default;
SpotlightSpace::SpotlightSpace(const SpotlightSpace&) = default;
SpotlightSpace& SpotlightSpace::operator=(const SpotlightSpace&) = default;
SpotlightSpace::~SpotlightSpace() = default;

std::string SpotlightDomain(std::string_view space_id) {
  return base::StrCat({kDomainPrefix, space_id});
}

std::string SpotlightItemId(std::string_view space_id, std::string_view url) {
  return base::StrCat({space_id, "|", url});
}

bool IsPlausibleSpaceId(std::string_view id) {
  if (id.empty() || id.size() > kMaxSpaceId) {
    return false;
  }
  // Printable ASCII without spaces or the identifier's separator: UUIDs, and the ids an import kept.
  return std::ranges::all_of(id, [](char c) { return c > ' ' && c < 0x7f && c != '|'; });
}

bool IsOpenableWebUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS() && !url.host().empty() &&
         url.spec().size() <= kSpotlightMaxUrl;
}

std::optional<SpotlightTarget> ParseSpotlightItemId(std::string_view id) {
  const size_t bar = id.find('|');
  if (bar == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view space_id = id.substr(0, bar);
  GURL url(id.substr(bar + 1));
  if (!IsPlausibleSpaceId(space_id) || !IsOpenableWebUrl(url)) {
    return std::nullopt;
  }
  return SpotlightTarget{std::string(space_id), std::move(url)};
}

std::string ShortTitle(std::string_view title, size_t max) {
  std::string out = base::CollapseWhitespaceASCII(title, false);
  if (out.size() <= max) {
    return out;
  }
  base::TruncateUTF8ToByteSize(out, max > 3 ? max - 3 : 0, &out);
  out = std::string(base::TrimWhitespaceASCII(out, base::TRIM_TRAILING));
  return out + "...";
}

std::vector<SpotlightItem> BuildSpotlightItems(const std::vector<SpotlightSpace>& spaces, base::Time now) {
  std::vector<SpotlightItem> items;
  std::set<std::string> seen_ids;
  for (const SpotlightSpace& space : spaces) {
    if (!IsPlausibleSpaceId(space.id)) {
      continue;
    }
    size_t in_space = 0;
    size_t history_in_space = 0;
    const std::string space_name = ShortTitle(space.name, kMenuBarMaxTitle);
    auto add = [&](SpotlightKind kind, const std::string& raw_url, const std::string& raw_title,
                   base::Time visit = base::Time()) {
      if (in_space >= kSpotlightMaxPerSpace) {
        return;
      }
      const GURL url(raw_url);
      if (!IsOpenableWebUrl(url)) {
        return;
      }
      std::string id = SpotlightItemId(space.id, url.spec());
      if (!seen_ids.insert(id).second) {
        return;
      }
      std::string title = ShortTitle(raw_title, kSpotlightMaxTitle);
      if (title.empty()) {
        title = url.host();
      }
      SpotlightItem item;
      item.id = std::move(id);
      item.domain = SpotlightDomain(space.id);
      item.kind = kind;
      item.url = url.spec();
      item.title = std::move(title);
      const std::string label = KindLabel(kind, visit, now);
      item.description = space_name.empty() ? label : base::StrCat({space_name, " \u00B7 ", label});
      items.push_back(std::move(item));
      ++in_space;
    };
    for (const SpotlightRow& row : space.pinned) {
      add(SpotlightKind::kPinned, row.url, row.title);
    }
    for (const SpotlightRow& row : space.open) {
      add(SpotlightKind::kOpen, row.url, row.title);
    }
    std::vector<const SpotlightHistoryRow*> history;
    for (const SpotlightHistoryRow& row : space.history) {
      if (row.last_visit.is_null() || row.last_visit > now + base::Minutes(5) ||
          now - row.last_visit > kSpotlightHistoryWindow) {
        continue;
      }
      history.push_back(&row);
    }
    std::ranges::stable_sort(history, [](const SpotlightHistoryRow* a, const SpotlightHistoryRow* b) {
      return a->last_visit > b->last_visit;
    });
    for (const SpotlightHistoryRow* row : history) {
      if (history_in_space >= kSpotlightMaxHistoryPerSpace) {
        break;
      }
      const size_t before = in_space;
      add(SpotlightKind::kHistory, row->url, row->title, row->last_visit);
      history_in_space += in_space - before;
    }
  }
  return items;
}

std::vector<std::string> StaleSpotlightIds(const std::set<std::string>& before,
                                           const std::vector<SpotlightItem>& now) {
  std::set<std::string> current;
  for (const SpotlightItem& item : now) {
    current.insert(item.id);
  }
  std::vector<std::string> stale;
  for (const std::string& id : before) {
    if (!current.contains(id)) {
      stale.push_back(id);
    }
  }
  return stale;
}

std::optional<GURL> FirstWebUrlInText(std::string_view text) {
  if (text.empty() || text.size() > kMaxServiceText) {
    return std::nullopt;
  }
  auto as_url = [](std::string_view word) -> std::optional<GURL> {
    word = base::TrimString(word, "<>\"'()[],;", base::TRIM_ALL);
    if (word.empty()) {
      return std::nullopt;
    }
    GURL url(word);
    // "example.com/path": a bare host with a dot and no scheme reads as https.
    if (!url.is_valid() && word.find("://") == std::string_view::npos &&
        word.find('.') != std::string_view::npos && word.find(':') == std::string_view::npos &&
        word.front() != '.' && word.front() != '/') {
      url = GURL(base::StrCat({"https://", word}));
    }
    if (!IsOpenableWebUrl(url)) {
      return std::nullopt;
    }
    return url;
  };
  const std::string_view trimmed = base::TrimWhitespaceASCII(text, base::TRIM_ALL);
  if (trimmed.find_first_of(" \t\r\n") == std::string_view::npos) {
    return as_url(trimmed);
  }
  for (const std::string_view word :
       base::SplitStringPiece(trimmed, " \t\r\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    // Only words that name their scheme count inside prose ("see example.com." is too loose).
    if (word.find("://") == std::string_view::npos) {
      continue;
    }
    if (std::optional<GURL> url = as_url(word)) {
      return url;
    }
  }
  return std::nullopt;
}

bool IsDockSender(std::string_view sender_bundle_id) {
  return sender_bundle_id == kDockBundleId;
}

std::vector<MenuBarItem> BuildMenuBarItems(const std::optional<std::string>& space_name,
                                           const std::optional<NowPlaying>& playing,
                                           const std::vector<MenuBarSpace>& spaces) {
  std::vector<MenuBarItem> items;
  std::string space;
  if (space_name) {
    space = ShortTitle(*space_name, kMenuBarMaxTitle);
  }
  if (!space.empty()) {
    items.push_back({space, MenuBarAction::kNone, /*enabled=*/false});
  }
  if (playing) {
    std::string title = ShortTitle(playing->title, kMenuBarMaxTitle);
    const std::string site = ShortTitle(playing->site, kMenuBarMaxTitle);
    if (title.empty()) {
      title = site;
    }
    if (!title.empty()) {
      items.push_back({site.empty() || site == title ? title : base::StrCat({title, ", ", site}),
                       MenuBarAction::kShowPlaying});
    }
  }
  if (!items.empty()) {
    items.push_back({"", MenuBarAction::kNone, /*enabled=*/false, /*separator=*/true});
  }
  MenuBarItem new_tab("New Tab in", MenuBarAction::kNone);
  for (const MenuBarSpace& each : spaces) {
    if (!IsPlausibleSpaceId(each.id)) {
      continue;
    }
    std::string name = ShortTitle(each.name, kMenuBarMaxTitle);
    MenuBarItem item(name.empty() ? std::string("Untitled space") : std::move(name), MenuBarAction::kNewTab);
    item.space_id = each.id;
    new_tab.children.push_back(std::move(item));
  }
  if (!new_tab.children.empty()) {
    items.push_back(std::move(new_tab));
  }
  items.push_back({"Open Rio", MenuBarAction::kOpenRio});
  return items;
}

std::vector<std::string> TidyOrderByHost(const std::vector<TidyRow>& rows) {
  std::vector<std::string> hosts;
  std::map<std::string, std::vector<std::string>> by_host;
  std::set<std::string> placed;
  std::map<std::string, std::vector<std::string>> by_split;
  for (const TidyRow& row : rows) {
    if (row.split_id) {
      by_split[*row.split_id].push_back(row.id);
    }
  }
  for (const TidyRow& row : rows) {
    if (placed.contains(row.id)) {
      continue;
    }
    const GURL url(row.url);
    // An empty key sorts after every host (std::string() is pushed last below).
    const std::string host = url.is_valid() && !url.host().empty() ? std::string(url.host()) : std::string();
    if (!by_host.contains(host)) {
      if (!host.empty()) {
        hosts.push_back(host);
      }
      by_host[host];
    }
    std::vector<std::string>& group = by_host[host];
    if (row.split_id) {
      for (const std::string& member : by_split[*row.split_id]) {
        if (placed.insert(member).second) {
          group.push_back(member);
        }
      }
    } else if (placed.insert(row.id).second) {
      group.push_back(row.id);
    }
  }
  hosts.push_back(std::string());
  std::vector<std::string> order;
  for (const std::string& host : hosts) {
    for (const std::string& id : by_host[host]) {
      order.push_back(id);
    }
  }
  return order;
}

bool HiddenByFocus(const std::optional<FocusFilter>& filter,
                   std::string_view space_id,
                   std::string_view window_space_id) {
  if (!filter || !filter->hide_others || filter->space_id.empty()) {
    return false;
  }
  return space_id != filter->space_id && space_id != window_space_id;
}

}  // namespace clu::system
