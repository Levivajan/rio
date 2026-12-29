// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_overlay_rects.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "base/test/icu_test_util.h"
#include "base/test/scoped_libc_timezone_override.h"
#include "base/time/time.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "testing/gtest/include/gtest/gtest.h"

// The cases of src/shared/tabs.test.ts (hover card model, middle truncation, chips), and the switcher and toast
// rects.
namespace clu {
namespace {

TEST(CluOverlayRectsTest, ToastSitsTopRightOneAtATime) {
  // The default card (sidebar 214, 10 inset): the toast 18 below the window's top and 16 in from its right.
  const gfx::Rect card(214, 10, 1280 - 214 - 10, 800 - 20);
  EXPECT_EQ(ToastRect(card, 1), gfx::Rect(952, 10, 320, 60));
  EXPECT_EQ(ToastRect(card, 9).height(), 44 + 16);
}

// Every toast is placed from the page card, so its 44 point card stays inside the page card wherever it is.
TEST(CluOverlayRectsTest, ToastStaysInsideThePageCard) {
  for (const gfx::Rect& card :
       {gfx::Rect(214, 10, 1056, 780), gfx::Rect(214, 50, 1056, 740),
        gfx::Rect(4, 0, 1276, 800), gfx::Rect(0, 0, 1280, 800),
        gfx::Rect(214, 10, 200, 300)}) {
    const gfx::Rect view = ToastRect(card, 1);
    gfx::Rect toast = view;
    toast.Inset(kToastPad);
    EXPECT_TRUE(card.Contains(toast)) << card.ToString();
    EXPECT_EQ(toast.y(), card.y() + kToastInsetTop) << card.ToString();
    EXPECT_EQ(toast.right(), card.right() - kToastInsetRight)
        << card.ToString();
    EXPECT_GE(view.y(), 0);
  }
}

TEST(CluOverlayRectsTest, SwitcherIsCenteredAndShrinksToFit) {
  const gfx::Rect five = SwitcherRect(gfx::Size(1280, 800), 5);
  EXPECT_EQ(five.width(), 5 * 176 + 4 * 10 + 40);
  EXPECT_EQ(five.height(), 170);
  EXPECT_EQ(five.x(), (1280 - five.width()) / 2);
  EXPECT_EQ(SwitcherRect(gfx::Size(400, 100), 5), gfx::Rect(16, 0, 368, 100));
}

TEST(CluOverlayRectsTest, MiddleTruncateKeepsBothEnds) {
  EXPECT_EQ(MiddleTruncate("abcdefghij", 5), "ab…ij");
  EXPECT_EQ(MiddleTruncate("short", 10), "short");
  EXPECT_EQ(MiddleTruncate("abc", 1), "…");
}

TEST(CluOverlayRectsTest, HostAndPathDropsSchemeQueryAndWww) {
  EXPECT_EQ(HostAndPath("https://www.a.test/p/q?x=1#f"), "a.test/p/q");
  EXPECT_EQ(HostAndPath("https://a.test/"), "a.test");
  EXPECT_EQ(HostAndPath("not a url"), "not a url");
  // Rio's own pages read by host, as the URL pill shows them.
  EXPECT_EQ(HostAndPath("rio://settings/"), "rio://settings");
  EXPECT_EQ(HostAndPath("rio://history/?q=a"), "rio://history");
  EXPECT_EQ(HostAndPath("rio://about"), "rio://about");
}

TEST(CluOverlayRectsTest, HoverCardChipsAndHeight) {
  HoverCardInput input;
  input.title = "Inbox";
  input.url = "https://mail.test/";
  input.muted = true;
  input.audible = true;
  input.lifecycle = "unloaded";
  const HoverCardModel m = BuildHoverCard(input);
  EXPECT_EQ(m.chips, (std::vector<std::string>{"Muted", "Asleep"}));
  EXPECT_EQ(m.title_lines, 1);
  EXPECT_EQ(m.width, 320 + 2 * 8);
  EXPECT_EQ(m.height, 28 + 2 * 8);

  input.title = std::string(40, 'x');
  input.muted = false;
  input.lifecycle = "live";
  input.off_pinned = true;
  input.pinned_url = "https://mail.test/home";
  const HoverCardModel two = BuildHoverCard(input);
  EXPECT_EQ(two.title_lines, 1);
  EXPECT_EQ(two.chips, std::vector<std::string>{"Playing"});
  EXPECT_EQ(two.pinned, "mail.test/home");
  EXPECT_EQ(two.height, m.height);
}

// Gmail's card is the mail card, loaded or asleep, never a live page. With the feed it shows the feed's count and its
// newest messages (at most 5) and grows a 44 tall row per message; with no unread mail it is the 64 tall two-line
// card.
TEST(CluOverlayRectsTest, GmailCardComesFromTheFeed) {
  HoverCardInput input;
  input.title = "Inbox (12) - me@example.com - Mail";
  input.url = "https://mail.google.com/mail/u/0/#inbox";
  input.audible = true;
  input.lifecycle = "unloaded";
  GmailUnread mail;
  mail.count = 40;
  for (int i = 0; i < 5; ++i) {
    mail.items.push_back({"Sender", "Subject", "2026-11-10T10:00:00Z",
                          "https://mail.google.com/mail?message_id=1"});
  }
  input.mail = mail;
  HoverCardModel m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "mail");
  EXPECT_EQ(m.site, "Gmail");
  EXPECT_EQ(m.mail_source, "feed");
  // The feed's count, not the stored title's.
  EXPECT_EQ(m.unread, 40);
  EXPECT_EQ(m.mail_items.size(), 5u);
  EXPECT_TRUE(m.chips.empty());
  EXPECT_EQ(m.width, 239 + 2 * 8);
  EXPECT_EQ(m.height, 6 + 30 + 5 * 44 + 6 + 2 * 8);
  input.mail->count = 3;
  input.mail->items.resize(3);
  EXPECT_EQ(BuildHoverCard(input).height, 6 + 30 + 3 * 44 + 6 + 2 * 8);
  // No unread mail: the two-line card, even though the old title says 12.
  input.mail = GmailUnread();
  m = BuildHoverCard(input);
  EXPECT_EQ(m.unread, 0);
  EXPECT_TRUE(m.mail_items.empty());
  EXPECT_EQ(m.height, 64 + 2 * 8);
  EXPECT_EQ(LivePreviewUrl(input.url), "");
}

// With no feed answer the card shows the live page's title count (the count-only card). A title with no
// count, or no title count (an asleep row, another page), gives the plain card, never "No unread emails" and never the
// Gmail page.
TEST(CluOverlayRectsTest, GmailCardFallsBackToTheTitle) {
  HoverCardInput input;
  input.url = "https://mail.google.com/mail/u/1/#inbox";
  input.title_unread =
      GmailTitleUnread(input.url, "Inbox (37) - me@example.com - Gmail");
  HoverCardModel m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "mail");
  EXPECT_EQ(m.mail_source, "title");
  EXPECT_EQ(m.unread, 37);
  EXPECT_EQ(m.height, 64 + 2 * 8);
  for (const std::optional<int> title_unread :
       {std::optional<int>(0), std::optional<int>()}) {
    input.title_unread = title_unread;
    m = BuildHoverCard(input);
    EXPECT_EQ(m.kind, "title");
    EXPECT_TRUE(m.site.empty());
    EXPECT_TRUE(m.mail_source.empty());
    EXPECT_EQ(m.height, 28 + 2 * 8);
  }
  // The feed's zero, newer than the title, is a zero.
  input.title_unread = 0;
  input.title_at = base::TimeTicks() + base::Seconds(1);
  input.mail_at = base::TimeTicks() + base::Seconds(2);
  input.mail = GmailUnread();
  m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "mail");
  EXPECT_EQ(m.mail_source, "feed");
  EXPECT_EQ(m.unread, 0);
  // A newer title that disagrees shows its count without the feed's messages.
  input.mail->count = 2;
  input.mail->items.resize(2);
  input.title_unread = 5;
  input.title_at = base::TimeTicks() + base::Seconds(3);
  m = BuildHoverCard(input);
  EXPECT_EQ(m.mail_source, "title");
  EXPECT_EQ(m.unread, 5);
  EXPECT_TRUE(m.mail_items.empty());
}

