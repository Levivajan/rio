// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_GMAIL_FEED_H_
#define CLU_BROWSER_UI_WEBUI_CLU_GMAIL_FEED_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "clu/browser/model/clu_live_feed.h"
#include "net/base/network_change_notifier.h"
#include "url/gurl.h"

namespace content {
class BrowserContext;
}

namespace network {
class SimpleURLLoader;
}

namespace clu {

// A Gmail favorite's or pinned row's unread mail, read from Gmail's Atom feed for the row's account
// (GmailFeedUrl) with the row's own profile and cookies, without loading any Gmail page. The window's hover card
// asks for it and waits for the answer, so the card never shows a guess first. One fetch per feed at a time; an
// answer is kept and refreshed when it is older than kGmailFeedFresh.
class CluGmailFeed : public net::NetworkChangeNotifier::NetworkChangeObserver {
 public:
  struct Result {
    // False when the feed did not answer with a Gmail feed (offline, signed out, an error page, a timeout).
    bool ok = false;
    GmailUnread unread;
    // When the read that gave this answer was sent, so a title that changed while it ran is newer than it.
    base::TimeTicks at;
    // Failed reads in a row since the last ok answer (GmailRetryDelay), connection failures not counted.
    int failures = 0;
    // Failed reads in a row since the last ok answer, connection failures counted (GmailFailedRetry).
    int misses = 0;
    // The last read failed on a lost connection (ConnectionLost) rather than with Gmail's answer.
    bool network_error = false;
    // Some read gave an ok answer, so `unread` is mail the feed read rather than an empty default.
    bool had_answer = false;
  };

  CluGmailFeed();
  CluGmailFeed(const CluGmailFeed&) = delete;
  CluGmailFeed& operator=(const CluGmailFeed&) = delete;
  ~CluGmailFeed() override;

  // Runs when the network comes back after a read failed on the connection; those answers are stale by then.
  void SetOnlineCallback(base::RepeatingClosure online);
  // How long `result` stands before a favorite reads its feed again: kGmailFeedFresh for an ok answer, GmailFailedRetry
  // for a failed one (quick re-reads before the first ok answer, then the minute for a connection failure and
  // GmailRetryDelay for Gmail's own failures).
  static base::TimeDelta RetryDelay(const Result& result);
  // Whether a read that failed with `net_error` lost the connection (offline, DNS, a reset, dead or timed-out
  // connection, a network change, the Mac's sleep, a captive portal's certificate error), retried on the minute and
  // when the network returns. Every other failure (a redirect loop, an
  // oversized or invalid answer, a blocked request) is Gmail's and backs off.
  static bool ConnectionLost(int net_error);

  // The last answer for `feed` read in `context`, or null before the first.
  const Result* Find(content::BrowserContext* context, const GURL& feed) const;
  // Whether that answer is older than kGmailFeedFresh (or missing), so a new fetch is due.
  bool Stale(content::BrowserContext* context, const GURL& feed) const;
  // Whether a read of `feed` in `context` is running.
  bool Fetching(content::BrowserContext* context, const GURL& feed) const;
  // Who a read is for. kHoverRetry is the read a card opening on a failed answer asks for (GmailHoverRereads): when it
  // fails too the answer stays as it was, so hovers during an outage never push out the tile's own retry. Its ok answer
  // counts like any other. A kHoverRetry read that a kTile read joins counts as the tile's.
  enum class ReadFor { kTile, kHoverRetry };
  // Reads `feed` in `context` unless a read is running; `done` runs once it has an answer, ok or not.
  void Fetch(content::BrowserContext* context,
             const GURL& feed,
             base::OnceClosure done,
             ReadFor read_for = ReadFor::kTile);

  // Tests: every answer read so far is `by` older (kGmailFeedFresh: a fresh one is stale).
  void AgeForTesting(base::TimeDelta by);
  // Tests: whether any read is running.
  bool ReadingForTesting() const { return !waiting_.empty(); }
  // Tests: every feed is read from this origin (the test server) instead of mail.google.com, the path kept.
  static void SetFeedOriginForTesting(const GURL& origin);

 private:
  using Key = std::pair<const content::BrowserContext*, std::string>;

  void OnFetched(Key key,
                 network::SimpleURLLoader* loader,
                 std::optional<std::string> body);
  // `redirected_from` is the address a feed asked for by address was redirected away from, empty otherwise.
  void OnParsed(Key key,
                std::string redirected_from,
                base::expected<base::Value, std::string> parsed);
  void Finish(const Key& key,
              std::optional<GmailUnread> unread,
              bool network_error);

  // net::NetworkChangeNotifier::NetworkChangeObserver:
  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType type) override;

  base::RepeatingClosure online_;
  std::map<Key, Result> results_;
  std::map<Key, std::vector<base::OnceClosure>> waiting_;
  // When each running read was sent.
  std::map<Key, base::TimeTicks> sent_;
  // The running reads only a hover asked for (ReadFor::kHoverRetry).
  std::set<Key> hover_retries_;
  std::set<std::unique_ptr<network::SimpleURLLoader>, base::UniquePtrComparator>
      loaders_;
  base::WeakPtrFactory<CluGmailFeed> weak_ptr_factory_{this};
};

// A feed answer is reused this long; after it the next hover reads the feed again.
inline constexpr base::TimeDelta kGmailFeedFresh = base::Seconds(60);
// A feed that has not answered by then is no answer: the card falls back to the tab title's count.
inline constexpr base::TimeDelta kGmailFeedTimeout = base::Seconds(4);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_GMAIL_FEED_H_
