// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/capabilities/clu_tab_sleep_rules.h"

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"

// The Electron Rio's hibernation policy tests (electron-final:src/main/hibernation/policy.test.ts) on the C++ rule.
// The clock is a fixed reading: every age is measured back from kNow.
namespace clu {
namespace {

constexpr int64_t kGiB = kTabSleepGiB;
constexpr int64_t kMiB = 1024 * 1024;
const base::TimeTicks kNow = base::TimeTicks() + base::Seconds(10'000'000);

// A 64 GiB Mac: a 6 GiB budget.
TabSleepLimits Limits() {
  return DefaultTabSleepLimits(64 * kGiB);
}

// A background tab last shown `age` ago, created a second before that.
TabSleepPage Page(const std::string& id, base::TimeDelta age) {
  return {.id = id,
          .created_at = kNow - age - base::Seconds(1),
          .last_active_at = kNow - age};
}

TabSleepPage WithPid(TabSleepPage page, int64_t pid) {
  page.pid = pid;
  return page;
}

// `n` background pages past the grace and far from idle, p0 the least recently active, each 10 s apart.
std::vector<TabSleepPage> Many(int n) {
  std::vector<TabSleepPage> pages;
  for (int i = 0; i < n; ++i) {
    pages.push_back(Page("p" + base::NumberToString(i),
                         kTabSleepGrace + base::Seconds(10) * (n - i)));
  }
  return pages;
}

std::vector<TabSleepVictim> Victims(std::vector<std::string> ids,
                                    TabSleepReason reason) {
  std::vector<TabSleepVictim> out;
  for (std::string& id : ids) {
    out.push_back({std::move(id), reason});
  }
  return out;
}

std::vector<std::string> Ids(const std::vector<TabSleepVictim>& victims) {
  std::vector<std::string> out;
  for (const TabSleepVictim& v : victims) {
    out.push_back(v.id);
  }
  return out;
}

TEST(CluTabSleepRulesTest, TheBudgetIsAQuarterOfTheMacAtMostSixGiB) {
  EXPECT_EQ(TabSleepMemoryBudget(16 * kGiB), 4 * kGiB);
  EXPECT_EQ(TabSleepMemoryBudget(64 * kGiB), 6 * kGiB);
  EXPECT_EQ(TabSleepMemoryBudget(-1), 0);
  EXPECT_EQ(Limits().live_cap, 24u);
  EXPECT_EQ(Limits().idle, base::Minutes(30));
  EXPECT_EQ(Limits().grace, base::Seconds(60));
  EXPECT_EQ(kTabSleepSampleInterval, base::Seconds(30));
}

TEST(CluTabSleepRulesTest, KeepsEveryPageAtOrUnderTheCapOf24) {
  EXPECT_TRUE(ChooseTabsToSleep(Many(kTabSleepLiveCap), {}, kNow, Limits())
                  .empty());
}

TEST(CluTabSleepRulesTest, SleepsTheLeastRecentlyActivePagesOverTheCap) {
  std::vector<TabSleepPage> pages = Many(28);
  TabSleepPage shown = Page("shown", base::TimeDelta());
  shown.visible = true;
  pages.push_back(shown);
  EXPECT_EQ(ChooseTabsToSleep(pages, {}, kNow, Limits()),
            Victims({"p0", "p1", "p2", "p3"}, TabSleepReason::kCap));
}

TEST(CluTabSleepRulesTest, ExemptBackgroundPagesCountTowardTheCapButStayAwake) {
  std::vector<TabSleepPage> pages = Many(26);
  pages[0].audible = true;
  EXPECT_EQ(Ids(ChooseTabsToSleep(pages, {}, kNow, Limits())),
            (std::vector<std::string>{"p1", "p2"}));
}

TEST(CluTabSleepRulesTest, OverTheBudgetSleepsTheOldestUntilUnder80Percent) {
  // 10 pages of 1 GiB: 10 GiB against a 6 GiB budget; getting under 4.8 GiB takes 6 victims (4 GiB left).
  std::vector<TabSleepPage> pages = Many(10);
  std::vector<TabSleepProcessMemory> metrics;
  for (size_t i = 0; i < pages.size(); ++i) {
    pages[i].pid = static_cast<int64_t>(100 + i);
    metrics.push_back({.pid = pages[i].pid, .bytes = kGiB});
  }
  EXPECT_EQ(ChooseTabsToSleep(pages, metrics, kNow, Limits()),
            Victims({"p0", "p1", "p2", "p3", "p4", "p5"},
                    TabSleepReason::kMemory));
}

TEST(CluTabSleepRulesTest, DoesNothingUnderTheBudget) {
  std::vector<TabSleepPage> pages = Many(5);
  std::vector<TabSleepProcessMemory> metrics;
  for (size_t i = 0; i < pages.size(); ++i) {
    pages[i].pid = static_cast<int64_t>(100 + i);
    metrics.push_back({.pid = pages[i].pid, .bytes = kGiB});
  }
  EXPECT_TRUE(ChooseTabsToSleep(pages, metrics, kNow, Limits()).empty());
}

TEST(CluTabSleepRulesTest, SleepsOneBackgroundPageOver1Point5GiB) {
  const std::vector<TabSleepPage> pages = {
      WithPid(Page("big", base::Minutes(2)), 7),
      WithPid(Page("small", base::Minutes(4)), 8)};
  EXPECT_EQ(ChooseTabsToSleep(pages,
                              {{.pid = 7, .bytes = kGiB * 16 / 10},
                               {.pid = 8, .bytes = 100 * kMiB}},
                              kNow, Limits()),
            Victims({"big"}, TabSleepReason::kMemory));
  EXPECT_TRUE(ChooseTabsToSleep({WithPid(Page("big", base::Minutes(2)), 7)},
                                {{.pid = 7, .bytes = kGiB * 14 / 10}}, kNow,
                                Limits())
                  .empty());
}

TEST(CluTabSleepRulesTest, SplitsASharedRendererEvenlyAmongItsPages) {
  const std::vector<TabSleepPage> pages = {
      WithPid(Page("a", base::Seconds(120)), 9),
      WithPid(Page("b", base::Seconds(130)), 9),
      WithPid(Page("c", base::Seconds(140)), 10)};
  const std::map<std::string, int64_t> mem =
      TabSleepPageMemory(pages, {{.pid = 9, .bytes = 2 * kGiB},
                                 {.pid = 10, .bytes = kGiB},
                                 {.pid = 11, .bytes = 5 * kGiB}});
  EXPECT_EQ(mem.at("a"), kGiB);
  EXPECT_EQ(mem.at("b"), kGiB);
  EXPECT_EQ(mem.at("c"), kGiB);
  // 2 GiB shared by two pages is 1 GiB each: under the single-page rule.
  EXPECT_TRUE(
      ChooseTabsToSleep(pages, {{.pid = 9, .bytes = 2 * kGiB}}, kNow, Limits())
          .empty());
}

TEST(CluTabSleepRulesTest, SleepsPagesIdle30MinutesExceptNotificationHolders) {
  TabSleepPage notify = Page("notify", kTabSleepIdle + base::Minutes(1));
  notify.notifications = true;
  const std::vector<TabSleepPage> pages = {
      Page("idle", kTabSleepIdle), notify,
      Page("recent", kTabSleepIdle - base::Seconds(1))};
  EXPECT_EQ(ChooseTabsToSleep(pages, {}, kNow, Limits()),
            Victims({"idle"}, TabSleepReason::kIdle));
}

TEST(CluTabSleepRulesTest, IdleCountsFromCreationWhenThePageWasNeverShown) {
  TabSleepPage never_shown = {.id = "new",
                              .created_at = kNow - kTabSleepIdle};
  TabSleepPage younger = {.id = "younger",
                          .created_at = kNow - kTabSleepIdle + base::Seconds(1)};
  EXPECT_EQ(ChooseTabsToSleep({never_shown, younger}, {}, kNow, Limits()),
            Victims({"new"}, TabSleepReason::kIdle));
}

TEST(CluTabSleepRulesTest, NotificationHoldersAreNotExemptFromTheCap) {
  std::vector<TabSleepPage> pages = Many(25);
  for (TabSleepPage& p : pages) {
    p.notifications = true;
  }
  EXPECT_EQ(ChooseTabsToSleep(pages, {}, kNow, Limits()),
            Victims({"p0"}, TabSleepReason::kCap));
}

TEST(CluTabSleepRulesTest, PinnedRowsAndFavoritesAreLikeAnyTab) {
  // Section is not an input: a pinned row or favorite is a page sample with its own last-shown time.
  const std::vector<TabSleepVictim> victims =
      ChooseTabsToSleep(Many(25), {}, kNow, Limits());
  ASSERT_FALSE(victims.empty());
  EXPECT_EQ(victims[0].id, "p0");
}

TEST(CluTabSleepRulesTest, NeverSleepsAnExemptPage) {
  const auto exempt = [](void (*set)(TabSleepPage&)) {
    TabSleepPage page = WithPid(Page("x", kTabSleepIdle * 2), 1);
    set(page);
    return page;
  };
  const std::vector<std::tuple<std::string, TabSleepPage, std::string>> cases =
      {
          {"a shown page or split pane",
           exempt([](TabSleepPage& p) { p.visible = true; }), "visible"},
          {"an open Peek",
           exempt([](TabSleepPage& p) { p.kind = TabSleepKind::kPeek; }),
           "peek"},
          {"a Mini window page",
           exempt([](TabSleepPage& p) { p.kind = TabSleepKind::kMini; }),
           "mini"},
          {"a page playing sound",
           exempt([](TabSleepPage& p) { p.audible = true; }), "audible"},
          {"camera, microphone or screen sharing",
           exempt([](TabSleepPage& p) { p.capturing = true; }), "capture"},
          {"DevTools open", exempt([](TabSleepPage& p) { p.devtools = true; }),
           "devtools"},
          {"a prompt or dialog",
           exempt([](TabSleepPage& p) { p.prompt = true; }), "prompt"},
          {"a full-screen page",
           exempt([](TabSleepPage& p) { p.fullscreen = true; }), "fullscreen"},
          {"a split CluKeepLive holds",
           exempt([](TabSleepPage& p) { p.veto = "split"; }), "split"},
          {"a page an extension holds",
           exempt([](TabSleepPage& p) { p.veto = "held"; }), "held"},
          {"a beforeunload handler",
           exempt([](TabSleepPage& p) { p.veto = "beforeunload"; }),
           "beforeunload"},
          {"a PDF", exempt([](TabSleepPage& p) { p.veto = "pdf"; }), "pdf"},
          {"picture-in-picture",
           exempt([](TabSleepPage& p) { p.veto = "pip"; }), "pip"},
      };
  for (const auto& [name, target, reason] : cases) {
    SCOPED_TRACE(name);
    EXPECT_EQ(TabSleepExemption(target, kNow, kTabSleepGrace), reason);
    // Over the cap, idle, over 1.5 GiB and over the budget at once: still awake.
    std::vector<TabSleepPage> pages = Many(30);
    pages.insert(pages.begin(), target);
    const std::vector<TabSleepVictim> victims = ChooseTabsToSleep(
        pages, {{.pid = 1, .bytes = 7 * kGiB}}, kNow, Limits());
    EXPECT_FALSE(victims.empty());
    for (const TabSleepVictim& v : victims) {
      EXPECT_NE(v.id, "x");
    }
  }
}

TEST(CluTabSleepRulesTest, NeverSleepsAPageCreatedOrShownUnder60SecondsAgo) {
  const TabSleepPage shown =
      WithPid(Page("shown", kTabSleepGrace - base::Milliseconds(1)), 1);
  TabSleepPage created = WithPid(Page("created", kTabSleepIdle * 2), 2);
  created.created_at = kNow - base::Seconds(1);
  EXPECT_EQ(TabSleepExemption(shown, kNow, kTabSleepGrace), "grace");
  EXPECT_EQ(TabSleepExemption(created, kNow, kTabSleepGrace), "grace");
  std::vector<TabSleepPage> pages = Many(30);
  pages.push_back(shown);
  pages.push_back(created);
  const std::vector<std::string> ids = Ids(
      ChooseTabsToSleep(pages,
                        {{.pid = 1, .bytes = 7 * kGiB},
                         {.pid = 2, .bytes = 7 * kGiB}},
                        kNow, Limits()));
  EXPECT_FALSE(ids.empty());
  EXPECT_EQ(std::count(ids.begin(), ids.end(), "shown"), 0);
  EXPECT_EQ(std::count(ids.begin(), ids.end(), "created"), 0);
  EXPECT_EQ(TabSleepExemption(Page("old", kTabSleepGrace), kNow,
                              kTabSleepGrace),
            std::nullopt);
}

TEST(CluTabSleepRulesTest, NamesEachVictimOnceWithTheFirstStepThatPickedIt) {
  std::vector<TabSleepPage> pages = Many(26);
  pages.insert(pages.begin(), WithPid(Page("big", kTabSleepIdle), 1));
  const std::vector<TabSleepVictim> victims =
      ChooseTabsToSleep(pages, {{.pid = 1, .bytes = 2 * kGiB}}, kNow, Limits());
  ASSERT_FALSE(victims.empty());
  EXPECT_EQ(victims[0], (TabSleepVictim{"big", TabSleepReason::kMemory}));
  std::vector<std::string> ids = Ids(victims);
  std::sort(ids.begin(), ids.end());
  EXPECT_EQ(std::unique(ids.begin(), ids.end()), ids.end());
  std::vector<std::string> capped;
  for (const TabSleepVictim& v : victims) {
    if (v.reason == TabSleepReason::kCap) {
      capped.push_back(v.id);
    }
  }
  EXPECT_EQ(capped, (std::vector<std::string>{"p0", "p1"}));
}

TEST(CluTabSleepRulesTest, ToleratesJunkMetrics) {
  // Negative and zero bytes, a process no page has, and a page whose process is unknown.
  const std::vector<TabSleepPage> pages = {
      WithPid(Page("a", base::Minutes(2)), 1), Page("b", base::Minutes(3))};
  EXPECT_TRUE(ChooseTabsToSleep(pages,
                                {{.pid = 1, .bytes = -5},
                                 {.pid = 1, .bytes = 0},
                                 {.pid = 0, .bytes = 9 * kGiB},
                                 {.pid = 42, .bytes = 9 * kGiB}},
                                kNow, Limits())
                  .empty());
  EXPECT_TRUE(ChooseTabsToSleep({}, {}, kNow, Limits()).empty());
}

// Settings picks the idle time, and never is never.
TEST(CluTabSleepRulesTest, TheIdleTimeIsTheSettings) {
  EXPECT_EQ(TabSleepIdleFor(30), kTabSleepIdle);
  TabSleepLimits limits = Limits();
  limits.idle = TabSleepIdleFor(120);
  EXPECT_TRUE(ChooseTabsToSleep({Page("a", base::Minutes(119))}, {}, kNow,
                                limits)
                  .empty());
  EXPECT_EQ(Ids(ChooseTabsToSleep({Page("a", base::Minutes(120))}, {}, kNow,
                                  limits)),
            std::vector<std::string>{"a"});
  limits.idle = TabSleepIdleFor(0);
  EXPECT_TRUE(
      ChooseTabsToSleep({Page("a", base::Days(9))}, {}, kNow, limits).empty());
}

}  // namespace
}  // namespace clu
