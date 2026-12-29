// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_LIVE_FEED_H_
#define CLU_BROWSER_MODEL_CLU_LIVE_FEED_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"
#include "base/values.h"
#include "url/gurl.h"

// Live Folders (the space menu's Live Folders ▸): a pinned folder that fills itself from a public feed and keeps up
// with it. It reads only public data that needs no sign-in: any RSS or Atom feed, and a public GitHub repository's
// releases or commits (GitHub's own Atom feeds). Pure, so clu_unittests covers it; CluLiveFolders fetches and applies
// it.
namespace clu {

// The newest entries a live folder keeps.
inline constexpr size_t kMaxLiveFolderItems = 20;
// Longer titles are cut.
inline constexpr size_t kMaxLiveTitleLength = 300;

// What the folder follows (folders.createLive `kind`).
inline constexpr char kLiveFeed[] = "feed";
inline constexpr char kLiveGithubReleases[] = "githubReleases";
inline constexpr char kLiveGithubCommits[] = "githubCommits";

struct LiveFeedItem {
  std::string url;
  std::string title;
  bool operator==(const LiveFeedItem&) const = default;
};

struct LiveFeed {
  LiveFeed();
  LiveFeed(const LiveFeed&);
  LiveFeed& operator=(const LiveFeed&);
  ~LiveFeed();

  std::string title;
  std::vector<LiveFeedItem> items;
};

// An RSS 2.0, RSS 1.0 (RDF) or Atom document as the data decoder's XML parser returns it: its title and its first
// kMaxLiveFolderItems entries with an http or https link (relative links resolve against `base`), each URL once.
// Nullopt for anything that is no feed.
std::optional<LiveFeed> ParseLiveFeed(const base::Value& root, const GURL& base);

// The feed a source names: an http or https URL for kLiveFeed ("example.com/feed" gets https://), "owner/repo" or a
// github.com repository URL for the GitHub kinds. Nullopt for a junk source or an unknown kind.
std::optional<GURL> LiveFolderFeedUrl(std::string_view kind,
                                      std::string_view source);

// The folder's name until its feed answers with a title: "owner/repo Releases" or "owner/repo Commits", else the
// feed's host.
std::string LiveFolderName(std::string_view kind, const GURL& feed_url);

// A row of the folder as it is: its URL, and whether a page shows it (an open row is never taken away).
struct LiveRow {
  std::string id;
  std::string url;
  bool open = false;
};

struct LiveFolderPlan {
  LiveFolderPlan();
  LiveFolderPlan(const LiveFolderPlan&);
  LiveFolderPlan& operator=(const LiveFolderPlan&);
  ~LiveFolderPlan();

  // Rows the feed no longer lists, unless open.
  std::vector<std::string> remove;
  // New entries, newest first, each with its index in the folder once `remove` is gone (they go to the top).
  std::vector<std::pair<int, LiveFeedItem>> insert;
};

// The unread mail of one Gmail account, from Gmail's Atom feed (https://mail.google.com/mail/u/N/feed/atom:
// <fullcount> and an <entry> per unread message with <title>, <author><name>, <issued> and a link to the message).
// The favorite's and pinned row's mail card lists the newest kMaxGmailUnreadItems.
inline constexpr size_t kMaxGmailUnreadItems = 5;

struct GmailUnreadItem {
  std::string author;
  std::string title;
  // ISO 8601, as the feed gives it ("2026-11-10T19:59:00Z"); the card shows it as a time.
  std::string issued;
  // The message on mail.google.com, empty when the feed gave no such link.
  std::string url;
  bool operator==(const GmailUnreadItem&) const = default;
};

struct GmailUnread {
  GmailUnread();
  GmailUnread(const GmailUnread&);
  GmailUnread& operator=(const GmailUnread&);
  ~GmailUnread();

