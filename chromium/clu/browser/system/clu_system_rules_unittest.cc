// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/system/clu_system_rules.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace clu::system {
namespace {

base::Time Now() {
  return base::Time::FromSecondsSinceUnixEpoch(1'800'000'000);
}

SpotlightSpace Work() {
  SpotlightSpace space;
  space.id = "s-work";
  space.name = "Work";
  space.pinned = {{"https://mail.example.com/", "Mail"}};
  space.open = {{"https://docs.example.com/a", "Doc A"},
                {"https://mail.example.com/", "Mail again"},
                {"javascript:alert(1)", "Junk"},
                {"chrome://settings", "Settings"},
                {"not a url", ""},
                {"https://blank.example.com/", ""}};
  space.history = {{"https://old.example.com/", "Old", Now() - base::Days(31)},
                   {"https://new.example.com/", "New", Now() - base::Hours(1)},
                   {"https://mid.example.com/", "Mid", Now() - base::Days(3)},
                   {"https://docs.example.com/a", "Doc A", Now() - base::Hours(2)},
                   {"https://future.example.com/", "Future", Now() + base::Days(2)},
                   {"https://null.example.com/", "Null", base::Time()}};
  return space;
}

TEST(CluSystemRulesTest, SpotlightIndexesPinnedOpenAndThirtyDaysOfHistory) {
  const std::vector<SpotlightItem> items = BuildSpotlightItems({Work()}, Now());
  ASSERT_EQ(items.size(), 5u);
  EXPECT_EQ(items[0].kind, SpotlightKind::kPinned);
  EXPECT_EQ(items[0].url, "https://mail.example.com/");
  EXPECT_EQ(items[0].description, "Work \u00B7 Pinned");
  EXPECT_EQ(items[0].domain, "rio.space.s-work");
  EXPECT_EQ(items[1].url, "https://docs.example.com/a");
  EXPECT_EQ(items[1].description, "Work \u00B7 Today");
  // An empty title shows the host.
  EXPECT_EQ(items[2].title, "blank.example.com");
  // History newest first, inside 30 days, no repeats of a tab already indexed.
  EXPECT_EQ(items[3].url, "https://new.example.com/");
  // "Visited today" or "Yesterday", by the local day.
  EXPECT_TRUE(items[3].description.starts_with("Work \u00B7 ")) << items[3].description;
  EXPECT_NE(items[3].description, "Work \u00B7 History");
  EXPECT_EQ(items[4].url, "https://mid.example.com/");
}

TEST(CluSystemRulesTest, SpotlightKeepsSpacesApartAndCapsThem) {
  SpotlightSpace home = Work();
  home.id = "s-home";
  home.name = "Home";
  SpotlightSpace junk = Work();
  junk.id = "bad id|x";
  const std::vector<SpotlightItem> items = BuildSpotlightItems({Work(), home, junk}, Now());
  ASSERT_EQ(items.size(), 10u);
  EXPECT_EQ(items[5].id, "s-home|https://mail.example.com/");

  SpotlightSpace big;
  big.id = "s-big";
  for (int i = 0; i < 1000; ++i) {
    big.open.push_back({"https://example.com/" + std::to_string(i), std::string(1000, 'x')});
    big.history.push_back({"https://h.example.com/" + std::to_string(i), "H", Now() - base::Minutes(i)});
  }
  const std::vector<SpotlightItem> capped = BuildSpotlightItems({big}, Now());
  EXPECT_EQ(capped.size(), kSpotlightMaxPerSpace);
  EXPECT_LE(capped[0].title.size(), kSpotlightMaxTitle);

  SpotlightSpace history_only;
  history_only.id = "s-h";
  history_only.history = big.history;
  EXPECT_EQ(BuildSpotlightItems({history_only}, Now()).size(), kSpotlightMaxHistoryPerSpace);
}

TEST(CluSystemRulesTest, SpotlightIdsRoundTripAndRefuseJunk) {
  const std::optional<SpotlightTarget> target =
      ParseSpotlightItemId(SpotlightItemId("s-work", "https://example.com/a|b"));
  ASSERT_TRUE(target);
  EXPECT_EQ(target->space_id, "s-work");
  EXPECT_EQ(target->url, GURL("https://example.com/a|b"));
  EXPECT_FALSE(ParseSpotlightItemId(""));
  EXPECT_FALSE(ParseSpotlightItemId("no-separator"));
  EXPECT_FALSE(ParseSpotlightItemId("|https://example.com/"));
  EXPECT_FALSE(ParseSpotlightItemId("s-work|javascript:alert(1)"));
  EXPECT_FALSE(ParseSpotlightItemId("s-work|file:///etc/passwd"));
  EXPECT_FALSE(ParseSpotlightItemId("s work|https://example.com/"));
  EXPECT_FALSE(ParseSpotlightItemId(std::string(500, 'a') + "|https://example.com/"));
}

TEST(CluSystemRulesTest, StaleIdsAreTheOnesNoLongerIndexed) {
  SpotlightItem kept;
  kept.id = "a";
  EXPECT_EQ(StaleSpotlightIds({"a", "b"}, {kept}), std::vector<std::string>{"b"});
  EXPECT_TRUE(StaleSpotlightIds({}, {kept}).empty());
}

TEST(CluSystemRulesTest, ServicesFindTheFirstWebUrl) {
  EXPECT_EQ(FirstWebUrlInText("https://example.com/a"), GURL("https://example.com/a"));
  EXPECT_EQ(FirstWebUrlInText("  example.com/path \n"), GURL("https://example.com/path"));
  EXPECT_EQ(FirstWebUrlInText("read this: <https://example.org/x>, thanks"), GURL("https://example.org/x"));
  EXPECT_EQ(FirstWebUrlInText("ftp://a.example.com http://b.example.com"), GURL("http://b.example.com"));
  EXPECT_FALSE(FirstWebUrlInText(""));
  EXPECT_FALSE(FirstWebUrlInText("just some words."));
  EXPECT_FALSE(FirstWebUrlInText("see example.com for more"));
  EXPECT_FALSE(FirstWebUrlInText("javascript:alert(1)"));
  EXPECT_FALSE(FirstWebUrlInText("file:///Users/me/a.html"));
  EXPECT_FALSE(FirstWebUrlInText("data:text/html,hi"));
  EXPECT_FALSE(FirstWebUrlInText("https://"));
  EXPECT_FALSE(FirstWebUrlInText(std::string(kMaxServiceText + 1, 'a')));
  EXPECT_TRUE(IsDockSender("com.apple.dock"));
  EXPECT_FALSE(IsDockSender("com.apple.mail"));
  EXPECT_FALSE(IsDockSender(""));
}

TEST(CluSystemRulesTest, MenuBarShowsSpacePlayingAndActions) {
  const std::vector<MenuBarSpace> spaces = {{"s-home", "Home"}, {"s-work", "Work"}, {"bad id", "Junk"}, {"s-x", ""}};
  const std::vector<MenuBarItem> items =
      BuildMenuBarItems("Work", NowPlaying{"Song", "music.example.com"}, spaces);
  ASSERT_EQ(items.size(), 5u);
  EXPECT_EQ(items[0].title, "Work");
  EXPECT_FALSE(items[0].enabled);
  EXPECT_EQ(items[1].title, "Song, music.example.com");
  EXPECT_EQ(items[1].action, MenuBarAction::kShowPlaying);
  EXPECT_TRUE(items[2].separator);
  EXPECT_EQ(items[3].title, "New Tab in");
  ASSERT_EQ(items[3].children.size(), 3u);
  EXPECT_EQ(items[3].children[0].title, "Home");
  EXPECT_EQ(items[3].children[0].space_id, "s-home");
  EXPECT_EQ(items[3].children[0].action, MenuBarAction::kNewTab);
  EXPECT_EQ(items[3].children[1].space_id, "s-work");
  EXPECT_EQ(items[3].children[2].title, "Untitled space");
  EXPECT_EQ(items[4].title, "Open Rio");

  const std::vector<MenuBarItem> bare = BuildMenuBarItems(std::nullopt, std::nullopt, {});
  ASSERT_EQ(bare.size(), 1u);
  EXPECT_EQ(bare[0].action, MenuBarAction::kOpenRio);

  const std::vector<MenuBarItem> junk = BuildMenuBarItems(std::string(500, 'w'), NowPlaying{"", ""}, {});
  ASSERT_EQ(junk.size(), 3u);
  EXPECT_LE(junk[0].title.size(), kMenuBarMaxTitle);
  EXPECT_TRUE(junk[0].title.ends_with("..."));
  EXPECT_TRUE(junk[1].separator);
}

TEST(CluSystemRulesTest, ShortTitleCutsAtACharacter) {
  EXPECT_EQ(ShortTitle("  a \n b  ", 20), "a b");
  EXPECT_EQ(ShortTitle("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 6), "\xC3\xA9...");
  EXPECT_EQ(ShortTitle("abcdef", 6), "abcdef");
}

TEST(CluSystemRulesTest, TidyGroupsByHostAndKeepsSplitsTogether) {
  const std::vector<TidyRow> rows = {
      {"1", "https://a.example.com/1", std::nullopt},
      {"2", "https://b.example.com/1", "split"},
      {"3", "not a url", std::nullopt},
      {"4", "https://a.example.com/2", std::nullopt},
      {"5", "https://c.example.com/", "split"},
      {"6", "https://b.example.com/2", std::nullopt},
  };
  EXPECT_EQ(TidyOrderByHost(rows), (std::vector<std::string>{"1", "4", "2", "5", "6", "3"}));
  EXPECT_TRUE(TidyOrderByHost({}).empty());
}

TEST(CluSystemRulesTest, FocusHidesOtherSpacesOnlyWhenAsked) {
  const FocusFilter hide{"s-work", true};
  EXPECT_TRUE(HiddenByFocus(hide, "s-home", "s-work"));
  EXPECT_FALSE(HiddenByFocus(hide, "s-work", "s-work"));
  // The window's own space never hides.
  EXPECT_FALSE(HiddenByFocus(hide, "s-home", "s-home"));
  EXPECT_FALSE(HiddenByFocus(FocusFilter{"s-work", false}, "s-home", "s-work"));
  EXPECT_FALSE(HiddenByFocus(std::nullopt, "s-home", "s-work"));
  EXPECT_FALSE(HiddenByFocus(FocusFilter{"", true}, "s-home", "s-work"));
  EXPECT_TRUE(IsPlausibleSpaceId("s-1_a"));
  EXPECT_FALSE(IsPlausibleSpaceId("s\n1"));
}

}  // namespace
}  // namespace clu::system
