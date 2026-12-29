// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_page_watch_rules.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

using Lines = std::vector<std::string>;

TEST(CluPageWatchRulesTest, LinesLeaveOutWhatChangesOnEveryLoad) {
  EXPECT_EQ(WatchLines("  Price:   $20 \n\nOK\nPrice: $20\nPosted 5 minutes ago\n"
                       "Updated 10:42:07 PM\nIn stock just now"),
            (Lines{"Price: $20", "Posted", "Updated", "In stock"}));
  EXPECT_EQ(WatchLines("Posted 2 hours ago"), WatchLines("Posted 3 hours ago"));
  EXPECT_NE(WatchLines("Price: $20"), WatchLines("Price: $19"));
  EXPECT_TRUE(WatchLines("").empty());
  std::string many;
  for (int i = 0; i < 2000; ++i) {
    many += "line " + base::NumberToString(i) + "\n";
  }
  EXPECT_EQ(WatchLines(many).size(), kMaxWatchLines);
  EXPECT_LE(WatchLines(std::string(5000, 'x'))[0].size(), 300u);
}

TEST(CluPageWatchRulesTest, TheFirstLookRemembersAndTheNextOnesTellOnce) {
  PageWatch watch;
  EXPECT_EQ(TakeNewLine(watch, {"Sold out", "Shoes"}), std::nullopt);
  EXPECT_EQ(TakeNewLine(watch, {"Shoes", "Sold out"}), std::nullopt);
  EXPECT_EQ(TakeNewLine(watch, {"Shoes", "In stock"}), "In stock");
  // Back to a text it knew, and forth again: said once.
  EXPECT_EQ(TakeNewLine(watch, {"Shoes", "Sold out"}), std::nullopt);
  EXPECT_EQ(TakeNewLine(watch, {"Shoes", "In stock"}), std::nullopt);
  // A page that came back empty changes nothing.
  const std::vector<int> known = watch.lines;
  EXPECT_EQ(TakeNewLine(watch, {}), std::nullopt);
  EXPECT_EQ(watch.lines, known);
}

TEST(CluPageWatchRulesTest, TheLongestWaitingWatchIsNext) {
  const base::Time now = base::Time::UnixEpoch() + base::Days(20000);
  std::vector<PageWatch> watches(3);
  watches[0].checked = now - base::Minutes(59);
  watches[1].checked = now - base::Minutes(61);
  watches[2].checked = now - base::Hours(5);
  EXPECT_EQ(NextDueWatch(watches, now), 2u);
  watches[2].checked = now;
  EXPECT_EQ(NextDueWatch(watches, now), 1u);
  watches[1].checked = now;
  EXPECT_EQ(NextDueWatch(watches, now), std::nullopt);
  watches[0].checked = base::Time();
  EXPECT_EQ(NextDueWatch(watches, now), 0u);
  EXPECT_EQ(NextDueWatch({}, now), std::nullopt);
}

TEST(CluPageWatchRulesTest, EachWatchHasItsOwnTimeBetweenLooks) {
  const base::Time now = base::Time::UnixEpoch() + base::Days(20000);
  std::vector<PageWatch> watches(2);
  watches[0].checked = now - base::Hours(5);
  watches[0].every = base::Hours(6);
  watches[1].checked = now - base::Minutes(16);
  watches[1].every = base::Minutes(15);
  EXPECT_EQ(NextDueWatch(watches, now), 1u);
  watches[1].checked = now;
  EXPECT_EQ(NextDueWatch(watches, now), std::nullopt);
  EXPECT_TRUE(IsPageWatchEvery(base::Days(1)));
  EXPECT_FALSE(IsPageWatchEvery(base::Minutes(1)));
}

TEST(CluPageWatchRulesTest, OnlyALineWithTheWordsIsTold) {
  PageWatch watch;
  watch.look_for = "in STOCK café";
  EXPECT_EQ(TakeNewLine(watch, {"Sold out"}), std::nullopt);
  EXPECT_EQ(TakeNewLine(watch, {"Sold out", "Back soon"}), std::nullopt);
  EXPECT_EQ(TakeNewLine(watch, {"New shoes", "Cafe chairs: in stock"}),
            "Cafe chairs: in stock");
  // Told once, like any line.
  EXPECT_EQ(TakeNewLine(watch, {"Cafe chairs: in stock"}), std::nullopt);
}

TEST(CluPageWatchRulesTest, ThePrefRoundTripsAndDropsJunk) {
  PageWatch watch;
  watch.url = "https://shop.test/shoes";
  watch.title = "Shoes";
  watch.container = "work";
  watch.look_for = "size 42";
  watch.every = base::Hours(6);
  watch.checked = base::Time::UnixEpoch() + base::Days(20000);
  TakeNewLine(watch, {"Sold out"});
  base::ListValue value = PageWatchesValue({watch});
  value.Append("junk");
  value.Append(base::DictValue().Set("url", "file:///etc/hosts"));
  value.Append(base::DictValue().Set("url", "javascript:alert(1)"));
  // A watch from before containers, or with junk for one, is a page of the profile's own data.
  value.Append(
      base::DictValue()
          .Set("url", "https://old.test/")
          .Set("container", 7)
          .Set("every", 1));
  const std::vector<PageWatch> read = PageWatchesFrom(value);
  ASSERT_EQ(read.size(), 2u);
  EXPECT_EQ(read[1].container, "");
  EXPECT_EQ(read[1].every, kPageWatchEvery);
  EXPECT_EQ(read[0].look_for, "size 42");
  EXPECT_EQ(read[0].every, base::Hours(6));
  EXPECT_EQ(read[0].container, "work");
  EXPECT_EQ(read[0].url, watch.url);
  EXPECT_EQ(read[0].title, watch.title);
  EXPECT_EQ(read[0].checked, watch.checked);
  EXPECT_EQ(read[0].lines, watch.lines);
  EXPECT_EQ(PageWatchesFrom(PageWatchesValue(std::vector<PageWatch>(
                                kMaxPageWatches + 5, watch)))
                .size(),
            kMaxPageWatches);
}

TEST(CluPageWatchRulesTest, AWatchIsAPageInAContainer) {
  std::vector<PageWatch> watches(2);
  watches[0].url = watches[1].url = "https://shop.test/cart";
  watches[1].container = "work";
  EXPECT_EQ(FindWatch(watches, "https://shop.test/cart", ""), &watches[0]);
  EXPECT_EQ(FindWatch(watches, "https://shop.test/cart", "work"), &watches[1]);
  EXPECT_EQ(FindWatch(watches, "https://shop.test/cart", "home"), nullptr);
  EXPECT_EQ(FindWatch(watches, "https://shop.test/", ""), nullptr);
}

}  // namespace
}  // namespace clu
