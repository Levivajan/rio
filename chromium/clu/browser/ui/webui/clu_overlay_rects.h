// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_OVERLAY_RECTS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_OVERLAY_RECTS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"
#include "clu/browser/model/clu_live_feed.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

// Where the passive overlay surfaces sit and how big they are, so the overlay WebUI draws each card at its view's
// origin and exactly its size: the toast stack, the Ctrl+Tab switcher and the tab hover card (hoverCardModel in
// src/shared/tabs.ts). Pure; window coordinates.
namespace clu {

struct OverlaySurfaceSnapshot;

inline constexpr int kToastWidth = 320;
inline constexpr int kToastRow = 44;
inline constexpr int kToastGap = 8;
// One toast at a time: a new toast replaces the one showing.
inline constexpr size_t kMaxToasts = 1;
// The toast sits inside the page card's top right corner, 6 points in from the card's right edge and 8
// below its top (16 and 18 from the window's at the default layout). The view adds 8 points around the toast for its
// shadow (the overlay's .clu-toasts padding).
inline constexpr int kToastInsetRight = 6;
inline constexpr int kToastInsetTop = 8;
inline constexpr int kToastPad = 8;

// The toast: at the page card's top right, sized to `count` toasts (at most kMaxToasts). It is placed from the card,
// never the window, so every toast stays inside the card in toolbar mode, focus mode and full screen too.
gfx::Rect ToastRect(const gfx::Rect& card, size_t count);

// Centered, at most 960x170; narrower windows shrink the cards to fit.
gfx::Rect SwitcherRect(const gfx::Size& content, size_t count);

struct HoverCardInput {
  HoverCardInput();
  HoverCardInput(const HoverCardInput&);
  HoverCardInput& operator=(const HoverCardInput&);
  ~HoverCardInput();

  std::string title;
  std::string title_override;
  std::string url;
  std::string pinned_url;
  bool off_pinned = false;
  bool audible = false;
  bool muted = false;
  // "live", "unloaded" or "hibernated".
  std::string lifecycle = "live";
  // A Gmail row's unread mail from its account's Atom feed; nullopt when the feed gave no answer.
  std::optional<GmailUnread> mail;
  // When that answer arrived.
  base::TimeTicks mail_at;
  // A live Gmail page's last inbox count in its own title (GmailTitleUnread of its URL and contents->GetTitle());
  // nullopt for an asleep row or before an inbox title.
  std::optional<int> title_unread;
  // When that title count last changed.
  base::TimeTicks title_at;
  // A Calendar row's events for today, read from its account's day page (CalendarDays); nullopt until an
  // answer counts, and the card is the plain card until then, never a bare frame.
  std::optional<std::vector<CalendarDayEvent>> day_events;
};

struct HoverCardModel {
  HoverCardModel();
  HoverCardModel(const HoverCardModel&);
  HoverCardModel& operator=(const HoverCardModel&);
  ~HoverCardModel();

