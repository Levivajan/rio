// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_live_feed.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace clu {
namespace {

// The data decoder's XML tree, written as JSON.
base::Value Xml(std::string_view json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  EXPECT_TRUE(value) << json;
  return value ? std::move(*value) : base::Value();
}

std::string Text(std::string_view tag, std::string_view text) {
  return base::StrCat({R"({"type":"element","tag":")", tag,
                       R"(","children":[{"type":"text","text":")", text,
                       R"("}]})"});
}

GURL Base() {
  return GURL("https://news.test/feed.xml");
}

TEST(CluLiveFeedTest, ReadsRssItems) {
  const base::Value rss = Xml(base::StrCat(
      {R"({"type":"element","tag":"rss","children":[{"type":"element","tag":"channel","children":[)",
       Text("title", "  News \\n Test "), ",",
       R"({"type":"element","tag":"item","children":[)", Text("title", "One"), ",",
       Text("link", "https://news.test/1"), "]},",
       // No link: a permalink guid.
       R"({"type":"element","tag":"item","children":[)", Text("title", "Two"), ",",
       R"({"type":"element","tag":"guid","children":[{"type":"text","text":"https://news.test/2"}]}]},)",
       // Junk: a script link, a duplicate, an item with nothing.
       R"({"type":"element","tag":"item","children":[)", Text("link", "javascript:alert(1)"), "]},",
       R"({"type":"element","tag":"item","children":[)", Text("link", "https://news.test/1"), "]},",
       R"({"type":"element","tag":"item"},)",
       // No title: the URL stands in. A relative link resolves against the feed.
       R"({"type":"element","tag":"item","children":[)", Text("link", "/3"), "]}",
       "]}]}"}));
  const std::optional<LiveFeed> feed = ParseLiveFeed(rss, Base());
  ASSERT_TRUE(feed);
  EXPECT_EQ(feed->title, "News Test");
  EXPECT_EQ(feed->items,
            (std::vector<LiveFeedItem>{{"https://news.test/1", "One"},
                                       {"https://news.test/2", "Two"},
                                       {"https://news.test/3", "https://news.test/3"}}));
}

TEST(CluLiveFeedTest, ReadsAtomEntriesAndKeepsTwenty) {
  std::string entries;
  for (int i = 0; i < 25; ++i) {
    entries += base::StrCat(
        {i ? "," : "", R"({"type":"element","tag":"entry","children":[)",
         Text("title", base::StrCat({"v", base::NumberToString(i)})), ",",
         R"({"type":"element","tag":"link","attributes":{"rel":"self","href":"https://x.test/self"}},)",
         R"({"type":"element","tag":"link","attributes":{"rel":"alternate","href":"https://github.com/o/r/releases/tag/v)",
         base::NumberToString(i), R"("}}]})"});
  }
  const base::Value atom = Xml(base::StrCat(
      {R"({"type":"element","tag":"feed","children":[)",
       Text("title", "Release notes from r"), ",", entries, "]}"}));
  const std::optional<LiveFeed> feed = ParseLiveFeed(atom, GURL());
  ASSERT_TRUE(feed);
  EXPECT_EQ(feed->title, "Release notes from r");
  ASSERT_EQ(feed->items.size(), kMaxLiveFolderItems);
  EXPECT_EQ(feed->items[0],
            (LiveFeedItem{"https://github.com/o/r/releases/tag/v0", "v0"}));
}

TEST(CluLiveFeedTest, ReadsRdfAndRefusesWhatIsNoFeed) {
  const base::Value rdf = Xml(base::StrCat(
      {R"({"type":"element","tag":"rdf:RDF","children":[{"type":"element","tag":"channel","children":[)",
       Text("title", "Old"), R"(]},{"type":"element","tag":"item","children":[)",
       Text("title", "A"), ",", Text("link", "http://old.test/a"), "]}]}"}));
  const std::optional<LiveFeed> feed = ParseLiveFeed(rdf, GURL());
  ASSERT_TRUE(feed);
  EXPECT_EQ(feed->items, (std::vector<LiveFeedItem>{{"http://old.test/a", "A"}}));

  EXPECT_FALSE(ParseLiveFeed(Xml(R"({"type":"element","tag":"html"})"), GURL()));
  EXPECT_FALSE(ParseLiveFeed(Xml(R"({"type":"element","tag":"rss"})"), GURL()));
  EXPECT_FALSE(ParseLiveFeed(base::Value("rss"), GURL()));
  EXPECT_FALSE(ParseLiveFeed(base::Value(), GURL()));
}

