// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_overlay_rects.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/third_party/icu/icu_utf.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr int kSwitcherCardWidth = 176;
constexpr int kSwitcherGap = 10;
constexpr int kSwitcherInset = 12 + 8;
constexpr int kSwitcherMaxWidth = 960;
constexpr int kSwitcherHeight = 170;
constexpr size_t kSwitcherMaxCards = 5;

// HOVER_CARD in src/shared/tabs.ts: the title pill, hung from the pointer, in a view with a shadow margin.
constexpr int kHoverPill = 28;
constexpr int kHoverMaxPill = 320;
constexpr int kHoverMargin = 8;
// LIVE_PREVIEW in src/shared/tabs.ts: the card, 240 x 257 with its hairline.
constexpr int kLivePreviewWidth = 240;
constexpr int kLivePreviewHeight = 257;
constexpr int kHoverOffsetX = 11;
constexpr int kHoverOffsetY = 12;
constexpr size_t kHoverLocationChars = 44;
constexpr size_t kHoverTitleMax = 300;

// Code points, the way Array.from() splits a JS string.
std::vector<std::u16string> CodePointsOf(std::u16string_view text) {
  std::vector<std::u16string> out;
  size_t i = 0;
  while (i < text.size()) {
    size_t length = 1;
    if (CBU16_IS_LEAD(text[i]) && i + 1 < text.size() &&
        CBU16_IS_TRAIL(text[i + 1])) {
      length = 2;
    }
    out.emplace_back(text.substr(i, length));
    i += length;
  }
  return out;
}

std::string CleanHoverTitle(const std::string& raw) {
  std::u16string text = base::UTF8ToUTF16(raw);
  for (char16_t& c : text) {
    if (c <= 0x1F || (c >= 0x7F && c <= 0x9F)) {
      c = u' ';
    }
  }
  std::u16string trimmed(base::TrimWhitespace(text, base::TRIM_ALL));
  if (trimmed.size() > kHoverTitleMax) {
    trimmed.resize(kHoverTitleMax);
  }
  return base::UTF16ToUTF8(trimmed);
}

}  // namespace

HoverCardInput::HoverCardInput() = default;
HoverCardInput::HoverCardInput(const HoverCardInput&) = default;
HoverCardInput& HoverCardInput::operator=(const HoverCardInput&) = default;
HoverCardInput::~HoverCardInput() = default;

HoverCardModel::HoverCardModel() = default;
HoverCardModel::HoverCardModel(const HoverCardModel&) = default;
HoverCardModel& HoverCardModel::operator=(const HoverCardModel&) = default;
HoverCardModel::~HoverCardModel() = default;

gfx::Rect ToastRect(const gfx::Rect& card, size_t count) {
  const int n = static_cast<int>(std::clamp<size_t>(count, 1, kMaxToasts));
  const int height = n * kToastRow + (n - 1) * kToastGap + 2 * kToastPad;
  const int right = card.right() - kToastInsetRight + kToastPad;
  const int left = std::max({0, card.x() - kToastPad, right - kToastWidth});
  return gfx::Rect(left, std::max(0, card.y() + kToastInsetTop - kToastPad),
                   std::max(0, right - left), height);
}

gfx::Rect SwitcherRect(const gfx::Size& content, size_t count) {
  const int n = static_cast<int>(std::clamp<size_t>(count, 1, kSwitcherMaxCards));
  const int natural =
      n * kSwitcherCardWidth + (n - 1) * kSwitcherGap + 2 * kSwitcherInset;
  const int width = std::max(
      0, std::min({kSwitcherMaxWidth, natural, content.width() - 32}));
  const int height = std::max(0, std::min(kSwitcherHeight, content.height()));
  return gfx::Rect((content.width() - width) / 2,
                   (content.height() - height) / 2, width, height);
}

std::string MiddleTruncate(const std::string& text, size_t max) {
  const std::vector<std::u16string> chars =
      CodePointsOf(base::UTF8ToUTF16(text));
  if (chars.size() <= max) {
    return text;
  }
  if (max <= 1) {
    return "…";
  }
  const size_t keep = max - 1;
  const size_t head = (keep + 1) / 2;
  std::u16string out;
  for (size_t i = 0; i < head; ++i) {
    out += chars[i];
  }
  out += u"…";
  for (size_t i = chars.size() - (keep - head); i < chars.size(); ++i) {
    out += chars[i];
  }
  return base::UTF16ToUTF8(out);
}