// A Calendar row whose events are known gets the 240 x 257 day card named for its site (previewSite() in
// src/shared/tabs.ts); other sites, other schemes and junk keep the pill.
TEST(CluOverlayRectsTest, PreviewSitesGetTheLiveCard) {
  HoverCardInput input;
  input.title = "Inbox (3) - Mail";
  input.url = "https://calendar.google.com/calendar/u/0/r/day";
  input.day_events.emplace();
  HoverCardModel m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "preview");
  EXPECT_EQ(m.width, 240 + 2 * 8);
  EXPECT_EQ(m.height, 257 + 2 * 8);
  EXPECT_EQ(BuildHoverCard(input).site, "Google Calendar");
  EXPECT_EQ(BuildHoverCard(input).unread, 0);
  // Every other site keeps the title card, Google Meet too.
  for (const char* url : {"https://meet.google.com/abc-defg-hij",
                          "https://www.notion.so/page", "https://github.com/x",
                          "https://outlook.office.com/mail/",
                          "https://example.com/", "ftp://github.com/",
                          "not a url", "https://calendar.google.com.evil.test/"}) {
    input.url = url;
    EXPECT_EQ(BuildHoverCard(input).kind, "title") << url;
  }
  // An asleep Calendar row (a restored pinned row) gets the live card as a loaded one does; an asleep Meet row
  // keeps the title card.
  input.lifecycle = "unloaded";
  input.url = "https://calendar.google.com/";
  EXPECT_EQ(BuildHoverCard(input).kind, "preview");
  input.url = "https://meet.google.com/";
  EXPECT_EQ(BuildHoverCard(input).kind, "title");
  EXPECT_TRUE(BuildHoverCard(input).site.empty());
  input.url = "https://example.com/";
  EXPECT_EQ(BuildHoverCard(input).kind, "title");
  // A Calendar page whose account cannot be read has no live page, so it keeps the pill.
  input.url = "https://calendar.google.com/calendar/u/abc/r";
  EXPECT_EQ(BuildHoverCard(input).kind, "title");
  input.url = "https://meet.google.com/u/1/?authuser=2";
  EXPECT_EQ(BuildHoverCard(input).kind, "title");
  EXPECT_EQ(PreviewSite("meet.google.com"), "");
  EXPECT_EQ(PreviewSite("www.github.com"), "");
  EXPECT_EQ(PreviewSite(""), "");
}

