// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_gmail_feed.h"

#include <algorithm>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/data_decoder/public/cpp/data_decoder.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/origin.h"

namespace clu {

namespace {

// A feed larger than this is no Gmail feed (Gmail lists at most 20 entries).
constexpr size_t kMaxFeedBytes = 512 * 1024;

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("rio_gmail_unread", R"(
        semantics {
          sender: "Rio Gmail preview card"
          description:
            "Reads the Atom feed of the Gmail account a Gmail favorite or "
            "pinned tab is signed in as, to show its unread count and newest "
            "unread messages in the card that opens when the user hovers it."
          trigger:
            "The user hovers a Gmail favorite or pinned tab, at most once a "
            "minute per account, or each time its card opens while the last "
            "read failed. A Gmail favorite that shows its unread badge, a "
            "pinned Gmail tab and the Gmail tab whose card is open also read "
            "their account's feed when they have no answer (after a relaunch), "
            "then again each time the answer is a minute old while reads "
            "succeed. "
            "Until a read first succeeds, a failed read is retried after 5 "
            "seconds, doubling, 4 times; after that a failed read waits a "
            "minute, doubling with each failure in a row up to 30 minutes."
          data:
            "The user's Google cookies for mail.google.com, as the Gmail tab "
            "itself sends them."
          destination: GOOGLE_OWNED_SERVICE
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting: "Remove the Gmail favorite or pinned tab."
          policy_exception_justification: "Not implemented."
        })");

GURL& FeedOriginForTesting() {
  static base::NoDestructor<GURL> origin;
  return *origin;
}

// Where `feed` is read: mail.google.com, or the test server with the path kept.
GURL RequestUrl(const GURL& feed) {
  const GURL& origin = FeedOriginForTesting();
  if (!origin.is_valid()) {
    return feed;
  }
  GURL::Replacements to_test;
  to_test.SetSchemeStr(origin.scheme());
  to_test.SetHostStr(origin.host());
  to_test.SetPortStr(origin.port());
  return feed.ReplaceComponents(to_test);
}

// The account selector of a feed path, the 1 or 2 digit index or the address in /mail/u/<selector>/feed/atom; empty
// for any other path.
std::string_view FeedSelector(std::string_view path) {
  constexpr std::string_view kHead = "/mail/u/";
  constexpr std::string_view kTail = "/feed/atom";
  if (path.size() <= kHead.size() + kTail.size() ||
      !base::StartsWith(path, kHead) || !base::EndsWith(path, kTail)) {
    return std::string_view();
  }
  return path.substr(kHead.size(), path.size() - kHead.size() - kTail.size());
}

bool IsAccountIndex(std::string_view selector) {
  return !selector.empty() && selector.size() <= 2 &&
         std::ranges::all_of(selector, base::IsAsciiDigit<char>);
}

}  // namespace

CluGmailFeed::CluGmailFeed() {
  net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
}

CluGmailFeed::~CluGmailFeed() {
  net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
}

void CluGmailFeed::SetOnlineCallback(base::RepeatingClosure online) {
  online_ = std::move(online);
}

void CluGmailFeed::OnNetworkChanged(
    net::NetworkChangeNotifier::ConnectionType type) {
  if (type == net::NetworkChangeNotifier::CONNECTION_NONE) {
    return;
  }
  // Back online: every answer that failed on the connection is stale now, so the next snapshot reads it again.
  bool expired = false;
  for (auto& [key, result] : results_) {
    if (!result.ok && result.network_error) {
      result.at = std::min(result.at, base::TimeTicks::Now() - kGmailFeedFresh);
      expired = true;
    }
  }
  if (expired && online_) {
    online_.Run();
  }
}

base::TimeDelta CluGmailFeed::RetryDelay(const Result& result) {
  if (result.ok) {
    return kGmailFeedFresh;
  }
  return GmailFailedRetry(result.misses, result.failures, result.network_error,
                          result.had_answer, kGmailFeedFresh);
}

// static
void CluGmailFeed::SetFeedOriginForTesting(const GURL& origin) {
  FeedOriginForTesting() = origin;
}

void CluGmailFeed::AgeForTesting(base::TimeDelta by) {
  for (auto& [key, result] : results_) {
    result.at -= by;
  }
}

const CluGmailFeed::Result* CluGmailFeed::Find(
    content::BrowserContext* context,
    const GURL& feed) const {
  const auto it = results_.find(Key(context, feed.spec()));
  return it == results_.end() ? nullptr : &it->second;
}

// static
bool CluGmailFeed::ConnectionLost(int net_error) {
  switch (net_error) {
    case net::ERR_INTERNET_DISCONNECTED:
    case net::ERR_NETWORK_CHANGED:
    case net::ERR_NAME_NOT_RESOLVED:
    case net::ERR_NAME_RESOLUTION_FAILED:
    case net::ERR_ADDRESS_UNREACHABLE:
    case net::ERR_CONNECTION_CLOSED:
    case net::ERR_CONNECTION_RESET:
    case net::ERR_CONNECTION_REFUSED:
    case net::ERR_CONNECTION_ABORTED:
    case net::ERR_CONNECTION_FAILED:
    case net::ERR_CONNECTION_TIMED_OUT:
    case net::ERR_PROXY_CONNECTION_FAILED:
    case net::ERR_TIMED_OUT:
    case net::ERR_NETWORK_IO_SUSPENDED:
    case net::ERR_HTTP2_PING_FAILED:
    case net::ERR_QUIC_PROTOCOL_ERROR:
    case net::ERR_SOCKET_NOT_CONNECTED:
    case net::ERR_NETWORK_ACCESS_DENIED:
      return true;
    default:
      // A certificate error, as a captive portal gives before its sign-in, counts as a lost connection.
      return net::IsHostnameResolutionError(net_error) ||
             net::IsCertificateError(net_error);
  }
}

bool CluGmailFeed::Stale(content::BrowserContext* context,
                         const GURL& feed) const {
  const Result* result = Find(context, feed);
  return !result || base::TimeTicks::Now() - result->at >= kGmailFeedFresh;
}

bool CluGmailFeed::Fetching(content::BrowserContext* context,
                            const GURL& feed) const {
  return waiting_.contains(Key(context, feed.spec()));
}

void CluGmailFeed::Fetch(content::BrowserContext* context,
                         const GURL& feed,
                         base::OnceClosure done,
                         ReadFor read_for) {
  Key key(context, feed.spec());
  std::vector<base::OnceClosure>& waiting = waiting_[key];
  waiting.push_back(std::move(done));
  if (waiting.size() > 1) {
    if (read_for == ReadFor::kTile) {
      hover_retries_.erase(key);
    }
    return;
  }
  if (read_for == ReadFor::kHoverRetry) {
    hover_retries_.insert(key);
  }
  sent_[key] = base::TimeTicks::Now();
  // No profile or no feed: an answer that is no answer, so the card falls back to the title at once.
  if (!context || !feed.is_valid()) {
    Finish(key, std::nullopt, /*network_error=*/false);
    return;
  }
  const GURL url = RequestUrl(feed);
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->method = "GET";
  // Every read asks Gmail, never the HTTP cache, so mail that arrived since the last read shows.
  request->load_flags = net::LOAD_DISABLE_CACHE;
  // The account's own sign-in: the row's profile's cookies for Gmail, sent first-party as the Gmail tab sends them.
  request->credentials_mode = network::mojom::CredentialsMode::kInclude;
  request->request_initiator = url::Origin::Create(url);
  request->site_for_cookies = net::SiteForCookies::FromUrl(url);
  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(request), kTrafficAnnotation);
  loader->SetTimeoutDuration(kGmailFeedTimeout);
  network::SimpleURLLoader* raw = loader.get();
  loaders_.insert(std::move(loader));
  raw->DownloadToString(
      context->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess()
          .get(),
      base::BindOnce(&CluGmailFeed::OnFetched, weak_ptr_factory_.GetWeakPtr(),
                     std::move(key), raw),
      kMaxFeedBytes);
}