std::string HostAndPath(const std::string& url) {
  const std::string raw = url.substr(0, 4096);
  if (raw.starts_with("rio://")) {
    // Rio's own page by its host, as hostAndPath() shows it: rio://settings.
    return raw.substr(0, raw.find_first_of("/?#", 6));
  }
  const GURL gurl(raw);
  if (!gurl.is_valid()) {
    return raw;
  }
  if (!gurl.SchemeIsHTTPOrHTTPS()) {
    return raw;
  }
  std::string host(gurl.host());
  if (host.starts_with("www.")) {
    host = host.substr(4);
  }
  if (gurl.has_port()) {
    host = base::StrCat({host, ":", gurl.port()});
  }
  const std::string path(gurl.path());
  return path == "/" ? host : base::StrCat({host, path});
}

int MailCardHeight(size_t rows) {
  if (rows == 0) {
    return kMailCardShortHeight;
  }
  rows = std::min(rows, kMaxGmailUnreadItems);
  return 2 * kMailCardPad + kMailCardHeader +
         static_cast<int>(rows) * kMailCardRow;
}

int UnreadCount(std::string_view title) {
  title = title.substr(0, 300);
  for (size_t open = title.find('('); open != std::string_view::npos;
       open = title.find('(', open + 1)) {
    if (open > 0 && !base::IsAsciiWhitespace(title[open - 1])) {
      continue;
    }
    size_t end = open + 1;
    while (end < title.size() && end - open <= 6 &&
           base::IsAsciiDigit(title[end])) {
      ++end;
    }
    const size_t digits = end - open - 1;
    size_t close = end;
    if (close < title.size() && title[close] == '+') {
      ++close;
    }
    if (digits == 0 || close >= title.size() || title[close] != ')' ||
        (close + 1 < title.size() &&
         !base::IsAsciiWhitespace(title[close + 1]))) {
      continue;
    }
    int count = 0;
    for (size_t i = open + 1; i < end; ++i) {
      count = count * 10 + (title[i] - '0');
    }
    return count;
  }
  return 0;
}

namespace {

// Whether `url` is the inbox view of a Gmail account: the account's root ("/mail/", "/mail/u/1/", "/a/<domain>/") with
// no fragment or "#inbox", and no message, search, label, settings or compose view after it. A view addressed by the
// query on the root (the full-window compose "?view=cm", a message link "?message_id=...&view=conv", "?search=...") is
// not the inbox; other parameters ("?ogbl", "?tab=rm") are.
bool IsGmailInbox(std::string_view page_url) {
  const GURL url(page_url.substr(0, 8192));
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
      url.host() != "mail.google.com" ||
      (!url.ref().empty() && url.ref() != "inbox")) {
    return false;
  }
  for (std::string_view param : base::SplitStringPiece(
           url.query(), "&", base::KEEP_WHITESPACE,
           base::SPLIT_WANT_NONEMPTY)) {
    const std::string_view key = param.substr(0, param.find('='));
    if (key == "view" || key == "search" || key == "message_id") {
      return false;
    }
  }
  const std::vector<std::string_view> parts = base::SplitStringPiece(
      url.path(), "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  return (parts.size() == 1 && parts[0] == "mail") ||
         (parts.size() == 3 && parts[0] == "mail" && parts[1] == "u") ||
         (parts.size() == 2 && parts[0] == "a") ||
         (parts.size() == 3 && parts[0] == "mail" && parts[1] == "a");
}

}  // namespace