// A Calendar row whose events are not known yet (its day page getting ready, signed out, unreadable) gets
// the plain card, the title pill with the row's icon, never a bare frame; once they are known, the day card with them,
// an empty day too. Other rows never get the icon.
TEST(CluOverlayRectsTest, ACalendarRowWithoutItsEventsGetsThePlainCard) {
  HoverCardInput input;
  input.title = "Google Calendar - Sunday, November 15, 2026";
  input.url = "https://calendar.google.com/calendar/u/0/r/day";
  HoverCardModel m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "title");
  EXPECT_TRUE(m.icon);
  EXPECT_TRUE(m.site.empty());
  EXPECT_EQ(m.title, input.title);
  EXPECT_EQ(m.width, 320 + 2 * 8);
  EXPECT_EQ(m.height, 28 + 2 * 8);
  EXPECT_TRUE(m.day_events.empty());
  input.lifecycle = "unloaded";
  EXPECT_TRUE(BuildHoverCard(input).icon);
  input.day_events = std::vector<CalendarDayEvent>{
      {0, 1440, true, "Team offsite"}, {720, 780, false, "Executive sync"}};
  m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "preview");
  EXPECT_FALSE(m.icon);
  EXPECT_EQ(m.day_events, *input.day_events);
  EXPECT_EQ(m.width, 240 + 2 * 8);
  EXPECT_EQ(m.height, 257 + 2 * 8);
  input.day_events.emplace();
  m = BuildHoverCard(input);
  EXPECT_EQ(m.kind, "preview");
  EXPECT_TRUE(m.day_events.empty());
  for (const char* url : {"https://example.com/", "https://meet.google.com/",
                          "https://calendar.google.com/calendar/u/abc/r"}) {
    input.url = url;
    EXPECT_EQ(BuildHoverCard(input).kind, "title") << url;
    EXPECT_FALSE(BuildHoverCard(input).icon) << url;
  }
}