TEST(CluLiveFeedTest, SourcesNameTheirFeed) {
  EXPECT_EQ(LiveFolderFeedUrl(kLiveFeed, "news.test/feed.xml"),
            GURL("https://news.test/feed.xml"));
  EXPECT_EQ(LiveFolderFeedUrl(kLiveFeed, " http://news.test/rss#top "),
            GURL("http://news.test/rss"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveFeed, "file:///etc/hosts"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveFeed, "javascript:alert(1)"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveFeed, "https://user:pw@news.test/"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveFeed, "not a url"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveFeed, ""));

  EXPECT_EQ(LiveFolderFeedUrl(kLiveGithubReleases, "chromium/chromium"),
            GURL("https://github.com/chromium/chromium/releases.atom"));
  EXPECT_EQ(LiveFolderFeedUrl(kLiveGithubCommits,
                              "https://github.com/a-b/c.d.git/tree/main"),
            GURL("https://github.com/a-b/c.d/commits.atom"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveGithubReleases, "just-one"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveGithubReleases, "../etc/passwd"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveGithubReleases, "a b/c"));
  EXPECT_FALSE(LiveFolderFeedUrl("githubPulls", "o/r"));
  EXPECT_FALSE(LiveFolderFeedUrl(kLiveFeed, std::string(5000, 'a')));

  EXPECT_EQ(LiveFolderName(kLiveGithubReleases,
                           GURL("https://github.com/o/r/releases.atom")),
            "o/r Releases");
  EXPECT_EQ(LiveFolderName(kLiveFeed, GURL("https://www.news.test/feed")),
            "news.test");
}

TEST(CluLiveFeedTest, PlanPutsNewEntriesOnTopAndKeepsOpenRows) {
  const std::vector<LiveRow> rows = {{"r1", "https://a.test/1", false},
                                     {"r2", "https://a.test/2", false},
                                     {"r3", "https://a.test/3", true}};
  const std::vector<LiveFeedItem> items = {{"https://a.test/5", "five"},
                                           {"https://a.test/4", "four"},
                                           {"https://a.test/1", "one"}};
  const LiveFolderPlan plan = PlanLiveFolder(rows, items);
  // 2 left the feed; 3 left too but its page is open.
  EXPECT_EQ(plan.remove, (std::vector<std::string>{"r2"}));
  ASSERT_EQ(plan.insert.size(), 2u);
  EXPECT_EQ(plan.insert[0], (std::pair<int, LiveFeedItem>{0, items[0]}));
  EXPECT_EQ(plan.insert[1], (std::pair<int, LiveFeedItem>{1, items[1]}));
  // Nothing new: nothing to do.
  const LiveFolderPlan same = PlanLiveFolder(
      {{"r5", "https://a.test/5", false}}, {{"https://a.test/5", "five"}});
  EXPECT_TRUE(same.remove.empty());
  EXPECT_TRUE(same.insert.empty());
}

// A Gmail Atom feed entry, as the data decoder returns it.
std::string MailEntry(std::string_view title,
                      std::string_view author,
                      std::string_view issued,
                      std::string_view href) {
  return base::StrCat(
      {R"({"type":"element","tag":"entry","children":[)", Text("title", title),
       ",", Text("issued", issued), ",",
       R"({"type":"element","tag":"link","attributes":{"rel":"alternate","href":")",
       href, R"("}},)",
       R"({"type":"element","tag":"author","children":[)", Text("name", author),
       ",", Text("email", "a@mail.test"), "]}]}"});
}

std::string MailFeed(std::string_view fullcount, std::string_view entries) {
  return base::StrCat(
      {R"({"type":"element","tag":"feed","attributes":{"version":"0.3"},"children":[)",
       Text("title", "Gmail - Inbox for test@mail.test"), ",",
       Text("fullcount", fullcount), entries.empty() ? "" : ",", entries,
       "]}"});
}

TEST(CluLiveFeedTest, GmailFeedWithNoUnreadMail) {
  const std::optional<GmailUnread> unread =
      ParseGmailFeed(Xml(MailFeed("0", "")));
  ASSERT_TRUE(unread);
  EXPECT_EQ(unread->count, 0);
  EXPECT_TRUE(unread->items.empty());
  EXPECT_EQ(unread->account, "test@mail.test");
}

