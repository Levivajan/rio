// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_icon_colors.h"

#include <optional>
#include <string>

#include "base/strings/string_number_conversions.h"
#include "base/strings/strcat.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace clu {
namespace {

constexpr char kDocBlue[] = "#4285f4";
constexpr char kSheetGreen[] = "#0f9d58";

std::string Doc() {
  return PageColorKey(GURL("https://docs.google.com/document/d/1/edit"));
}
std::string Sheet() {
  return PageColorKey(GURL("https://docs.google.com/spreadsheets/d/2/edit"));
}

// Review finding 1: two pages of one site keep their own icon's color, so a Sheet favorite next to a live Doc
// never rings in the Doc's blue.
TEST(CluIconColorsTest, EachPageOfASiteKeepsItsOwnColor) {
  EXPECT_NE(Doc(), Sheet());
  // The fragment is not part of the page.
  EXPECT_EQ(PageColorKey(GURL("https://docs.google.com/document/d/1/edit#heading=h.1")), Doc());
  EXPECT_EQ(PageColorKey(GURL("https://www.google.com/search?q=a")),
            "https://www.google.com/search?q=a");
  EXPECT_NE(PageColorKey(GURL("https://www.google.com/maps")),
            PageColorKey(GURL("https://www.google.com/search?q=a")));

  IconColorMemo memo;
  // The live Doc's color stays the Doc's.
  EXPECT_TRUE(memo.Keep(Doc(), kDocBlue));
  EXPECT_EQ(memo.Find(Doc()), kDocBlue);
  EXPECT_FALSE(memo.Find(Sheet()));
  // The asleep Sheet reads its own icon although the Doc already has a color.
  EXPECT_TRUE(memo.StartLookup(Sheet()));
  EXPECT_FALSE(memo.StartLookup(Sheet()));
  EXPECT_TRUE(memo.OnLookup(Sheet(), std::string(kSheetGreen)));
  EXPECT_EQ(memo.Find(Sheet()), kSheetGreen);
  EXPECT_EQ(memo.Find(Doc()), kDocBlue);
  // A live tab that moves from the Doc to the Sheet in place keeps each page's color under that page.
  EXPECT_FALSE(memo.Keep(Sheet(), kSheetGreen));
  EXPECT_EQ(memo.Find(Doc()), kDocBlue);
  // A same color again is no change; a page whose icon changed takes the new one.
  EXPECT_FALSE(memo.Keep(Doc(), kDocBlue));
  EXPECT_TRUE(memo.Keep(Doc(), "#1a73e8"));
  EXPECT_EQ(memo.Find(Doc()), "#1a73e8");
}

TEST(CluIconColorsTest, JunkPagesKeepNothing) {
  EXPECT_EQ(PageColorKey(GURL()), "");
  EXPECT_EQ(PageColorKey(GURL("not a url")), "");
  const GURL long_url(base::StrCat({"https://a.test/", std::string(2100, 'x')}));
  ASSERT_TRUE(long_url.is_valid());
  EXPECT_EQ(PageColorKey(long_url), "");

  IconColorMemo memo;
  EXPECT_FALSE(memo.StartLookup(""));
  EXPECT_FALSE(memo.Keep("", kDocBlue));
  EXPECT_FALSE(memo.Find(""));
  EXPECT_EQ(memo.colors_for_testing(), 0u);
}

// A read that found nothing is not repeated on every publish; it is repeated once the site has an icon.
TEST(CluIconColorsTest, AMissIsReadAgainOnlyWhenItsSiteGetsAnIcon) {
  IconColorMemo memo;
  const std::string inbox = PageColorKey(GURL("https://mail.test/inbox"));
  const std::string other = PageColorKey(GURL("https://other.test/"));
  ASSERT_TRUE(memo.StartLookup(inbox));
  ASSERT_TRUE(memo.StartLookup(other));
  EXPECT_FALSE(memo.OnLookup(inbox, std::nullopt));
  EXPECT_FALSE(memo.OnLookup(other, std::nullopt));
  EXPECT_FALSE(memo.StartLookup(inbox));
  EXPECT_TRUE(memo.ForgetMisses(url::Origin::Create(GURL("https://mail.test/sent"))));
  EXPECT_TRUE(memo.StartLookup(inbox));
  EXPECT_FALSE(memo.StartLookup(other));
  // A color known without a read ends the read.
  EXPECT_TRUE(memo.Keep(inbox, kDocBlue));
  EXPECT_FALSE(memo.StartLookup(inbox));
}

// bt1477 #13: an asleep favorite asked before the live page's icon reached the database read nothing. When the
// database stores an icon for the site, the miss is forgotten and the row reads again; a site with no miss asks no
// republish.
TEST(CluIconColorsTest, AnIconStoredForTheSiteLetsAnEarlierMissReadAgain) {
  IconColorMemo memo;
  const std::string asleep = PageColorKey(GURL("https://docs.test/b"));
  ASSERT_TRUE(memo.StartLookup(asleep));
  EXPECT_FALSE(memo.OnLookup(asleep, std::nullopt));
  EXPECT_FALSE(memo.StartLookup(asleep));
  EXPECT_FALSE(memo.ForgetMisses(url::Origin::Create(GURL("https://other.test/"))));
  EXPECT_FALSE(memo.StartLookup(asleep));
  EXPECT_TRUE(memo.ForgetMisses(url::Origin::Create(GURL("https://docs.test/a"))));
  EXPECT_FALSE(memo.ForgetMisses(url::Origin::Create(GURL("https://docs.test/a"))));
  EXPECT_TRUE(memo.StartLookup(asleep));
  EXPECT_TRUE(memo.OnLookup(asleep, std::string(kDocBlue)));
  EXPECT_EQ(memo.Find(asleep), kDocBlue);
}

// bt1477 #13: a read that found nothing takes another page's color on the same origin, port included, and never one
// of another origin; a read still in flight is no miss.
TEST(CluIconColorsTest, AMissFallsBackToAColorOnItsOwnOrigin) {
  IconColorMemo memo;
  const std::string asleep = PageColorKey(GURL("http://127.0.0.1:4000/tabs/icon.html?asleep"));
  ASSERT_TRUE(memo.StartLookup(asleep));
  EXPECT_FALSE(memo.Missed(asleep));
  EXPECT_FALSE(memo.OnLookup(asleep, std::nullopt));
  EXPECT_TRUE(memo.Missed(asleep));
  EXPECT_FALSE(memo.FindOnOrigin(url::Origin::Create(GURL("http://127.0.0.1:4000/"))));
  ASSERT_TRUE(memo.Keep(PageColorKey(GURL("http://127.0.0.1:4000/tabs/icon.html")), std::string(kDocBlue)));
  EXPECT_EQ(memo.FindOnOrigin(url::Origin::Create(GURL("http://127.0.0.1:4000/tabs/icon.html?asleep"))), kDocBlue);
  EXPECT_FALSE(memo.FindOnOrigin(url::Origin::Create(GURL("http://127.0.0.1:4001/"))));
  EXPECT_FALSE(memo.FindOnOrigin(url::Origin::Create(GURL("https://127.0.0.1:4000/"))));
  EXPECT_TRUE(memo.ForgetMisses(url::Origin::Create(GURL("http://127.0.0.1:4000/"))));
  // It stays a miss until its read again answers (AMissStaysAMissWhileItIsReadAgain).
  EXPECT_TRUE(memo.Missed(asleep));
}

// Review of next-1478: a miss read again after its site got an icon stays a miss until the new read answers, so an
// asleep row keeps its origin's color (AsleepColor) instead of blinking to the accent once per navigation.
TEST(CluIconColorsTest, AMissStaysAMissWhileItIsReadAgain) {
  IconColorMemo memo;
  const url::Origin origin = url::Origin::Create(GURL("http://127.0.0.1:4000/"));
  const std::string asleep = PageColorKey(GURL("http://127.0.0.1:4000/tabs/icon.html?asleep"));
  const std::string first = PageColorKey(GURL("http://127.0.0.1:4000/tabs/first.html"));
  ASSERT_TRUE(memo.StartLookup(asleep));
  EXPECT_FALSE(memo.OnLookup(asleep, std::nullopt));
  ASSERT_TRUE(memo.StartLookup(first));
  EXPECT_TRUE(memo.ForgetMisses(origin));
  // Forgotten, then read again: still a miss, and one read starts.
  EXPECT_TRUE(memo.Missed(asleep));
  EXPECT_TRUE(memo.StartLookup(asleep));
  EXPECT_FALSE(memo.StartLookup(asleep));
  EXPECT_TRUE(memo.Missed(asleep));
  // A first read in flight is no miss, and starts again.
  EXPECT_FALSE(memo.Missed(first));
  EXPECT_TRUE(memo.StartLookup(first));
  // Another icon stored while the read again is in flight lets it read once more; a new miss stays one.
  EXPECT_TRUE(memo.ForgetMisses(origin));
  EXPECT_TRUE(memo.StartLookup(asleep));
  EXPECT_FALSE(memo.OnLookup(asleep, std::nullopt));
  EXPECT_TRUE(memo.Missed(asleep));
  EXPECT_FALSE(memo.StartLookup(asleep));
  // A read again that finds the page's own icon ends the miss.
  EXPECT_TRUE(memo.ForgetMisses(origin));
  EXPECT_TRUE(memo.StartLookup(asleep));
  EXPECT_TRUE(memo.OnLookup(asleep, std::string(kDocBlue)));
  EXPECT_FALSE(memo.Missed(asleep));
  EXPECT_EQ(memo.Find(asleep), kDocBlue);
}

// Review finding 2: past the bound one color goes, the least recently used, never the whole memo, and a page
// whose color went is read again instead of staying without one until midnight.
TEST(CluIconColorsTest, PastTheBoundOneColorGoesAndItsPageIsReadAgain) {
  IconColorMemo memo(3);
  auto key = [](int i) {
    return PageColorKey(
        GURL(base::StrCat({"https://site", base::NumberToString(i), ".test/"})));
  };
  // Two colors from database reads, one from a live page.
  ASSERT_TRUE(memo.StartLookup(key(0)));
  ASSERT_TRUE(memo.StartLookup(key(1)));
  EXPECT_TRUE(memo.OnLookup(key(0), std::string("#f9cb35")));
  EXPECT_TRUE(memo.OnLookup(key(1), std::string("#1a73e8")));
  EXPECT_TRUE(memo.Keep(key(2), "#0f9d58"));
  // The rows publish every time, so their colors stay in use.
  EXPECT_TRUE(memo.Find(key(0)));
  EXPECT_TRUE(memo.Find(key(2)));
  // A fourth live page pushes out the least recently used one only.
  EXPECT_TRUE(memo.Keep(key(3), "#d93025"));
  EXPECT_EQ(memo.colors_for_testing(), 3u);
  EXPECT_EQ(memo.Find(key(0)), "#f9cb35");
  EXPECT_EQ(memo.Find(key(2)), "#0f9d58");
  EXPECT_EQ(memo.Find(key(3)), "#d93025");
  EXPECT_FALSE(memo.Find(key(1)));
  // Its page is read again, and its color comes back.
  EXPECT_TRUE(memo.StartLookup(key(1)));
  // The memo is full, so this answer pushes one out and asks for no new publish: more rows than the bound can't loop.
  EXPECT_FALSE(memo.OnLookup(key(1), std::string("#1a73e8")));
  EXPECT_EQ(memo.Find(key(1)), "#1a73e8");
  EXPECT_EQ(memo.colors_for_testing(), 3u);
  // A changed color for a page already kept pushes nothing out, so it publishes.
  ASSERT_TRUE(memo.Find(key(3)));
  EXPECT_TRUE(memo.Keep(key(3), "#a142f4"));
  EXPECT_EQ(memo.colors_for_testing(), 3u);

  // Misses are bounded the same way: past the bound the oldest is read again, and new reads still start.
  IconColorMemo misses(2);
  for (int i = 0; i < 3; ++i) {
    ASSERT_TRUE(misses.StartLookup(key(i)));
    EXPECT_FALSE(misses.OnLookup(key(i), std::nullopt));
  }
  EXPECT_TRUE(misses.StartLookup(key(0)));
  EXPECT_FALSE(misses.StartLookup(key(2)));
  EXPECT_TRUE(misses.StartLookup(key(10)));
}

}  // namespace
}  // namespace clu