// The hidden day page lays out at a desktop window's size, so Google draws its regular day view; any other
// URL has no viewport.
TEST(CluOverlayRectsTest, LivePreviewCardViewportIsADesktopForTheDayPageOnly) {
  for (const char* url :
       {"https://calendar.google.com/calendar/u/0/r/day",
        "https://calendar.google.com/calendar/u/work@company.com/r/day"}) {
    EXPECT_EQ(LivePreviewCardViewport(url), gfx::Size(1024, 768)) << url;
  }
  for (const char* url :
       {"https://calendar.google.com/calendar/u/0/r", "", "junk",
        "https://calendar.google.com/calendar/u/0/companion",
        "https://calendar.google.com/calendar/u/0/r/day?x=1",
        "https://example.com/calendar/u/0/r/day"}) {
    EXPECT_TRUE(LivePreviewCardViewport(url).IsEmpty()) << url;
  }
}

// Calendar's card reads Google Calendar's day view of today for the account the row is signed in as, from
// /u/N/ in the path, whatever view or day the tab is on. Meet has no card.
TEST(CluOverlayRectsTest, LivePreviewUrlIsTheDayViewOnTheRowsAccount) {
  for (const char* url :
       {"https://calendar.google.com/calendar/u/1/r/week",
        "https://calendar.google.com/calendar/u/1/r/week/2026/11/11?pli=1#x",
        "https://calendar.google.com/calendar/u/1/r/eventedit/a%2Fb",
        "https://calendar.google.com/calendar/u/1/settings",
        "https://calendar.google.com/calendar/u/1/companion",
        "https://calendar.google.com/calendar/u/1/r/day",
        "https://calendar.google.com/calendar/r?authuser=1"}) {
    EXPECT_EQ(LivePreviewUrl(url),
              "https://calendar.google.com/calendar/u/1/r/day")
        << url;
  }
  EXPECT_EQ(LivePreviewUrl("https://calendar.google.com/"),
            "https://calendar.google.com/calendar/u/0/r/day");
  EXPECT_EQ(LivePreviewUrl("https://www.calendar.google.com/calendar/r"),
            "https://calendar.google.com/calendar/u/0/r/day");
  for (const char* url : {"https://meet.google.com/abc-defg-hij",
                          "https://meet.google.com/?authuser=2",
                          "https://meet.google.com/landing?hs=1&authuser=3",
                          "https://meet.google.com/u/1/abc-defg-hij"}) {
    EXPECT_EQ(LivePreviewUrl(url), "") << url;
  }
  // An address works as the account, as in Gmail's feed; an unrelated query key is ignored.
  EXPECT_EQ(
      LivePreviewUrl("https://calendar.google.com/calendar/u/Work@Company.com/r"),
      "https://calendar.google.com/calendar/u/work@company.com/r/day");
  EXPECT_EQ(LivePreviewUrl("https://calendar.google.com/calendar/u/3/r?xauthuser=4"),
            "https://calendar.google.com/calendar/u/3/r/day");
  // A selector that names no readable account, or two that disagree, shows no page: never another account's day.
  for (const char* url :
       {"https://calendar.google.com/calendar/u/999/",
        "https://calendar.google.com/calendar/u/1x/r",
        "https://calendar.google.com/calendar/u//r",
        "https://calendar.google.com/calendar/u/1/r?authuser=2",
        "https://calendar.google.com/calendar/u/1/r?authuser=abc"}) {
    EXPECT_EQ(LivePreviewUrl(url), "") << url;
  }
  // A Workspace /a/<domain>/ page names its account by domain, not index: no page, never account 0's day.
  for (const char* url : {"https://calendar.google.com/a/company.com/",
                          "https://calendar.google.com/calendar/a/company.com/r"}) {
    EXPECT_EQ(LivePreviewUrl(url), "") << url;
  }
  // Gmail has no live page: its card is the mail card.
  EXPECT_EQ(LivePreviewUrl("https://mail.google.com/mail/u/2/#sent"), "");
  for (const char* url :
       {"https://example.com/", "https://github.com/", "not a url", "",
        "ftp://mail.google.com/", "ftp://calendar.google.com/",
        "https://calendar.google.com.evil.test/",
        "https://meet.google.com.evil.test/?authuser=1",
        "https://evil.test/calendar/u/1/"}) {
    EXPECT_EQ(LivePreviewUrl(url), "") << url;
  }
}