TEST(CluLiveFeedTest, GmailFeedListsUnreadMailNewestFirst) {
  const std::string feed = MailFeed(
      "3",
      base::StrCat(
          {MailEntry("Older", "Ann", "2026-11-10T08:00:00Z",
                     "https://mail.google.com/mail?message_id=1&amp;view=conv"),
           ",",
           MailEntry("Newest", "Bo", "2026-11-10T19:59:00Z",
                     "https://mail.google.com/mail?message_id=2"),
           ",",
           // A link off Gmail opens nothing; the message still lists.
           MailEntry("Middle", "Cy", "2026-11-10T12:00:00Z",
                     "https://evil.test/phish")}));
  const std::optional<GmailUnread> unread = ParseGmailFeed(Xml(feed));
  ASSERT_TRUE(unread);
  EXPECT_EQ(unread->count, 3);
  ASSERT_EQ(unread->items.size(), 3u);
  EXPECT_EQ(unread->items[0],
            (GmailUnreadItem{"Bo", "Newest", "2026-11-10T19:59:00Z",
                             "https://mail.google.com/mail?message_id=2"}));
  EXPECT_EQ(unread->items[1].title, "Middle");
  EXPECT_EQ(unread->items[1].url, "");
  EXPECT_EQ(unread->items[2].author, "Ann");
}

TEST(CluLiveFeedTest, GmailFeedKeepsTheFullCountAndFiveNewest) {
  std::string entries;
  for (int i = 0; i < 20; ++i) {
    const std::string n = base::NumberToString(10 + i);
    entries += base::StrCat(
        {i ? "," : "",
         MailEntry("Mail " + n, "Sender " + n,
                   "2026-11-10T" + n + ":00:00Z",
                   "https://mail.google.com/mail?message_id=" + n)});
  }
  const std::optional<GmailUnread> unread =
      ParseGmailFeed(Xml(MailFeed("40", entries)));
  ASSERT_TRUE(unread);
  EXPECT_EQ(unread->count, 40);
  ASSERT_EQ(unread->items.size(), kMaxGmailUnreadItems);
  EXPECT_EQ(unread->items.front().title, "Mail 29");
  EXPECT_EQ(unread->items.back().title, "Mail 25");
  // A count below the entries listed is the entries'.
  EXPECT_EQ(ParseGmailFeed(Xml(MailFeed("1", entries)))->count, 20);
}

TEST(CluLiveFeedTest, GmailFeedRejectsAnythingElse) {
  // A sign-in page, an RSS feed, a feed without or with a junk count.
  EXPECT_FALSE(ParseGmailFeed(Xml(
      R"({"type":"element","tag":"html","children":[]})")));
  EXPECT_FALSE(ParseGmailFeed(Xml(base::StrCat(
      {R"({"type":"element","tag":"rss","children":[)", Text("fullcount", "3"),
       "]}"}))));
  EXPECT_FALSE(ParseGmailFeed(Xml(
      R"({"type":"element","tag":"feed","children":[]})")));
  EXPECT_FALSE(ParseGmailFeed(Xml(MailFeed("lots", ""))));
  EXPECT_FALSE(ParseGmailFeed(Xml(MailFeed("-2", ""))));
  EXPECT_FALSE(ParseGmailFeed(base::Value()));
}

// The account rule Gmail's feed and Calendar's and Meet's preview cards share.
TEST(CluLiveFeedTest, GoogleAccountReadsThePathThenTheQuery) {
  EXPECT_EQ(GoogleAccount(GURL("https://calendar.google.com/calendar/u/1/r")),
            "1");
  EXPECT_EQ(GoogleAccount(GURL("https://calendar.google.com/calendar/r")), "0");
  EXPECT_EQ(GoogleAccount(GURL("https://meet.google.com/abc-defg-hij?authuser=3")),
            "3");
  EXPECT_EQ(GoogleAccount(GURL("https://meet.google.com/?hs=1&authuser=Me%40X.com")),
            "me@x.com");
  EXPECT_EQ(GoogleAccount(GURL("https://calendar.google.com/calendar/u/2/?authuser=2")),
            "2");
  for (const char* junk : {"https://calendar.google.com/calendar/u/123/",
                           "https://calendar.google.com/calendar/u//r",
                           "https://calendar.google.com/calendar/u/1/?authuser=2",
                           "https://meet.google.com/?authuser=",
                           "https://meet.google.com/?authuser=a@b@c"}) {
    EXPECT_FALSE(GoogleAccount(GURL(junk)).has_value()) << junk;
  }
  // The Gmail feed's account_id= counts on every Google page; a Workspace /a/<domain>/ page names its account by
  // domain, and repeated or mixed keys that disagree name no single account.
  EXPECT_EQ(GoogleAccount(GURL("https://meet.google.com/?account_id=Me%40X.com")),
            "me@x.com");
  EXPECT_EQ(GoogleAccount(GURL("https://meet.google.com/?authuser=1&authuser=1")),
            "1");
  for (const char* unreadable :
       {"https://calendar.google.com/a/company.com/",
        "https://calendar.google.com/calendar/a/company.com/r",
        "https://calendar.google.com/calendar/a/company.com/r?authuser=0",
        "https://meet.google.com/?authuser=1&authuser=2",
        "https://meet.google.com/?authuser=1&account_id=2",
        "https://calendar.google.com/calendar/u/0/r?account_id=me@x.com"}) {
    EXPECT_FALSE(GoogleAccount(GURL(unreadable)).has_value()) << unreadable;
  }
}

