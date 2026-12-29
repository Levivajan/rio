// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_tab_rules.h"

#include <string>

#include "clu/browser/model/clu_tab_node.h"
#include "testing/gtest/include/gtest/gtest.h"

// The cases of src/shared/tabs.test.ts (isOneEmoji, cleanName, isOffPinned), the archive search escape and the
// Markdown link of src/main/tabs/service.test.ts.
namespace clu {
namespace {

TEST(CluTabRulesTest, OneEmojiOnly) {
  EXPECT_TRUE(IsOneEmoji("\xF0\x9F\x98\x80"));          // 😀
  EXPECT_TRUE(IsOneEmoji("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD"));  // 👍🏽, one grapheme
  EXPECT_TRUE(IsOneEmoji("1\xEF\xB8\x8F\xE2\x83\xA3"));  // 1️⃣
  EXPECT_TRUE(IsOneEmoji("\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7"));  // 🇫🇷
  EXPECT_FALSE(IsOneEmoji("ab"));
  EXPECT_FALSE(IsOneEmoji("a"));
  EXPECT_FALSE(IsOneEmoji("\xF0\x9F\x98\x80\xF0\x9F\x98\x80"));  // two
  EXPECT_FALSE(IsOneEmoji(""));
  EXPECT_FALSE(IsOneEmoji(std::string(300, 'x')));
  EXPECT_FALSE(IsOneEmoji("\xFF\xFE"));  // not UTF-8
}

TEST(CluTabRulesTest, CleanNameCollapsesControlsAndCaps) {
  EXPECT_EQ(CleanName("  Work\t\nstuff \x01 here  "), "Work stuff here");
  EXPECT_EQ(CleanName(""), "");
  EXPECT_EQ(CleanName(std::string(500, 'a')).size(), kMaxFolderName);
}

TEST(CluTabRulesTest, OffPinnedIgnoresFragmentAndTrailingSlash) {
  EXPECT_FALSE(IsOffPinned("https://a.test/x/#top",
                           std::string("https://a.test/x")));
  EXPECT_TRUE(IsOffPinned("https://a.test/y", std::string("https://a.test/x")));
  EXPECT_FALSE(IsOffPinned("https://a.test/y", std::nullopt));
}

// Calendar rewrites its URL on every view; its views of the pinned account stay on the pinned page, so the
// row's title follows the page. Another account, a query or another Google page is off it.
TEST(CluTabRulesTest, CalendarViewsOfTheAccountAreThePinnedPage) {
  const std::optional<std::string> pinned(
      "https://calendar.google.com/calendar/u/0/r");
  for (const char* url :
       {"https://calendar.google.com/calendar/u/0/r/week/2026/11/11",
        "https://calendar.google.com/calendar/u/0/r/day",
        "https://calendar.google.com/calendar/u/0",
        "https://calendar.google.com/calendar/r/month",
        "https://calendar.google.com/calendar/u/0/r#x",
        "https://calendar.google.com/calendar/u/0/r/customweek/2026/11/9",
        "https://calendar.google.com/"}) {
    EXPECT_FALSE(IsOffPinned(url, pinned)) << url;
  }
  // Calendar's own non-view pages under /r/ (settings, the event editor) are off the pinned page.
  for (const char* url :
       {"https://calendar.google.com/calendar/u/1/r/week",
        "https://calendar.google.com/calendar/u/0/settings",
        "https://calendar.google.com/calendar/u/0/r/settings",
        "https://calendar.google.com/calendar/u/0/r/settings/export",
        "https://calendar.google.com/calendar/u/0/r/eventedit/abc123",
        "https://calendar.google.com/calendar/r/settings",
        "https://calendar.google.com/calendar/u/0/r/week/x1",
        "https://calendar.google.com/calendar/u/0/r/week?authuser=1",
        "https://mail.google.com/calendar/u/0/r", "http://calendar.google.com/calendar/u/0/r",
        "not a url"}) {
    EXPECT_TRUE(IsOffPinned(url, pinned)) << url;
  }
  EXPECT_FALSE(IsOffPinned("https://calendar.google.com/calendar/u/Me@X.com/r/day",
                           std::string("https://calendar.google.com/calendar/u/me@x.com/r")));
  // A pin at Calendar's root (it opens /calendar/u/0/r) follows account 0's views.
  const std::optional<std::string> root("https://calendar.google.com/");
  EXPECT_FALSE(IsOffPinned(
      "https://calendar.google.com/calendar/u/0/r/week/2026/11/11", root));
  EXPECT_TRUE(IsOffPinned("https://calendar.google.com/calendar/u/1/r", root));
}

TEST(CluTabRulesTest, RestorableUrls) {
  EXPECT_TRUE(IsRestorableTabUrl("https://a.test/"));
  EXPECT_TRUE(IsRestorableTabUrl("about:blank"));
  EXPECT_TRUE(IsRestorableTabUrl("chrome://history/"));
  EXPECT_FALSE(IsRestorableTabUrl("javascript:alert(1)"));
  EXPECT_FALSE(IsRestorableTabUrl("chrome://clu-frame/"));
  EXPECT_FALSE(IsRestorableTabUrl(""));
}

TEST(CluTabRulesTest, CleanTitleDropsControlsAndCaps) {
  EXPECT_EQ(CleanTitle("a\x01" "b"), "a b");
  EXPECT_LE(CleanTitle(std::string(1024 * 1024, 'x')).size(), kMaxNodeTitle);
}

TEST(CluTabRulesTest, LikePatternMatchesPercentAndUnderscoreLiterally) {
  EXPECT_EQ(LikePattern("50%_off\\"), "%50\\%\\_off\\\\%");
}

TEST(CluTabRulesTest, MarkdownLinkEscapes) {
  EXPECT_EQ(MarkdownLink("A [b]\n c", "https://a.test/(x)"),
            "[A \\[b\\] c](https://a.test/%28x%29)");
  EXPECT_EQ(MarkdownLink("", "https://a.test/"),
            "[https://a.test/](https://a.test/)");
}

TEST(CluTabRulesTest, StripTrackingDropsOnlyTrackingParams) {
  EXPECT_EQ(StripTracking("https://a.test/p?utm_source=x&id=3&fbclid=y#f"),
            "https://a.test/p?id=3#f");
  EXPECT_EQ(StripTracking("https://a.test/p?gclid=1"), "https://a.test/p");
  EXPECT_EQ(StripTracking("not a url"), "not a url");
}

// Rename Current Item: only rows the sidebar draws a rename field for.
TEST(CluTabRulesTest, InlineRenameOnlyForRowsWithAField) {
  TabNode row;
  row.section = Section::kToday;
  EXPECT_TRUE(HasInlineRename(&row, /*in_split=*/false));
  row.section = Section::kPinned;
  EXPECT_TRUE(HasInlineRename(&row, /*in_split=*/false));
  row.kind = NodeKind::kFolder;
  EXPECT_TRUE(HasInlineRename(&row, /*in_split=*/false));
  row.kind = NodeKind::kTab;
  EXPECT_FALSE(HasInlineRename(&row, /*in_split=*/true));
  row.section = Section::kToday;
  EXPECT_FALSE(HasInlineRename(&row, /*in_split=*/true));
  row.section = Section::kFavorite;
  EXPECT_FALSE(HasInlineRename(&row, /*in_split=*/false));
  // A private window's page keeps no row.
  EXPECT_TRUE(HasInlineRename(nullptr, /*in_split=*/false));
}

}  // namespace
}  // namespace clu