// The Calendar day timer aims just past the next local midnight, on the night the clocks go back
// (a 25 hour day: now + 24 h is still the same date at 00:00:01) and the night they go forward alike, never at the
// midnight that just passed, and never less than a minute out.
TEST(CluOverlayRectsTest, NextCalendarDayIsTheNextLocalDateOnDstDays) {
  base::test::ScopedLibcTimezoneOverride libc_zone("America/New_York");
  base::test::ScopedRestoreDefaultTimezone icu_zone("America/New_York");
  const auto at = [](double seconds) {
    return base::Time::FromSecondsSinceUnixEpoch(seconds);
  };
  // 2026-11-01 00:00:01 EDT, the day the clocks go back: the next date starts 2026-11-02 00:00 EST.
  EXPECT_EQ(NextCalendarDay(at(1793505601)), at(1793595600));
  // 2026-03-08 00:00:01 EST, the day the clocks go forward: 2026-03-09 00:00 EDT.
  EXPECT_EQ(NextCalendarDay(at(1772946001)), at(1773028800));
  // 2026-11-11 16:00 EST: 2026-11-12 00:00 EST.
  EXPECT_EQ(NextCalendarDay(at(1794430800)), at(1794459600));
  // 30 seconds before midnight: the next date is that midnight, held a minute out at least.
  const base::Time late = at(1794459570);
  EXPECT_EQ(NextCalendarDay(late), late + base::Minutes(1));
  EXPECT_GT(NextCalendarDay(late), late);
}

// One rule for a Gmail row's tile dot and card (GmailUnreadShown), the same table as gmailUnread's in
// src/shared/tabs.test.ts: the newer of a fresh feed answer and a live page's title count decides both; a newer title
// that disagrees shows its count and asks the feed again; a stale, failed or missing answer leaves the title, which
// counts only above 0; an asleep row has no title count.
TEST(CluOverlayRectsTest, GmailDotAndCardFollowTheNewerSource) {
  struct Feed {
    const char* name;
    std::optional<base::TimeDelta> age;
    std::optional<int> count;
  };
  const base::TimeDelta fresh = base::Seconds(60);
  const Feed feeds[] = {
      {"fresh 3", base::Seconds(10), 3},
      {"fresh 0", base::Seconds(10), 0},
      {"stale", base::Seconds(61), 3},
      {"failed", base::Seconds(5), std::nullopt},
      {"none", std::nullopt, std::nullopt},
  };
  struct Title {
    const char* text;
    std::optional<int> count;
  };
  const Title titles[] = {
      {"Inbox (3) - me@x.com - Gmail", 3},
      {"Inbox (2) - me@x.com - Gmail", 2},
      {"Inbox - me@x.com - Gmail", 0},
      {"Posteingang (3) - me@x.com - Gmail", 3},
      {"Posteingang (2) - me@x.com - Gmail", 2},
      {"Posteingang - me@x.com - Gmail", 0},
      {"Bo\xC3\xAEte de r\xC3\xA9" "ception (3) - me@x.com - Gmail", 3},
      {"Bo\xC3\xAEte de r\xC3\xA9" "ception (2) - me@x.com - Gmail", 2},
      {"Settings", std::nullopt},
      {"", std::nullopt},
  };
  const base::TimeTicks now = base::TimeTicks() + base::Hours(1);
  for (const Feed& feed : feeds) {
    for (const Title& title : titles) {
      for (const bool title_newer : {true, false}) {
        for (const char* lifecycle : {"live", "unloaded"}) {
          const GmailDotPlan plan =
              PlanGmailDot(feed.age, feed.count, false, false, fresh);
          const base::TimeTicks feed_at =
              now - feed.age.value_or(base::TimeDelta());
          const base::TimeTicks title_at =
              title_newer ? feed_at + base::Seconds(1)
                          : feed_at - base::Seconds(1);
          // The window reads the count from a live page's own title only.
          const std::optional<int> title_unread =
              std::string_view(lifecycle) == "live"
                  ? GmailTitleUnread("https://mail.google.com/mail/u/0/#inbox",
                                     title.text)
                  : std::nullopt;
          const GmailShown shown =
              GmailUnreadShown(plan.unread, feed_at, title_unread, title_at);
          HoverCardInput input;
          input.url = "https://mail.google.com/mail/u/0/#inbox";
          input.title = title.text;
          input.lifecycle = lifecycle;
          input.mail_at = feed_at;
          input.title_unread = title_unread;
          input.title_at = title_at;
          if (plan.unread) {
            input.mail = GmailUnread();
            input.mail->count = *plan.unread;
            input.mail->items.resize(static_cast<size_t>(std::min(*plan.unread, 5)));
          }
          const HoverCardModel card = BuildHoverCard(input);

          const bool feed_fresh = feed.age && *feed.age < fresh && feed.count;
          const std::optional<int> tc =
              std::string_view(lifecycle) == "live" ? title.count
                                                    : std::nullopt;
          const bool title_wins =
              feed_fresh && tc && title_newer && *tc != *feed.count;
          const std::optional<int> want =
              title_wins   ? tc
              : feed_fresh ? feed.count
              : tc && *tc > 0 ? tc
                              : std::nullopt;
          SCOPED_TRACE(testing::Message()
                       << feed.name << " / " << title.text << " / "
                       << (title_newer ? "title newer" : "title older")
                       << " / " << lifecycle);
          EXPECT_EQ(title_unread, tc);
          EXPECT_EQ(shown.unread, want);
          EXPECT_EQ(shown.ask_feed, title_wins);
          EXPECT_EQ(shown.source,
                    !want ? "" : feed_fresh && !title_wins ? "feed" : "title");
          // The card shows the dot's count, and lists the feed's messages only when the feed decides.
          EXPECT_EQ(card.kind, want ? "mail" : "title");
          EXPECT_EQ(card.unread, want.value_or(0));
          EXPECT_EQ(card.mail_source, shown.source);
          EXPECT_EQ(!card.mail_items.empty(),
                    shown.source == "feed" && want.value_or(0) > 0);
          // The dot is on exactly when the card shows unread mail.
          EXPECT_EQ(want.value_or(0) > 0,
                    card.kind == "mail" && card.unread > 0);
        }
      }
    }
  }
}