TEST(CluLiveFeedTest, GmailFeedUrlFollowsTheAccount) {
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/u/1/#inbox"),
            GURL("https://mail.google.com/mail/u/1/feed/atom"));
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/#inbox"),
            GURL("https://mail.google.com/mail/u/0/feed/atom"));
  // An address or authuser= reads that account's feed; a selector that names no readable
  // account reads none, never account 0's.
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/u/Work@Company.com/#inbox"),
            GURL("https://mail.google.com/mail/u/work@company.com/feed/atom"));
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/u/work%40company.com/"),
            GURL("https://mail.google.com/mail/u/work@company.com/feed/atom"));
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/?authuser=2#inbox"),
            GURL("https://mail.google.com/mail/u/2/feed/atom"));
  EXPECT_EQ(
      GmailFeedUrl("https://mail.google.com/mail/?authuser=work%40company.com"),
      GURL("https://mail.google.com/mail/u/work@company.com/feed/atom"));
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/u/1/?authuser=1"),
            GURL("https://mail.google.com/mail/u/1/feed/atom"));
  for (const char* junk :
       {"https://mail.google.com/mail/u/123/",
        "https://mail.google.com/mail/u/abc/",
        "https://mail.google.com/mail/u//",
        "https://mail.google.com/mail/u/a@b@c/",
        "https://mail.google.com/mail/u/%3Cscript%3E@x.com/",
        "https://mail.google.com/mail/?authuser=",
        "https://mail.google.com/mail/?authuser=../../x",
        "https://mail.google.com/mail/u/1/?authuser=0",
        "https://mail.google.com/mail/u/0/?authuser=me@x.com",
        "https://mail.google.com/mail/?authuser=1&authuser=2",
        "https://mail.google.com/mail/u/1/?account_id=me@x.com",
        "https://mail.google.com/mail/?account_id=me@x.com&authuser=0",
        "https://mail.google.com/mail/?account_id=",
        "https://mail.google.com/a/company.com/#inbox",
        "https://mail.google.com/mail/a/company.com/?authuser=1"}) {
    EXPECT_FALSE(GmailFeedUrl(junk)) << junk;
  }
  // The feed's message links carry the address as account_id=, which reads that account's feed.
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail?account_id=Bob@X.com&"
                         "message_id=1&view=conv"),
            GURL("https://mail.google.com/mail/u/bob@x.com/feed/atom"));
  EXPECT_EQ(GmailFeedUrl("https://mail.google.com/mail/u/bob@x.com/"
                         "?account_id=bob%40x.com"),
            GURL("https://mail.google.com/mail/u/bob@x.com/feed/atom"));
  EXPECT_FALSE(GmailFeedUrl("https://calendar.google.com/calendar/u/1/r"));
  EXPECT_FALSE(GmailFeedUrl("javascript:alert(1)"));
  EXPECT_FALSE(GmailFeedUrl("not a url"));
}

// The address a row is signed in as, from its URL's address, else from its title; nothing when
// neither names one.
TEST(CluLiveFeedTest, GmailRowAccountReadsTheUrlThenTheTitle) {
  EXPECT_EQ(GmailRowAccount("https://mail.google.com/mail/u/Bob@X.com/", ""),
            "bob@x.com");
  EXPECT_EQ(GmailRowAccount(
                "https://mail.google.com/mail?account_id=bob@x.com&message_id=1",
                "Inbox (3) - alice@x.com - Gmail"),
            "bob@x.com");
  EXPECT_EQ(GmailRowAccount("https://mail.google.com/mail/u/0/#inbox",
                            "Inbox (3) - Alice@X.com - Gmail"),
            "alice@x.com");
  EXPECT_EQ(GmailRowAccount("https://mail.google.com/mail/u/0/#inbox",
                            "Re: from carol@x.com - alice@x.com - Gmail"),
            "alice@x.com");
  for (const char* title : {"", "Gmail", "Inbox - Mail", "Inbox (3) - Gmail",
                            "carol@x.com - Gmail - Mail"}) {
    EXPECT_FALSE(
        GmailRowAccount("https://mail.google.com/mail/u/0/#inbox", title))
        << title;
  }
  EXPECT_FALSE(GmailRowAccount("https://mail.google.com/a/company.com/",
                               "Inbox - bob@company.com - Mail"));
  EXPECT_FALSE(GmailRowAccount("https://example.com/", "Inbox - a@x.com - Gmail"));
}

