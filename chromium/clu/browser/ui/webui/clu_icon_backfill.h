// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_ICON_BACKFILL_H_
#define CLU_BROWSER_UI_WEBUI_CLU_ICON_BACKFILL_H_

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "clu/browser/ui/webui/clu_icon_colors.h"
#include "url/gurl.h"
#include "url/origin.h"

class Profile;
class SkBitmap;

namespace favicon_base {
struct FaviconRawBitmapResult;
}  // namespace favicon_base

namespace network {
class SimpleURLLoader;
}  // namespace network

namespace clu {

// A row never opened in this profile (seeded, imported or restored) has no icon in Chromium's favicon
// database, so favicon2 answers the default globe. The backfill looks each such row's origin up once; when the
// database has nothing for it, it reads the row's page HTML through the profile's own network context (no cookies, no
// scripts run, nothing rendered), tries the icons it declares (largest suitable first) and then /favicon.ico, decodes
// each in the sandboxed data decoder and stores the first that decodes as an on-demand favicon under the row's URL,
// which the first real visit replaces. A few origins at a time, each tried once per launch. Then `on_icon` runs, and
// Version() changes the row's favicon2 URL so the frame asks again.
// Google Calendar serves a different icon per day (…/calendar_9.ico on the 9th). For a Calendar page whose
// stored icon is another day's, the same icon for `day` (1 to 31); an empty URL for any other page or icon.
GURL DatedIconUrl(const GURL& page_url, const GURL& icon_url, int day);
// What the backfill looks up once: a Google Calendar page by its URL (each account's page has its own icon mapping,
// so each gets today's icon), any other page by its origin.
std::string IconBackfillKey(const GURL& page_url);
// The dominant color of an icon as #rrggbb (color_utils::CalculateKMeanColorOfBitmap), or nullopt for an empty
// bitmap; the selected favorite's ring takes it. Cached by `icon_url` for the launch, so a page's live icon and the
// copy the favicon database keeps of it give one color, and the ring keeps it when the page sleeps or wakes.
std::optional<std::string> IconColor(const GURL& icon_url,
                                     const SkBitmap& bitmap);
// The color IconColor() gave `icon_url` this launch, if any.
std::optional<std::string> CachedIconColor(const GURL& icon_url);

class CluIconBackfill {
 public:
  // At most this many origins are looked up for one window; later ones keep the globe.
  static constexpr size_t kMaxOrigins = 512;
  // At most this many origins fetch at once.
  static constexpr size_t kMaxActive = 3;

  CluIconBackfill(Profile* profile, base::RepeatingClosure on_icon);
  CluIconBackfill(const CluIconBackfill&) = delete;
  CluIconBackfill& operator=(const CluIconBackfill&) = delete;
  ~CluIconBackfill();

  // The icon version for the favicon2 URL of a row without a page on `page_url`: empty until a fetched icon was
  // stored, then "f" ("d11" for a dated icon stored on the 11th). The first call for an http(s) origin starts its
  // lookup; a Calendar row's stored icon from another day is replaced by today's (DatedIconUrl()). A new backfill
  // (the window makes one when the date changes) looks again.
  std::string_view Version(const GURL& page_url);
  // The color of the icon shown for `page_url` (IconColor()), for a row whose page has no icon image in hand: an
  // asleep row, a row after a relaunch, or a woken one before its page's icon arrives. Kept per page (PageColorKey()),
  // never per site, so a Sheet next to a Doc keeps the Sheet's green: from the live page (KeepColor()), from the icon
  // the backfill stored for the page, or read once from the favicon database for that page, as favicon2 reads it (no
  // fetch). `on_icon` runs when a read finds a new color.
  std::optional<std::string> Color(const GURL& page_url);
  // Keeps the color of the icon a live page on `page_url` shows, under that page only, so its row keeps it when the
  // page sleeps. Pages on its site whose read found nothing are read again.
  void KeepColor(const GURL& page_url, const std::string& color);
  // Color() for a row with no page (asleep): when its own read found nothing, another page's color on its origin.
  std::optional<std::string> AsleepColor(const GURL& page_url);
  // The icon version for the favicon2 URL of a Calendar page whose tab shows `icon_url`, another day's
  // icon (a tab open or asleep since then): empty until today's icon (DatedIconUrl()) was fetched and stored for the
  // page, then "d13". The first call starts that fetch, with no database lookup; empty for any other icon.
  std::string_view DatedVersion(const GURL& page_url, const GURL& icon_url);
  // Tests: how many lookups (IconBackfillKey()) this backfill has started.
  size_t lookups_for_testing() const { return origins_.size(); }

 private:
  // kFailed: neither the database nor the site had an icon.
  enum class State { kChecking, kFetching, kStored, kDone, kFailed };
  struct Job;

  void OnLookup(const GURL& page_url,
                const favicon_base::FaviconRawBitmapResult& result);
  void OnColorLookup(const std::string& key,
                     const favicon_base::FaviconRawBitmapResult& result);
  // The history service stored icons for `page_urls`: rows on their sites whose read found nothing read again
  // (bt1477 #13, an asleep favorite asked before the live page's icon was stored), and rows that show the globe ask
  // for the icon again (an import stores its icons after its rows).
  void OnFaviconsChanged(const std::set<GURL>& page_urls, const GURL& icon_url);
  // Fetches `dated`, today's icon, and stores it for `page_url` over the other day's.
  void FetchDated(const GURL& page_url, const GURL& dated);
  void Pump();
  void OnPage(Job* job, std::optional<std::string> body);
  void TryNextIcon(Job* job);
  void OnIconBytes(Job* job,
                   const GURL& icon_url,
                   std::optional<std::string> body);
  void OnDecoded(Job* job, const GURL& icon_url, const SkBitmap& bitmap);
  void Finish(Job* job, bool stored);

  raw_ptr<Profile> profile_;
  base::RepeatingClosure on_icon_;
  // Keyed by IconBackfillKey(): an origin, or a Calendar page.
  std::map<std::string, State> origins_;
  // The version of each key with a stored icon.
  std::map<std::string, std::string> versions_;
  // The icon color of each page (Color()) and its database reads.
  IconColorMemo colors_;
  std::deque<GURL> queue_;
  std::vector<std::unique_ptr<Job>> jobs_;
  base::CancelableTaskTracker tracker_;
  base::CallbackListSubscription favicons_changed_;
  base::WeakPtrFactory<CluIconBackfill> weak_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_ICON_BACKFILL_H_