void CluGmailFeed::OnFetched(Key key,
                             network::SimpleURLLoader* loader,
                             std::optional<std::string> body) {
  // A read that lost the connection is retried on the minute and as soon as the network is back; an HTTP status, a
  // redirect, a blocked or oversized read or a page that is no feed is Gmail's answer.
  const int net_error = loader->NetError();
  const bool network_error = ConnectionLost(net_error);
  const bool ok_status = net_error == net::OK &&
                         loader->ResponseInfo() &&
                         loader->ResponseInfo()->headers &&
                         loader->ResponseInfo()->headers->response_code() == 200;
  // A feed asked for by index must answer on its own path: a redirect to another index (a signed-out account sent to
  // /u/0/) is another account's feed, and that feed may name no address to tell. A feed asked for by address may be
  // sent on to that account's index path (/u/1/); its answer then counts only if its <title> names the same address.
  const GURL requested = RequestUrl(GURL(key.second));
  const GURL& final_url = loader->GetFinalURL();
  const std::string_view asked = FeedSelector(requested.path());
  const bool to_index = asked.find('@') != std::string_view::npos &&
                        IsAccountIndex(FeedSelector(final_url.path()));
  const bool same_origin = final_url.host() == requested.host() &&
                           final_url.port() == requested.port();
  const bool same_feed =
      same_origin && (final_url.path() == requested.path() || to_index);
  std::string redirected_from;
  if (final_url.path() != requested.path()) {
    redirected_from = std::string(asked);
  }
  loaders_.erase(loaders_.find(loader));
  if (!ok_status || !same_feed || !body || body->empty()) {
    Finish(key, std::nullopt, network_error);
    return;
  }
  data_decoder::DataDecoder::ParseXmlIsolated(
      *body, data_decoder::mojom::XmlParser::WhitespaceBehavior::kIgnore,
      base::BindOnce(&CluGmailFeed::OnParsed, weak_ptr_factory_.GetWeakPtr(),
                     std::move(key), std::move(redirected_from)));
}