// A fresh ok answer is drawn, with a recheck when it goes stale; a stale one is no count, and a favorite that shows its
// dot re-reads it, keeping the last count only while that read runs.
TEST(CluLiveFeedTest, GmailDotDrawsOnlyAFreshAnswer) {
  const base::TimeDelta fresh = base::Seconds(60);
  GmailDotPlan plan = PlanGmailDot(base::Seconds(10), 3, false, true, fresh);
  EXPECT_EQ(plan.unread, 3);
  EXPECT_FALSE(plan.read);
  EXPECT_EQ(plan.recheck, base::Seconds(50));

  // A pinned row (no reads of its own) shows a fresh answer and drops it once stale.
  plan = PlanGmailDot(base::Seconds(10), 0, false, false, fresh);
  EXPECT_EQ(plan.unread, 0);
  EXPECT_EQ(plan.recheck, base::Seconds(50));
  plan = PlanGmailDot(base::Seconds(60), 3, false, false, fresh);
  EXPECT_FALSE(plan.unread);
  EXPECT_FALSE(plan.read);
  EXPECT_FALSE(plan.recheck);

  // A stale answer on a favorite showing its dot: a re-read starts and the last count holds while it runs.
  plan = PlanGmailDot(base::Seconds(61), 3, false, true, fresh);
  EXPECT_TRUE(plan.read);
  EXPECT_EQ(plan.unread, 3);
  EXPECT_FALSE(plan.recheck);
  plan = PlanGmailDot(base::Seconds(61), 3, true, true, fresh);
  EXPECT_FALSE(plan.read);
  EXPECT_EQ(plan.unread, 3);

  // A badge-off favorite reads nothing and keeps no stale count.
  plan = PlanGmailDot(base::Seconds(61), 3, false, false, fresh);
  EXPECT_FALSE(plan.read);
  EXPECT_FALSE(plan.unread);
}

// A feed that keeps failing is re-read after a minute, then two, four and so on up to 30 minutes; PlanGmailDot with that
// delay as `fresh` waits it out before the next read.
TEST(CluLiveFeedTest, GmailRetryDelayDoublesUpTo30Minutes) {
  const base::TimeDelta first = base::Seconds(60);
  EXPECT_EQ(GmailRetryDelay(0, first), base::Minutes(1));
  EXPECT_EQ(GmailRetryDelay(1, first), base::Minutes(1));
  EXPECT_EQ(GmailRetryDelay(2, first), base::Minutes(2));
  EXPECT_EQ(GmailRetryDelay(3, first), base::Minutes(4));
  EXPECT_EQ(GmailRetryDelay(5, first), base::Minutes(16));
  EXPECT_EQ(GmailRetryDelay(6, first), base::Minutes(30));
  EXPECT_EQ(GmailRetryDelay(64, first), base::Minutes(30));
  EXPECT_EQ(GmailRetryDelay(-3, first), base::Minutes(1));
  GmailDotPlan plan = PlanGmailDot(base::Minutes(3), std::nullopt, false, true,
                                   GmailRetryDelay(3, first));
  EXPECT_FALSE(plan.read);
  EXPECT_EQ(plan.recheck, base::Minutes(1));
  plan = PlanGmailDot(base::Minutes(4), std::nullopt, false, true,
                      GmailRetryDelay(3, first));
  EXPECT_TRUE(plan.read);
}