  int count = 0;
  // The address the feed's <title> names ("Gmail - Inbox for me@x.com"), lowercased; empty when it names none.
  std::string account;
  // Newest first.
  std::vector<GmailUnreadItem> items;
};

// The feed as the data decoder's XML parser returns it. Nullopt for anything without a <feed> root and a numeric
// <fullcount> (a sign-in page, an error page, junk). The count is never below the entries listed.
std::optional<GmailUnread> ParseGmailFeed(const base::Value& root);

// The Google account a Google page addresses: its path's /u/<index or address>/, else its ?authuser= or ?account_id=,
// else "0". Nullopt for a Workspace /a/<domain>/ page (/a/, /mail/a/, /calendar/a/), a selector that cannot be read,
// and selectors that disagree (repeated keys included), so nothing reads another account's data.
std::optional<std::string> GoogleAccount(const GURL& url);

// The Atom feed of the account a Gmail page is signed in as (GoogleAccount). Nullopt for any other page, a Workspace
// /a/<domain>/ page, and a Gmail page whose account selector cannot be read or whose selectors disagree.
std::optional<GURL> GmailFeedUrl(std::string_view page_url);

// The address a Gmail row is signed in as, lowercased: its URL's address selector, else the address its title names
// ("Inbox (3) - me@x.com - Gmail"). Nullopt when neither names one, or for a page GmailFeedUrl reads no feed for.
std::optional<std::string> GmailRowAccount(std::string_view page_url,
                                           std::string_view title);

// What a Gmail row's tile shows from its account's feed answer, and what keeps that answer fresh.
struct GmailDotPlan {
  // The count the tile's unread dot draws; nullopt when the row has no fresh answer for its own account.
  std::optional<int> unread;
  // The feed is read now.
  bool read = false;
  // How long until the answer goes stale and the snapshot is drawn again; nullopt when nothing waits for that.
  std::optional<base::TimeDelta> recheck;
};

// `age`: how old the feed's last answer is, ok or not (nullopt before the first). `count`: that answer's count when it
// read ok for the row's account. `fetching`: a read is running. `reads`: the row reads its feed by itself (a favorite
// that shows its dot). An answer counts while it is younger than `fresh`, and while the read that replaces it runs
// (at most the feed's timeout), so the dot neither blinks off at each re-read nor keeps a count no read confirms. A
// row that reads re-reads a stale answer, failed or ok; every fresh answer a row shows or re-reads has a recheck.
GmailDotPlan PlanGmailDot(std::optional<base::TimeDelta> age,
                          std::optional<int> count,
                          bool fetching,
                          bool reads,
                          base::TimeDelta fresh);

// The longest wait before a favorite re-reads a Gmail feed that keeps failing.
inline constexpr base::TimeDelta kGmailFeedMaxRetry = base::Minutes(30);

// How long a favorite's failed Gmail feed answer stands before it re-reads the feed (PlanGmailDot's `fresh`): `first`
// after one failure, doubling with each failure in a row up to kGmailFeedMaxRetry.
base::TimeDelta GmailRetryDelay(int failures, base::TimeDelta first);

// A feed with no ok answer yet in its window re-reads this long after a failed read, doubling, for its first
// kGmailFeedQuickRetries failed reads: right after launch the network, the cookie store and Google's session refresh
// may not be ready, and a minute's wait leaves the card at the title's count.
inline constexpr base::TimeDelta kGmailFeedQuickRetry = base::Seconds(5);
inline constexpr int kGmailFeedQuickRetries = 4;

// How long a failed Gmail feed answer stands before a row re-reads the feed (PlanGmailDot's `fresh`). `misses`: failed
// reads in a row; `failures`: those that were Gmail's own (a connection failure not counted); `network_error`: the last
// one lost the connection; `had_answer`: a read answered ok in this window. Before any ok answer the first
// kGmailFeedQuickRetries misses re-read after kGmailFeedQuickRetry, doubling. After them, and once a read has answered,
// a lost connection re-reads after `first` and Gmail's failures back off from `first` (GmailRetryDelay), counting only
// the failures after the quick reads.
base::TimeDelta GmailFailedRetry(int misses,
                                 int failures,
                                 bool network_error,
                                 bool had_answer,
                                 base::TimeDelta first);

// Whether a Gmail row's card that opens reads its account's feed again at once, though the last answer
// is not stale yet: that answer failed, however long ago. The card shows what it has meanwhile and fills in when the
// read answers. A redraw of the row's open card (`open`) reads nothing, so an open card is never a read per redraw, and
// neither does the card drawing the answer to the read it just asked for (`answered`), so a failing feed is never a
// loop.
bool GmailHoverRereads(bool ok, bool open, bool answered);

// Whether a feed answer redraws a Gmail row's open card. `mail_card`: the card is the mail card; otherwise it
// is the title pill of a row with no count to show (asleep, its read failed), which only an ok answer changes.
// `answered`: the row's feed has an answer. A mail card redraws unless a failed read would take its last good mail
// away (`had_answer`) while the live title's count still agrees with that mail (`title_moved` false).
bool GmailAnswerRedrawsCard(bool mail_card,
                            bool answered,
                            bool ok,
                            bool had_answer,
                            bool title_moved);

LiveFolderPlan PlanLiveFolder(const std::vector<LiveRow>& rows,
                              const std::vector<LiveFeedItem>& items);

// One of today's events on a Calendar account, as the Calendar card draws it (Rio's own day view). Read
// from the account's hidden day page by kCalendarDayEventsScript (clu_live_preview.h).
inline constexpr size_t kMaxCalendarDayEvents = 40;
// Bytes of a title the card keeps (about 120 characters of most scripts).
inline constexpr size_t kMaxCalendarDayTitle = 360;
struct CalendarDayEvent {
  // Minutes from the day's start, 0 to 1439, and its end, after the start and at most 1440 (an event that runs past
  // midnight ends at 1440). An all-day event is 0 to 1440.
  int start = 0;
  int end = 0;
  bool all_day = false;
  std::string title;
  bool operator==(const CalendarDayEvent&) const = default;
};

// The day events script's answer: a list of {start, end, title, allDay}, at most kMaxCalendarDayEvents, all-day events
// first, then by start. Entries that are not such an object, or whose times are out of range, are dropped; a title is
// cut at kMaxCalendarDayTitle. Nullopt for an answer that is no list (the script failed).
std::optional<std::vector<CalendarDayEvent>> ParseCalendarDay(
    const base::Value& answer);
// The account's zone in the day events script's answer (its `offset`), in minutes from the Mac's: a
// whole number from -1440 to 1440. Nullopt for none or junk: the card then uses the Mac's clock.
std::optional<int> ParseCalendarZoneOffset(const base::Value* offset);

// An empty answer from an account's day page counts only once the page has been read this long (Google draws its
// event chips a while after the day grid), or once that page gave events before (they all went: deleted or declined).
inline constexpr base::TimeDelta kCalendarDayEmptyWait = base::Seconds(2);
// While a Calendar card is open its account's day page is read again this often; a sleeping row's page is read for
// its card at most every kCalendarReadInterval (clu_live_preview.h).
inline constexpr base::TimeDelta kCalendarCardReread = base::Seconds(1);

// Each Calendar account's events for today, as its card shows them, keyed by the account's page key
// (LivePreviewPageKey()). Pure, so clu_unittests covers the rules; one per window (CluWindowState).
class CalendarDays {
 public:
  CalendarDays();
  CalendarDays(const CalendarDays&) = delete;
  CalendarDays& operator=(const CalendarDays&) = delete;
  ~CalendarDays();