  std::string title;
  int title_lines = 1;
  std::string location;
  // Set while the tab is off its pinned URL.
  std::string pinned;
  std::vector<std::string> chips;
  int width = 0;
  int height = 0;
  // "title" (the pill), "mail" (Gmail's card) or "preview": a Calendar row's card, loaded or asleep, Rio's own day
  // view of `day_events`.
  std::string kind = "title";
  int unread = 0;
  // The mail card's source: "feed" (the account's Atom feed: the count and the newest messages) or "title" (the live
  // page's title count, newer than the feed's answer or with no answer).
  std::string mail_source;
  // The feed's newest unread messages, newest first, at most kMaxGmailUnreadItems; empty unless the source is "feed".
  std::vector<GmailUnreadItem> mail_items;
  // The preview site's name ("Google Calendar"), empty for the pill.
  std::string site;
  // The plain card of a Calendar row whose events are not known yet, the title pill with the row's icon.
  bool icon = false;
  // The day view's events, all-day first, then by start.
  std::vector<CalendarDayEvent> day_events;
};

// The preview site a host belongs to ("Gmail", "Google Calendar"), empty for any other host
// (previewSite() in src/shared/tabs.ts).
std::string PreviewSite(std::string_view host);
// The hidden page a Calendar row's card reads today's events from, on the account the tab is signed in as (/u/N/ in
// the path), in the default desktop user agent: Google Calendar's day view of today (/calendar/u/N/r/day), which
// draws as a top-level page, unlike the companion view Google draws only inside its side panel. Empty for any other
// page (Meet has no card) and for an account that cannot be read; Gmail's card is the mail card.
std::string LivePreviewUrl(std::string_view page_url);
// When Google Calendar rows read their dated icon and next event again: the start of the next local date after
// `now`, on a 23, 24 or 25 hour day alike, and never sooner than a minute from `now`.
base::Time NextCalendarDay(base::Time now);
// The size the hidden day page lays out at, a desktop window's, so Google draws its regular day view (the
// hour grid and every chip); empty for any URL LivePreviewUrl() does not give.
inline constexpr gfx::Size kLivePreviewDayViewport(1024, 768);
gfx::Size LivePreviewCardViewport(std::string_view live_url);

// Gmail's card, 239 wide; 64 tall for one or two lines ("No unread emails, you can exhale!"), else a
// 30 tall header and a 44 tall row per message inside 6 points of padding (mailCardHeight() in src/shared/tabs.ts).
inline constexpr int kMailCardWidth = 239;
inline constexpr int kMailCardShortHeight = 64;
inline constexpr int kMailCardHeader = 30;
inline constexpr int kMailCardRow = 44;
inline constexpr int kMailCardPad = 6;
int MailCardHeight(size_t rows);

// The unread count in a page title, "(3) Inbox"; 0 without one (unreadCount() in src/shared/tabs.ts).
int UnreadCount(std::string_view title);

// The count in Gmail's inbox title in any language while `url` is a Gmail account's inbox view,
// "<label> (N) - <address> - <product>" ("Inbox (3) - me@x.com - Gmail", "Posteingang (1.234) - ...",
// "Recibidos (1 234) - me@acme.com - Acme Mail"), 0 for "<label> - <address> - <product>", nullopt
// for any other title or view: a message, search, label, settings or compose view says nothing (gmailTitleUnread() in
// src/shared/tabs.ts).
std::optional<int> GmailTitleUnread(std::string_view url,
                                    std::string_view title);

// What a Gmail row's tile dot and hover card both show (gmailUnread() in src/shared/tabs.ts).
struct GmailShown {
  // The count; nullopt for no dot and the plain card. The dot is on when it is above 0.
  std::optional<int> unread;
  // "feed" (the card lists the feed's messages) or "title"; empty without a count.
  std::string source;
  // The title is newer than the feed's answer and disagrees: the feed is read again now.
  bool ask_feed = false;
};

// The newer of a Gmail row's two sources decides: `feed`, a fresh answer for the row's own account that arrived at
// `feed_at`, and `title`, a live page's GmailTitleUnread that last changed at `title_at`. The feed decides when it is
// newer, as new, or agrees with the title. A newer title that disagrees shows its count and asks the feed again. A
// title alone shows its count only above 0, so the card never claims zero on a title alone.
GmailShown GmailUnreadShown(std::optional<int> feed,
                            base::TimeTicks feed_at,
                            std::optional<int> title,
                            base::TimeTicks title_at);

HoverCardModel BuildHoverCard(const HoverCardInput& input);
// Hung 11 right of and 12 below the pointer (the anchor's origin; the frame sends a zero-size rect at the pointer),
// less the view's shadow margin, kept inside the window. hoverCardRect() in src/shared/tabs.ts.
gfx::Rect HoverCardRect(const gfx::Size& content,
                        const gfx::Rect& anchor,
                        const HoverCardModel& model);

// The part of a `content`-sized window the top overlay needs for `surfaces`, its top-layer surfaces besides the
// command bar (no TS twin): while every one is a passive surface with a rect (the tweak editor
// docked over the page card), the union of their rects inside the window, so the page and the sidebar beside them
// take clicks. Nullopt, the whole window, for anything else: a prompt, a menu, a surface without a rect, none.
std::optional<gfx::Rect> PassiveTopOverlayRect(
    const gfx::Size& content,
    const std::vector<OverlaySurfaceSnapshot>& surfaces);

// middleTruncate() and hostAndPath() of src/shared/tabs.ts.
std::string MiddleTruncate(const std::string& text, size_t max);
std::string HostAndPath(const std::string& url);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_OVERLAY_RECTS_H_