// A feed with no ok answer yet (right after launch) re-reads after 5, 10, 20 and 40 seconds, whatever failed;
// then a lost connection waits the minute and Gmail's own failures back off from a minute, counting only the failures
// after those quick reads. Once a read has answered, failures back off as before.
TEST(CluLiveFeedTest, GmailFailedRetryIsQuickBeforeTheFirstAnswer) {
  const base::TimeDelta first = base::Seconds(60);
  EXPECT_EQ(GmailFailedRetry(1, 0, true, false, first), base::Seconds(5));
  EXPECT_EQ(GmailFailedRetry(1, 1, false, false, first), base::Seconds(5));
  EXPECT_EQ(GmailFailedRetry(2, 2, false, false, first), base::Seconds(10));
  EXPECT_EQ(GmailFailedRetry(3, 1, true, false, first), base::Seconds(20));
  EXPECT_EQ(GmailFailedRetry(4, 4, false, false, first), base::Seconds(40));
  EXPECT_EQ(GmailFailedRetry(5, 0, true, false, first), base::Minutes(1));
  EXPECT_EQ(GmailFailedRetry(5, 5, false, false, first), base::Minutes(1));
  EXPECT_EQ(GmailFailedRetry(6, 6, false, false, first), base::Minutes(2));
  // Connection failures among the quick reads leave only Gmail's own failures to back off.
  EXPECT_EQ(GmailFailedRetry(7, 2, false, false, first), base::Minutes(2));
  EXPECT_EQ(GmailFailedRetry(64, 64, false, false, first), base::Minutes(30));

  // After an ok answer: the minute for a lost connection, doubling for Gmail's failures, no quick reads.
  EXPECT_EQ(GmailFailedRetry(1, 0, true, true, first), base::Minutes(1));
  EXPECT_EQ(GmailFailedRetry(1, 1, false, true, first), base::Minutes(1));
  EXPECT_EQ(GmailFailedRetry(3, 3, false, true, first), base::Minutes(4));

  // As PlanGmailDot's `fresh`: a favorite's first failed read at launch is read again 5 seconds later.
  GmailDotPlan plan = PlanGmailDot(base::Seconds(2), std::nullopt, false, true,
                                   GmailFailedRetry(1, 0, true, false, first));
  EXPECT_FALSE(plan.read);
  EXPECT_EQ(plan.recheck, base::Seconds(3));
  plan = PlanGmailDot(base::Seconds(5), std::nullopt, false, true,
                      GmailFailedRetry(1, 0, true, false, first));
  EXPECT_TRUE(plan.read);
}

// A card that opens on a failed answer reads the feed again, however young that answer, unless that
// answer is the read it just asked for; an ok answer, and a redraw of the open card, read nothing.
TEST(CluLiveFeedTest, GmailHoverRereadsAFailedAnswer) {
  EXPECT_TRUE(GmailHoverRereads(false, false, false));
  EXPECT_FALSE(GmailHoverRereads(false, false, true));
  EXPECT_FALSE(GmailHoverRereads(false, true, false));
  EXPECT_FALSE(GmailHoverRereads(true, false, false));
}

// The title pill of a sleeping row fills in on any ok answer and stays as it is on a failed one or none. A mail
// card redraws on an ok answer, and a failed read leaves its last good mail unless the live title's count moved off it.
TEST(CluLiveFeedTest, GmailAnswerRedrawsTheOpenCard) {
  EXPECT_TRUE(GmailAnswerRedrawsCard(false, true, true, true, false));
  EXPECT_TRUE(GmailAnswerRedrawsCard(false, true, true, false, false));
  EXPECT_FALSE(GmailAnswerRedrawsCard(false, true, false, false, false));
  EXPECT_FALSE(GmailAnswerRedrawsCard(false, true, false, true, true));
  EXPECT_FALSE(GmailAnswerRedrawsCard(false, false, false, false, false));

  EXPECT_TRUE(GmailAnswerRedrawsCard(true, true, true, true, false));
  EXPECT_TRUE(GmailAnswerRedrawsCard(true, false, false, false, false));
  EXPECT_TRUE(GmailAnswerRedrawsCard(true, true, false, false, false));
  EXPECT_TRUE(GmailAnswerRedrawsCard(true, true, false, true, true));
  EXPECT_FALSE(GmailAnswerRedrawsCard(true, true, false, true, false));
}

// A failed answer (offline, a timeout, a signed-out redirect) is no count; a favorite showing its dot rechecks it and
// re-reads it once it is stale, and a favorite with no answer yet reads at once.
TEST(CluLiveFeedTest, GmailDotRereadsAFailedAnswer) {
  const base::TimeDelta fresh = base::Seconds(60);
  GmailDotPlan plan =
      PlanGmailDot(base::Seconds(5), std::nullopt, false, true, fresh);
  EXPECT_FALSE(plan.unread);
  EXPECT_FALSE(plan.read);
  EXPECT_EQ(plan.recheck, base::Seconds(55));
  plan = PlanGmailDot(base::Seconds(60), std::nullopt, false, true, fresh);
  EXPECT_TRUE(plan.read);
  EXPECT_FALSE(plan.unread);
  plan = PlanGmailDot(base::Seconds(60), std::nullopt, true, true, fresh);
  EXPECT_FALSE(plan.read);

  // A failed answer on a row that never reads by itself arms nothing.
  plan = PlanGmailDot(base::Seconds(5), std::nullopt, false, false, fresh);
  EXPECT_FALSE(plan.recheck);

  // No answer yet: a favorite showing its dot reads, nothing is drawn.
  plan = PlanGmailDot(std::nullopt, std::nullopt, false, true, fresh);
  EXPECT_TRUE(plan.read);
  EXPECT_FALSE(plan.unread);
  EXPECT_FALSE(plan.recheck);
  plan = PlanGmailDot(std::nullopt, std::nullopt, false, false, fresh);
  EXPECT_FALSE(plan.read);

  // Junk: a negative count never draws below zero.
  EXPECT_EQ(PlanGmailDot(base::Seconds(1), -4, false, true, fresh).unread, 0);
}