void CluGmailFeed::OnParsed(Key key,
                            std::string redirected_from,
                            base::expected<base::Value, std::string> parsed) {
  std::optional<GmailUnread> unread =
      parsed.has_value() ? ParseGmailFeed(*parsed) : std::nullopt;
  if (unread && !redirected_from.empty() &&
      unread->account != redirected_from) {
    unread.reset();
  }
  Finish(key, std::move(unread), /*network_error=*/false);
}

void CluGmailFeed::Finish(const Key& key,
                          std::optional<GmailUnread> unread,
                          bool network_error) {
  const bool hover_retry = hover_retries_.erase(key) > 0;
  const auto sent = sent_.find(key);
  const base::TimeTicks at =
      sent != sent_.end() ? sent->second : base::TimeTicks::Now();
  if (sent != sent_.end()) {
    sent_.erase(sent);
  }
  // A hover's retry only starts on a failed answer, so its own failure has nothing to add to it.
  if (unread || !hover_retry) {
    Result& result = results_[key];
    // A failed read keeps the last good answer's list but marks it not ok, so the card falls back to the title's
    // count. Only Gmail's own failures count toward the backoff; a connection failure leaves the count where it was.
    result.ok = unread.has_value();
    result.network_error = !result.ok && network_error;
    result.misses = result.ok ? 0 : std::min(result.misses + 1, 64);
    if (result.ok) {
      result.failures = 0;
      result.had_answer = true;
    } else if (!network_error) {
      result.failures = std::min(result.failures + 1, 64);
    }
    if (unread) {
      result.unread = std::move(*unread);
    }
    result.at = at;
  }
  std::vector<base::OnceClosure> waiting = std::move(waiting_[key]);
  waiting_.erase(key);
  for (base::OnceClosure& done : waiting) {
    std::move(done).Run();
  }
}

}  // namespace clu
