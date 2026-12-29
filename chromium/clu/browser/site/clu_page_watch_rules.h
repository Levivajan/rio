// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SITE_CLU_PAGE_WATCH_RULES_H_
#define CLU_BROWSER_SITE_CLU_PAGE_WATCH_RULES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"
#include "base/values.h"

// Notify Me of Changes: which pages a profile watches, when each is looked at again, and what counts as a change.
// Pure; clu/browser/ui/webui/clu_page_watch.h loads the pages and shows the notifications.
namespace clu {

// The profile pref that holds the watches.
inline constexpr char kPageWatchesPref[] = "clu.page_watches";
inline constexpr size_t kMaxPageWatches = 20;
// The lines of a page a watch remembers, as 32-bit hashes: about 6 KB a page in the profile's preferences.
inline constexpr size_t kMaxWatchLines = 600;
// How often a page is looked at, unless Settings says otherwise (WATCH_EVERY in src/shared/watches.ts).
inline constexpr base::TimeDelta kPageWatchEvery = base::Hours(1);
inline constexpr size_t kMaxWatchLookFor = 100;

struct PageWatch {
  PageWatch();
  PageWatch(const PageWatch&);
  PageWatch(PageWatch&&);
  PageWatch& operator=(const PageWatch&);
  PageWatch& operator=(PageWatch&&);
  ~PageWatch();

  std::string url;
  std::string title;
  // The container the page is read in, with that container's sign-ins; empty for the profile's own data.
  std::string container;
  // Only a new line with all of these words is told, whatever their case and accents; empty for any new line.
  std::string look_for;
  base::TimeDelta every = kPageWatchEvery;
  // Null until the first look, which only remembers the page.
  base::Time checked;
  std::vector<int> lines;
};

// The pref's rows; junk rows and what is past kMaxPageWatches are left out.
std::vector<PageWatch> PageWatchesFrom(const base::ListValue& value);
base::ListValue PageWatchesValue(const std::vector<PageWatch>& watches);

// A page's visible text as the lines a watch compares: whitespace collapsed, clock times and "5 minutes ago" taken
// out (they change on every load), short and repeated lines dropped.
std::vector<std::string> WatchLines(std::string_view text);

// True for a time between looks Settings offers.
bool IsPageWatchEvery(base::TimeDelta every);

// The watch of `url` in `container`: the same page in two containers is two pages. Null when it is not watched.
PageWatch* FindWatch(std::vector<PageWatch>& watches,
                     std::string_view url,
                     std::string_view container);

// Remembers `lines` in `watch` and returns the first one it had not seen before and that has what the watch looks for.
// Nullopt on the first look, when
// nothing is new, and for a page with no text. Lines seen earlier stay known while there is room, so a page that
// turns between two texts tells once.
std::optional<std::string> TakeNewLine(PageWatch& watch,
                                       const std::vector<std::string>& lines);

// The watch to look at now: the one that waited longest past its `every`, one never looked at first.
std::optional<size_t> NextDueWatch(const std::vector<PageWatch>& watches,
                                   base::Time now);

}  // namespace clu

#endif  // CLU_BROWSER_SITE_CLU_PAGE_WATCH_RULES_H_