// The Calendar card's events, as the day events script answers them.
TEST(CluLiveFeedTest, CalendarDayKeepsTodaysEventsInOrderAndDropsJunk) {
  const base::Value answer = Xml(R"([
    {"start": 720, "end": 780, "title": "Executive sync", "allDay": false},
    {"start": 540.0, "end": 600, "title": "  Breakfast, with the team ", "allDay": false},
    {"start": 0, "end": 1440, "title": "Team offsite", "allDay": true},
    {"start": 720, "end": 750, "title": "Review"},
    {"start": 1380, "end": 1440, "title": "Deploy", "allDay": false},
    {"start": 600, "end": 600, "title": "Ends as it starts"},
    {"start": 700, "end": 650, "title": "Ends before it starts"},
    {"start": -5, "end": 30, "title": "Before midnight"},
    {"start": 1440, "end": 1440, "title": "At midnight"},
    {"start": 60, "end": 1441, "title": "Past the day"},
    {"start": 60.5, "end": 90, "title": "Half a minute"},
    {"start": "60", "end": 90, "title": "A string"},
    {"start": 60, "end": 90},
    {"start": 60, "end": 90, "title": 7},
    "junk", 3, null, []
  ])");
  const std::optional<std::vector<CalendarDayEvent>> day =
      ParseCalendarDay(answer);
  ASSERT_TRUE(day);
  const std::vector<CalendarDayEvent> want = {
      {0, 1440, true, "Team offsite"},
      {540, 600, false, "Breakfast, with the team"},
      {720, 750, false, "Review"},
      {720, 780, false, "Executive sync"},
      {1380, 1440, false, "Deploy"},
  };
  EXPECT_EQ(*day, want);

  // An all-day entry is the whole day whatever times it carries; an empty title stays (the card says so).
  EXPECT_EQ(*ParseCalendarDay(Xml(
                R"([{"start": 600, "end": 660, "title": "", "allDay": true}])")),
            (std::vector<CalendarDayEvent>{{0, 1440, true, ""}}));
  // A clear day is an empty list; anything but a list is no answer.
  EXPECT_EQ(ParseCalendarDay(Xml("[]")), std::vector<CalendarDayEvent>());
  for (std::string_view junk : {"null", "\"grid\"", "{}", "3"}) {
    EXPECT_FALSE(ParseCalendarDay(Xml(junk))) << junk;
  }

  // At most kMaxCalendarDayEvents, and titles cut at kMaxCalendarDayTitle bytes on a character's edge.
  // 200 ASCII bytes and 81 two-byte characters: 362 bytes.
  std::string title(200, 'x');
  for (int i = 0; i < 81; ++i) {
    title += "\xC3\xA9";
  }
  std::string many = "[";
  for (int i = 0; i < 60; ++i) {
    many += base::StrCat({i ? "," : "", R"({"start": )",
                          base::NumberToString(i * 10), R"(, "end": )",
                          base::NumberToString(i * 10 + 5), R"(, "title": ")",
                          title, "\"}"});
  }
  many += "]";
  const std::optional<std::vector<CalendarDayEvent>> capped =
      ParseCalendarDay(Xml(many));
  ASSERT_TRUE(capped);
  ASSERT_EQ(capped->size(), kMaxCalendarDayEvents);
  EXPECT_EQ(capped->back().start, 390);
  for (const CalendarDayEvent& event : *capped) {
    EXPECT_LE(event.title.size(), kMaxCalendarDayTitle);
    EXPECT_GE(event.title.size(), kMaxCalendarDayTitle - 1);
    EXPECT_TRUE(base::IsStringUTF8(event.title));
  }
}