// Gmail previews pass 5: the same table as "reads the count from Gmail's inbox title" in src/shared/tabs.test.ts.
TEST(CluOverlayRectsTest, GmailTitleUnreadReadsOnlyTheInboxInAnyLanguage) {
  constexpr char kInbox[] = "https://mail.google.com/mail/u/0/#inbox";
  struct Row {
    std::string title;
    std::optional<int> count;
  };
  const Row rows[] = {
      {"Inbox (3) - me@x.com - Gmail", 3},
      {"Inbox (99+) - me@x.com - Gmail", 99},
      {"Inbox (1,234) - me@x.com - Gmail", 1234},
      {"Posteingang (1.234) - me@x.com - Gmail", 1234},
      {"Recibidos (3) - me@x.com - Gmail", 3},
      {"Inbox (0) - me@x.com - Gmail", 0},
      {"Inbox - me@x.com - Gmail", 0},
      // Digit groups with a space, a no-break, narrow no-break or thin space, or an apostrophe.
      {"Bo\xC3\xAEte de r\xC3\xA9" "ception (1 234) - moi@x.com - Gmail", 1234},
      {"Bo\xC3\xAEte de r\xC3\xA9" "ception (1\xC2\xA0" "234) - moi@x.com - Gmail",
       1234},
      {"Bo\xC3\xAEte de r\xC3\xA9" "ception (1\xE2\x80\xAF" "234) - moi@x.com - Gmail",
       1234},
      {"Bo\xC3\xAEte de r\xC3\xA9" "ception (1\xE2\x80\x89" "234) - moi@x.com - Gmail",
       1234},
      {"Posteingang (1'234) - me@x.com - Gmail", 1234},
      {"Posteingang (1\xE2\x80\x99" "234) - me@x.com - Gmail", 1234},
      // A Workspace brand after the address.
      {"Inbox (3) - me@acme.com - Acme Mail", 3},
      {"Inbox - me@acme.com - Acme Mail", 0},
      {"Inbox (3) - me@x.com - Gmail Help", 3},
      // Junk counts say nothing.
      {"Inbox (3)x - me@x.com - Gmail", std::nullopt},
      {"Inbox (x) - me@x.com - Gmail", std::nullopt},
      {"Inbox (1,) - me@x.com - Gmail", std::nullopt},
      {"Inbox (,1) - me@x.com - Gmail", std::nullopt},
      {"Inbox (1,,234) - me@x.com - Gmail", std::nullopt},
      {"Inbox (1\xC2\xA0) - me@x.com - Gmail", std::nullopt},
      {"Inbox (1234567) - me@x.com - Gmail", std::nullopt},
      {"Inbox (" + std::string(400, '1') + ") - me@x.com - Gmail",
       std::nullopt},
      // Not Gmail's own title.
      {"Inbox (12)", std::nullopt},
      {"(2) Gmail", std::nullopt},
      {"Inbox (3) - Gmail", std::nullopt},
      {"Inbox (3) - not an address - Gmail", std::nullopt},
      {"Inbox (3) - me@x.com - ", std::nullopt},
      {" - Gmail", std::nullopt},
      {"", std::nullopt},
  };
  for (const Row& row : rows) {
    EXPECT_EQ(GmailTitleUnread(kInbox, row.title), row.count) << row.title;
  }
  // Only the inbox view of an account is read: a message, a search, a label, settings and compose title themselves the
  // same way with their own text and their own "(N)".
  constexpr char kInvoice[] = "Invoice (2) - me@x.com - Gmail";
  struct View {
    const char* url;
    std::optional<int> count;
  };
  const View views[] = {
      {"https://mail.google.com/mail/u/0/#inbox", 2},
      {"https://mail.google.com/mail/u/0/", 2},
      {"https://mail.google.com/mail/u/0", 2},
      {"https://mail.google.com/mail/u/0/?ogbl", 2},
      {"https://mail.google.com/mail/", 2},
      {"https://mail.google.com/mail/u/me@x.com/#inbox", 2},
      {"https://mail.google.com/a/acme.com/#inbox", 2},
      {"https://mail.google.com/mail/u/0/?tab=rm&ogbl#inbox", 2},
      {"https://mail.google.com/mail/u/0/?view=cm&fs=1&to=x@y.com",
       std::nullopt},
      {"https://mail.google.com/mail?account_id=me@x.com&message_id=abc&"
       "view=conv",
       std::nullopt},
      {"https://mail.google.com/mail/u/0/?search=inbox", std::nullopt},
      {"https://mail.google.com/mail/u/0/#inbox/FMfcgzQXJGmv", std::nullopt},
      {"https://mail.google.com/mail/u/0/#search/invoice", std::nullopt},
      {"https://mail.google.com/mail/u/0/#label/Work", std::nullopt},
      {"https://mail.google.com/mail/u/0/#settings/general", std::nullopt},
      {"https://mail.google.com/mail/u/0/#inbox?compose=new", std::nullopt},
      {"https://mail.google.com/mail/u/0/#sent", std::nullopt},
      {"https://mail.google.com/mail/u/0/h/", std::nullopt},
      {"https://example.com/mail/u/0/#inbox", std::nullopt},
      {"not a url", std::nullopt},
      {"", std::nullopt},
  };
  for (const View& view : views) {
    EXPECT_EQ(GmailTitleUnread(view.url, kInvoice), view.count) << view.url;
  }
}