std::optional<int> GmailTitleUnread(std::string_view url,
                                    std::string_view title) {
  // Gmail's inbox title in any language: "<label> (N) - <address> - <product>", or "<label> - <address> - <product>"
  // without unread mail. The product is "Gmail" or a Workspace brand ("Acme Mail"). Other views (a message, a search,
  // a label, settings) title themselves the same way with their own text, so only the inbox view is read.
  constexpr std::string_view kSep = " - ";
  if (!IsGmailInbox(url)) {
    return std::nullopt;
  }
  title = title.substr(0, 1200);
  const size_t sep = title.find(kSep);
  if (sep == std::string_view::npos || sep == 0) {
    return std::nullopt;
  }
  const std::string_view label = title.substr(0, sep);
  const std::string_view rest = title.substr(sep + kSep.size());
  const size_t product = rest.find(kSep);
  if (product == std::string_view::npos ||
      product + kSep.size() == rest.size()) {
    return std::nullopt;
  }
  const std::string_view account = rest.substr(0, product);
  const size_t at = account.find('@');
  if (account.size() > 254 || at == 0 || at == std::string_view::npos ||
      at != account.rfind('@') || at + 1 == account.size() ||
      std::ranges::any_of(account, base::IsAsciiWhitespace<char>)) {
    return std::nullopt;
  }
  const size_t open = label.find('(');
  if (open == std::string_view::npos) {
    return 0;
  }
  if (!label.ends_with(')')) {
    return std::nullopt;
  }
  // "(3)", "(99+)", "(1,234)", "(1.234)", "(1 234)" with a space, a no-break, narrow no-break or thin space, or
  // "(1'234)" with an apostrophe: digits, one group separator between digits, and Gmail's "+" for a capped count.
  constexpr std::string_view kGroupSeparators[] = {
      ",", ".", " ", "'", "\xC2\xA0", "\xE2\x80\xAF", "\xE2\x80\x89",
      "\xE2\x80\x99"};
  std::string_view inside = label.substr(open + 1, label.size() - open - 2);
  if (inside.ends_with('+')) {
    inside.remove_suffix(1);
  }
  int count = 0;
  int digits = 0;
  bool after_digit = false;
  while (!inside.empty()) {
    if (base::IsAsciiDigit(inside.front())) {
      if (++digits > 6) {
        return std::nullopt;
      }
      count = count * 10 + (inside.front() - '0');
      inside.remove_prefix(1);
      after_digit = true;
      continue;
    }
    const auto separator =
        std::ranges::find_if(kGroupSeparators, [inside](std::string_view s) {
          return inside.starts_with(s);
        });
    if (!after_digit || separator == std::end(kGroupSeparators)) {
      return std::nullopt;
    }
    inside.remove_prefix(separator->size());
    after_digit = false;
  }
  if (!after_digit) {
    return std::nullopt;
  }
  return count;
}

GmailShown GmailUnreadShown(std::optional<int> feed,
                            base::TimeTicks feed_at,
                            std::optional<int> title,
                            base::TimeTicks title_at) {
  GmailShown shown;
  if (feed && title && title_at > feed_at && *title != std::max(*feed, 0)) {
    shown.unread = std::max(*title, 0);
    shown.source = "title";
    shown.ask_feed = true;
    return shown;
  }
  if (feed) {
    shown.unread = std::max(*feed, 0);
    shown.source = "feed";
    return shown;
  }
  if (title && *title > 0) {
    shown.unread = *title;
    shown.source = "title";
  }
  return shown;
}

std::string PreviewSite(std::string_view host) {
  if (host.starts_with("www.")) {
    host.remove_prefix(4);
  }
  static constexpr std::pair<std::string_view, std::string_view> kSites[] = {
      {"mail.google.com", "Gmail"},
      {"calendar.google.com", "Google Calendar"},
  };
  for (const auto& [site_host, name] : kSites) {
    if (host == site_host) {
      return std::string(name);
    }
  }
  return std::string();
}

std::string LivePreviewUrl(std::string_view page_url) {
  const GURL url(page_url);
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return std::string();
  }
  const std::string site = PreviewSite(url.host());
  // Google Meet has no card, so a Meet row has the title pill like any other page.
  if (site != "Google Calendar") {
    return std::string();
  }
  // The row's own account, by the Gmail feed's rule; a selector that names no readable account shows no page, never
  // another account's calendar.
  const std::optional<std::string> account = GoogleAccount(url);
  if (!account) {
    return std::string();
  }
  // Today's day view, whatever view or day the tab is on; the card reads its events and draws them itself.
  return base::StrCat(
      {"https://calendar.google.com/calendar/u/", *account, "/r/day"});
}

base::Time NextCalendarDay(base::Time now) {
  // From today's midnight, 36 hours always lands on the next date, so the night the clocks go back (a 25 hour day)
  // never yields the midnight that just passed.
  const base::Time next =
      (now.LocalMidnight() + base::Hours(36)).LocalMidnight();
  return std::max(next, now + base::Minutes(1));
}

gfx::Size LivePreviewCardViewport(std::string_view live_url) {
  // Only the day page a row's card reads (a URL LivePreviewUrl() keeps as it is), checked for its day grid before it
  // is read.
  if (live_url.empty() || LivePreviewUrl(live_url) != live_url) {
    return gfx::Size();
  }
  return kLivePreviewDayViewport;
}