// The account's zone in the answer, minutes from the Mac's; anything else is none (the Mac's clock).
TEST(CluLiveFeedTest, CalendarZoneOffsetIsWholeMinutesWithinADay) {
  const base::Value east(180);
  const base::Value west(-300.0);
  EXPECT_EQ(ParseCalendarZoneOffset(&east), 180);
  EXPECT_EQ(ParseCalendarZoneOffset(&west), -300);
  base::ListValue junk;
  junk.Append(base::Value());
  junk.Append(1441);
  junk.Append(-1441);
  junk.Append(30.5);
  junk.Append("180");
  junk.Append(base::ListValue());
  for (const base::Value& value : junk) {
    EXPECT_FALSE(ParseCalendarZoneOffset(&value)) << value;
  }
  EXPECT_FALSE(ParseCalendarZoneOffset(nullptr));

  CalendarDays days;
  const std::string key = "https://calendar.google.com/calendar/u/0";
  EXPECT_FALSE(days.ZoneOffset(key));
  days.SetZoneOffset(key, 180);
  EXPECT_EQ(days.ZoneOffset(key), 180);
  days.Forget(key);
  EXPECT_FALSE(days.ZoneOffset(key));
}

// The card shows an account's day once an answer counts: events at once, an empty day only once the
// page's day grid drew and the page has had kCalendarDayEmptyWait to draw its chips, or once it gave events before.
TEST(CluLiveFeedTest, CalendarDaysShowsADayOnceItsAnswerCounts) {
  const std::string key = "https://calendar.google.com/calendar/u/0";
  const std::vector<CalendarDayEvent> sync = {{720, 780, false, "Sync"}};
  base::Time now;
  ASSERT_TRUE(base::Time::FromLocalExploded({2026, 11, 4, 19, 11, 36, 0, 0},
                                            &now));
  CalendarDays days;
  EXPECT_FALSE(days.Find(key, now));

  // A day page whose grid drew answers no chips at first (Google draws them a moment later): plain until it waited.
  EXPECT_FALSE(days.OnAnswer(key, 1, /*grid=*/true, now, {}));
  EXPECT_FALSE(days.Find(key, now));
  EXPECT_FALSE(
      days.OnAnswer(key, 1, true, now + base::Milliseconds(1900), {}));
  EXPECT_FALSE(days.Find(key, now));
  EXPECT_TRUE(days.OnAnswer(key, 1, true, now + kCalendarDayEmptyWait, {}));
  ASSERT_TRUE(days.Find(key, now));
  EXPECT_TRUE(days.Find(key, now)->empty());

  // Events count at once, and an answer that changes nothing changes nothing.
  CalendarDays fresh;
  EXPECT_TRUE(fresh.OnAnswer(key, 1, true, now, sync));
  EXPECT_EQ(*fresh.Find(key, now), sync);
  EXPECT_FALSE(fresh.OnAnswer(key, 1, true, now + base::Seconds(2), sync));
  // Every event gone on the same page (declined, deleted) counts at once.
  EXPECT_TRUE(fresh.OnAnswer(key, 1, true, now + base::Seconds(4), {}));
  EXPECT_TRUE(fresh.Find(key, now)->empty());

  // A page shown only through the fallback is a shape the script may not know: its events count, its empty answer
  // never does, however long it waits.
  CalendarDays fallback;
  EXPECT_FALSE(fallback.OnAnswer(key, 1, /*grid=*/false, now, {}));
  EXPECT_FALSE(
      fallback.OnAnswer(key, 1, false, now + base::Minutes(5), {}));
  EXPECT_FALSE(fallback.Find(key, now));
  EXPECT_TRUE(fallback.OnAnswer(key, 1, false, now + base::Minutes(6), sync));
  EXPECT_EQ(*fallback.Find(key, now), sync);

  // A new document (a reload) keeps the day shown until it answers one that counts; its own empty wait starts over.
  EXPECT_FALSE(fresh.OnAnswer(key, 2, true, now + base::Seconds(10), {}));
  EXPECT_TRUE(fresh.Find(key, now)->empty());
  EXPECT_TRUE(fresh.OnAnswer(key, 2, true, now + base::Seconds(11), sync));
  EXPECT_EQ(*fresh.Find(key, now), sync);

  // Each account is its own day; the day it was read for ends at midnight, and Clear() starts every account over.
  EXPECT_FALSE(fresh.Find("https://calendar.google.com/calendar/u/1", now));
  EXPECT_FALSE(fresh.Find(key, now + base::Days(1)));
  EXPECT_TRUE(fresh.Find(key, now + base::Hours(12)));
  // An account signed out or sent elsewhere forgets its day; the others keep theirs.
  EXPECT_TRUE(fresh.OnAnswer("https://calendar.google.com/calendar/u/1", 1, true, now, sync));
  fresh.Forget(key);
  EXPECT_FALSE(fresh.Find(key, now));
  EXPECT_TRUE(fresh.Find("https://calendar.google.com/calendar/u/1", now));
  fresh.Clear();
  EXPECT_FALSE(fresh.Find(key, now));
}

}  // namespace
}  // namespace clu
