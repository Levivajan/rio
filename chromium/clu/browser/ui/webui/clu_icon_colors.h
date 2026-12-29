// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_ICON_COLORS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_ICON_COLORS_H_

#include <cstddef>
#include <optional>
#include <string>

#include "base/containers/lru_cache.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace clu {

// What a row's icon color is kept under, its page without the fragment, so two pages of one site (a Google Doc
// and a Sheet) each keep their own icon's color. Empty for a URL that is not valid or is longer than favicon2 takes.
std::string PageColorKey(const GURL& page_url);

// The icon colors one window's rows ring in (CluIconBackfill::Color()), keyed by PageColorKey(), and the
// favicon-database reads in flight or that found nothing. Each holds at most `max` keys; past that the least recently
// used one goes, and a page whose color went is read again the next time it is asked for.
class IconColorMemo {
 public:
  static constexpr size_t kMax = 1024;

  explicit IconColorMemo(size_t max = kMax);
  IconColorMemo(const IconColorMemo&) = delete;
  IconColorMemo& operator=(const IconColorMemo&) = delete;
  ~IconColorMemo();

  // The color kept for `key`, if any; a find counts as a use.
  std::optional<std::string> Find(const std::string& key);
  // True when the caller should read the database for `key`: it has no color, and no read is in flight or found
  // nothing.
  bool StartLookup(const std::string& key);
  // A read's answer. A color is kept; nothing notes a miss, so the key is not read again until ForgetMisses(). True
  // when the row should publish again: a new or changed color that pushed no other out. A full memo never asks, so a
  // window with more rows than `max` cannot republish in a loop.
  bool OnLookup(const std::string& key, const std::optional<std::string>& color);
  // A color known without a read: a live page's icon, or an icon the backfill stored. True when it is new or changed.
  bool Keep(const std::string& key, const std::string& color);
  // Pages on `origin` whose read found nothing are read again: the site now has an icon in the database. Each stays a
  // miss until its new read answers, so an asleep row keeps its origin's color meanwhile. True when there was one.
  bool ForgetMisses(const url::Origin& origin);
  // True when the last read for `key` found nothing, a read again after ForgetMisses() included (not while its first
  // read is in flight).
  bool Missed(const std::string& key) const;
  // A color kept for another page on `origin`, the most recently used: what an asleep row whose read found nothing
  // falls back to. Chromium's own host fallback (FaviconDatabase::FindBestPageURLForHost) matches only
  // "http(s)://<host>/", so a site on a port (localhost:3000, a test server) never finds its other pages' icons there.
  std::optional<std::string> FindOnOrigin(const url::Origin& origin) const;

  size_t colors_for_testing() const { return colors_.size(); }

 private:
  // A key's read: its first in flight, done with nothing found, found nothing and may read again (ForgetMisses()), or
  // reading again after a miss.
  enum class Lookup { kReading, kMissed, kForgotten, kRereading };
  base::LRUCache<std::string, std::string> colors_;
  // Keys with a read in flight or done with nothing found.
  base::LRUCache<std::string, Lookup> lookups_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_ICON_COLORS_H_