HoverCardModel BuildHoverCard(const HoverCardInput& t) {
  HoverCardModel m;
  const std::string clean =
      CleanHoverTitle(t.title_override.empty() ? t.title : t.title_override);
  m.location = MiddleTruncate(HostAndPath(t.url), kHoverLocationChars);
  std::string host;
  const GURL gurl(t.url);
  if (gurl.is_valid() && gurl.has_host()) {
    host = std::string(gurl.host());
    if (host.starts_with("www.")) {
      host = host.substr(4);
    }
  }
  m.title = !clean.empty()            ? clean
            : !host.empty()           ? host
            : !m.location.empty()     ? m.location
                                      : std::string("Untitled");
  m.title_lines = 1;
  if (t.off_pinned && !t.pinned_url.empty()) {
    m.pinned =
        MiddleTruncate(HostAndPath(t.pinned_url), kHoverLocationChars - 8);
  }
  if (t.muted) {
    m.chips.push_back("Muted");
  } else if (t.audible) {
    m.chips.push_back("Playing");
  }
  if (t.lifecycle == "unloaded" || t.lifecycle == "hibernated") {
    m.chips.push_back("Asleep");
  }
  const std::string site =
      gurl.SchemeIsHTTPOrHTTPS() ? PreviewSite(host) : std::string();
  // Gmail's card is drawn from the account's unread mail, never a page, and shows the count the row's tile dot shows
  // (GmailUnreadShown): the newer of the feed's answer and the live page's title count. The feed's newest messages
  // show when the feed decides. With neither the card is the plain one, so it never claims zero on a title alone.
  if (site == "Gmail") {
    const GmailShown shown = GmailUnreadShown(
        t.mail ? std::optional<int>(t.mail->count) : std::nullopt, t.mail_at,
        t.title_unread, t.title_at);
    if (!shown.unread) {
      m.width = kHoverMaxPill + 2 * kHoverMargin;
      m.height = kHoverPill + 2 * kHoverMargin;
      return m;
    }
    m.kind = "mail";
    m.site = site;
    m.chips.clear();
    m.mail_source = shown.source;
    m.unread = *shown.unread;
    if (shown.source == "feed" && m.unread > 0) {
      m.mail_items = t.mail->items;
    }
    m.width = kMailCardWidth + 2 * kHoverMargin;
    m.height = MailCardHeight(m.mail_items.size()) + 2 * kHoverMargin;
    return m;
  }
  // A Calendar row gets Rio's own day view whether its tab is loaded or asleep (its events come from the account's
  // hidden day page): a restored favorite or pinned row is asleep until opened. A page whose account cannot be read has
  // no day page, so it keeps the pill rather than an empty card.
  if (!site.empty() && !LivePreviewUrl(t.url).empty()) {
    // Until the account's events are known (the page getting ready, signed out, an error page, nothing
    // readable) the card is the pill with the row's icon, never a bare frame.
    if (!t.day_events) {
      m.icon = true;
      m.chips.clear();
      m.width = kHoverMaxPill + 2 * kHoverMargin;
      m.height = kHoverPill + 2 * kHoverMargin;
      return m;
    }
    m.kind = "preview";
    m.site = site;
    m.chips.clear();
    m.day_events = *t.day_events;
    m.width = kLivePreviewWidth + 2 * kHoverMargin;
    m.height = kLivePreviewHeight + 2 * kHoverMargin;
    return m;
  }
  m.width = kHoverMaxPill + 2 * kHoverMargin;
  m.height = kHoverPill + 2 * kHoverMargin;
  return m;
}

gfx::Rect HoverCardRect(const gfx::Size& content,
                        const gfx::Rect& anchor,
                        const HoverCardModel& model) {
  const int x = std::clamp(anchor.x() + kHoverOffsetX - kHoverMargin, 0,
                           std::max(0, content.width() - model.width));
  const int y = std::clamp(anchor.y() + kHoverOffsetY - kHoverMargin, 0,
                           std::max(0, content.height() - model.height));
  return gfx::Rect(x, y, model.width, model.height);
}

std::optional<gfx::Rect> PassiveTopOverlayRect(
    const gfx::Size& content,
    const std::vector<OverlaySurfaceSnapshot>& surfaces) {
  if (surfaces.empty()) {
    return std::nullopt;
  }
  gfx::Rect covered;
  for (const OverlaySurfaceSnapshot& surface : surfaces) {
    if (surface.modality != "passive" || !surface.rect ||
        surface.rect->IsEmpty()) {
      return std::nullopt;
    }
    covered.Union(*surface.rect);
  }
  covered.Intersect(gfx::Rect(content));
  if (covered.IsEmpty()) {
    return std::nullopt;
  }
  return covered;
}

}  // namespace clu