  // The day events script answered `events` on `page` (the navigation id of the day page's document) at `now`. `grid`:
  // the page's day grid drew (LivePreviewReadiness::grid()), so a day with no chips is known empty; a page shown only
  // through the fallback is a shape the script may not know, so its empty answer never counts. Events always count,
  // and replace the account's day. Returns whether the events the card shows changed.
  bool OnAnswer(const std::string& key,
                int64_t page,
                bool grid,
                base::Time now,
                std::vector<CalendarDayEvent> events);
  // `key`'s events for the day of `now`, or null: no answer that counts yet, or one from an earlier day. The card is
  // plain until then.
  const std::vector<CalendarDayEvent>* Find(const std::string& key,
                                            base::Time now) const;
  // A new day: every account starts over.
  void Clear() { days_.clear(); }
  // `key`'s account signed out or was sent elsewhere: its card is plain until its page answers again.
  void Forget(const std::string& key) { days_.erase(key); }
  // The account's zone (ParseCalendarZoneOffset()) its last answer gave, which the card's clock follows.
  void SetZoneOffset(const std::string& key, std::optional<int> offset);
  std::optional<int> ZoneOffset(const std::string& key) const;

 private:
  struct Day {
    Day();
    Day(const Day&);
    Day& operator=(const Day&);
    ~Day();

    int64_t page = 0;
    // When `page` was first read, and whether it gave events.
    base::Time first_read;
    bool page_gave_events = false;
    // The local midnight of the day `events` are for; null before the first answer that counts.
    base::Time day;
    std::vector<CalendarDayEvent> events;
    std::optional<int> zone_offset;
  };
  std::map<std::string, Day> days_;
};

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_LIVE_FEED_H_