TEST(CluOverlayRectsTest, UnreadCountReadsTheTitleLikeTheFrame) {
  EXPECT_EQ(UnreadCount("(3) Inbox"), 3);
  EXPECT_EQ(UnreadCount("Inbox (99+)"), 99);
  EXPECT_EQ(UnreadCount("Inbox (0)"), 0);
  EXPECT_EQ(UnreadCount("f(3) x"), 0);
  EXPECT_EQ(UnreadCount("(3)x"), 0);
  EXPECT_EQ(UnreadCount("(1234567) x"), 0);
  EXPECT_EQ(UnreadCount("( ) (x) (12"), 0);
  EXPECT_EQ(UnreadCount(std::string(400, '(')), 0);
}

TEST(CluOverlayRectsTest, AnEmptyTitleFallsBackToTheHost) {
  HoverCardInput input;
  input.title = "  \x01 ";
  input.url = "https://www.a.test/x";
  EXPECT_EQ(BuildHoverCard(input).title, "a.test");
}

TEST(CluOverlayRectsTest, HoverCardRectHangsFromThePointerInsideTheWindow) {
  HoverCardModel m;
  m.width = 336;
  m.height = 44;
  EXPECT_EQ(HoverCardRect(gfx::Size(1280, 800), gfx::Rect(100, 400, 0, 0), m),
            gfx::Rect(103, 404, 336, 44));
  EXPECT_EQ(HoverCardRect(gfx::Size(1280, 800), gfx::Rect(1270, 795, 0, 0), m),
            gfx::Rect(944, 756, 336, 44));
}

// The tweak editor's top overlay covers only the editor, so the page beside it takes clicks;
// anything else in the top layer covers the window.
TEST(CluOverlayRectsTest, ThePassiveTopOverlayCoversOnlyItsSurfaces) {
  const gfx::Size window(1280, 800);
  OverlaySurfaceSnapshot editor;
  editor.surface = "tweak-editor";
  editor.modality = "passive";
  editor.rect = gfx::Rect(890, 10, 380, 780);
  EXPECT_EQ(PassiveTopOverlayRect(window, {editor}), gfx::Rect(890, 10, 380, 780));
  // Kept inside the window.
  editor.rect = gfx::Rect(1100, -20, 380, 900);
  EXPECT_EQ(PassiveTopOverlayRect(window, {editor}), gfx::Rect(1100, 0, 180, 800));
  // Nothing open, an editor with no rect or an empty one, or one off the window: the whole window.
  EXPECT_EQ(PassiveTopOverlayRect(window, {}), std::nullopt);
  editor.rect = std::nullopt;
  EXPECT_EQ(PassiveTopOverlayRect(window, {editor}), std::nullopt);
  editor.rect = gfx::Rect(890, 10, 0, 780);
  EXPECT_EQ(PassiveTopOverlayRect(window, {editor}), std::nullopt);
  editor.rect = gfx::Rect(2000, 10, 380, 780);
  EXPECT_EQ(PassiveTopOverlayRect(window, {editor}), std::nullopt);
  // A menu, a dialog or a prompt beside it covers the window again.
  editor.rect = gfx::Rect(890, 10, 380, 780);
  OverlaySurfaceSnapshot menu;
  menu.surface = "site-controls";
  menu.modality = "light-dismiss";
  menu.rect = gfx::Rect(20, 40, 300, 400);
  EXPECT_EQ(PassiveTopOverlayRect(window, {editor, menu}), std::nullopt);
  OverlaySurfaceSnapshot dialog;
  dialog.surface = "confirm";
  EXPECT_EQ(PassiveTopOverlayRect(window, {dialog}), std::nullopt);
}

// The same table as hoverCardModel's in src/shared/tabs.test.ts: BuildHoverCard and its TS mirror agree on the kind
// for readable and unreadable Calendar and Gmail rows and for Meet rows, which have no card. An unreadable
// account keeps the title pill.
TEST(CluOverlayRectsTest, HoverCardKindFollowsTheReadableAccount) {
  struct Row {
    const char* url;
    const char* live;
    const char* kind;
  };
  for (const Row& row : {
           Row{"https://calendar.google.com/calendar/u/1/r/week",
               "https://calendar.google.com/calendar/u/1/r/day", "preview"},
           Row{"https://calendar.google.com/",
               "https://calendar.google.com/calendar/u/0/r/day", "preview"},
           Row{"https://calendar.google.com/calendar/u/Work@Company.com/r",
               "https://calendar.google.com/calendar/u/work@company.com/r/day",
               "preview"},
           Row{"https://meet.google.com/abc-defg-hij?authuser=2", "", "title"},
           Row{"https://meet.google.com/?account_id=work%40company.com", "",
               "title"},
           Row{"https://calendar.google.com/calendar/u/1/r?authuser=2", "", "title"},
           Row{"https://calendar.google.com/calendar/u/abc/r", "", "title"},
           Row{"https://calendar.google.com/a/company.com/", "", "title"},
           Row{"https://calendar.google.com/calendar/a/company.com/r", "", "title"},
           Row{"https://meet.google.com/?authuser=abc", "", "title"},
           Row{"https://meet.google.com/?authuser=1&authuser=2", "", "title"},
           Row{"https://meet.google.com/?authuser=1&account_id=2", "", "title"},
           Row{"https://mail.google.com/mail/u/1/#inbox", "", "title"},
           Row{"https://mail.google.com/a/company.com/", "", "title"},
           Row{"https://mail.google.com/mail/u/1/?authuser=2", "", "title"},
       }) {
    EXPECT_EQ(LivePreviewUrl(row.url), row.live) << row.url;
    HoverCardInput input;
    input.title = "(3) Inbox";
    input.url = row.url;
    input.lifecycle = "unloaded";
    input.day_events.emplace();
    const HoverCardModel m = BuildHoverCard(input);
    EXPECT_EQ(m.kind, row.kind) << row.url;
    if (std::string(row.kind) == "title") {
      EXPECT_TRUE(m.site.empty()) << row.url;
      EXPECT_EQ(m.height, 28 + 2 * 8) << row.url;
    }
  }
}

}  // namespace
}  // namespace clu
