// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_live_preview.h"

#include <string>
#include <vector>

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// A Calendar page is kept per account, whatever view and date the tab is on.
TEST(CluLivePreviewTest, PagesAreKeptPerCalendarAccount) {
  EXPECT_EQ(LivePreviewPageKey("https://calendar.google.com/calendar/u/0/r"),
            "https://calendar.google.com/calendar/u/0");
  EXPECT_EQ(LivePreviewPageKey(
                "https://calendar.google.com/calendar/u/0/r/week/2026/11/20"),
            "https://calendar.google.com/calendar/u/0");
  EXPECT_EQ(
      LivePreviewPageKey("https://calendar.google.com/calendar/u/0/r/month"),
      "https://calendar.google.com/calendar/u/0");
  EXPECT_EQ(LivePreviewPageKey("https://calendar.google.com/calendar/u/1/r"),
            "https://calendar.google.com/calendar/u/1");
  EXPECT_EQ(LivePreviewPageKey("https://calendar.google.com/calendar/u/12"),
            "https://calendar.google.com/calendar/u/12");
  EXPECT_EQ(LivePreviewPageKey(
                "https://calendar.google.com/calendar/u/work@example.com/r?x=1"),
            "https://calendar.google.com/calendar/u/work@example.com");
  // Junk and other pages are their own key, never another account's.
  EXPECT_EQ(LivePreviewPageKey("https://example.com/a"), "https://example.com/a");
  EXPECT_EQ(LivePreviewPageKey(""), "");
  EXPECT_NE(LivePreviewPageKey("https://calendar.google.com/calendar/u/0/r"),
            LivePreviewPageKey("https://calendar.google.com/calendar/u/1/r"));
}

// One account is one key however its URL spells it.
TEST(CluLivePreviewTest, AnAccountIsOneKeyHoweverItIsSpelled) {
  const std::string work = "https://calendar.google.com/calendar/u/work@company.com";
  for (const char* url :
       {"https://calendar.google.com/calendar/u/Work@Company.com/r",
        "https://calendar.google.com/calendar/u/work%40company.com/companion",
        "https://calendar.google.com/calendar/u/WORK%40COMPANY.COM",
        "https://calendar.google.com/calendar/r?authuser=work@company.com",
        "https://calendar.google.com/calendar/u/work@company.com#main"}) {
    EXPECT_EQ(LivePreviewPageKey(url), work) << url;
  }
  const std::string first = "https://calendar.google.com/calendar/u/0";
  for (const char* url : {"https://calendar.google.com/calendar/r",
                          "https://calendar.google.com/calendar/companion",
                          "https://calendar.google.com/calendar/u/00/r",
                          "https://calendar.google.com/calendar/r?authuser=0"}) {
    EXPECT_EQ(LivePreviewPageKey(url), first) << url;
  }
  EXPECT_EQ(LivePreviewPageKey("https://calendar.google.com/calendar/u/01/r"),
            "https://calendar.google.com/calendar/u/1");
  EXPECT_EQ(LivePreviewPageKey("https://calendar.google.com/calendar/r?x=1&authuser=2"),
            "https://calendar.google.com/calendar/u/2");
  // An empty selector names no account: its own key, never account 0.
  EXPECT_EQ(LivePreviewPageKey("https://calendar.google.com/calendar/u//r"),
            "https://calendar.google.com/calendar/u//r");
  EXPECT_NE(LivePreviewPageKey("https://calendar.google.com/calendar/u/me@x.com/r"),
            LivePreviewPageKey("https://calendar.google.com/calendar/u/you@x.com/r"));
}

// Up to 3 accounts stay drawn; a fourth closes the one hovered longest ago.
TEST(CluLivePreviewTest, KeepsTheThreeMostRecentlyHoveredAccounts) {
  std::vector<std::string> recent;
  EXPECT_TRUE(UseLivePreviewKey(recent, "u/0").empty());
  EXPECT_TRUE(UseLivePreviewKey(recent, "u/1").empty());
  // Back and forth between two accounts closes neither.
  EXPECT_TRUE(UseLivePreviewKey(recent, "u/0").empty());
  EXPECT_TRUE(UseLivePreviewKey(recent, "u/1").empty());
  EXPECT_EQ(recent, (std::vector<std::string>{"u/1", "u/0"}));
  EXPECT_TRUE(UseLivePreviewKey(recent, "u/2").empty());
  EXPECT_EQ(UseLivePreviewKey(recent, "u/3"), (std::vector<std::string>{"u/0"}));
  EXPECT_EQ(recent, (std::vector<std::string>{"u/3", "u/2", "u/1"}));
  EXPECT_EQ(kLivePreviewKeptPages, 3u);
  // A cap of 0 still keeps the page being hovered.
  std::vector<std::string> one;
  EXPECT_TRUE(UseLivePreviewKey(one, "a", 0).empty());
  EXPECT_EQ(UseLivePreviewKey(one, "b", 0), (std::vector<std::string>{"a"}));
}

// Another view of the same account loads in the same page, never in a second one; only no page, a dead
// renderer or a sized page turning unsized builds a new one.
TEST(CluLivePreviewTest, AnotherViewLoadsInTheSamePage) {
  const base::Time now = base::Time::Now();
  const std::string week = "https://calendar.google.com/calendar/u/0/r/week/2026/11/20";
  const std::string day = "https://calendar.google.com/calendar/u/0/r";
  KeptLivePreview kept;
  kept.ready = true;
  kept.url = day;
  kept.sized = true;
  kept.drawn_day = now.LocalMidnight();
  EXPECT_EQ(NextLivePreviewStep(nullptr, day, true, now), LivePreviewStep::kBuild);
  EXPECT_EQ(NextLivePreviewStep(&kept, day, true, now), LivePreviewStep::kKeep);
  EXPECT_EQ(NextLivePreviewStep(&kept, week, true, now), LivePreviewStep::kLoad);
  EXPECT_EQ(NextLivePreviewStep(&kept, day, false, now), LivePreviewStep::kBuild);
  KeptLivePreview crashed = kept;
  crashed.crashed = true;
  EXPECT_EQ(NextLivePreviewStep(&crashed, day, true, now), LivePreviewStep::kBuild);
  // A page still on its checks waits for the same view; another view loads in it.
  KeptLivePreview checking = kept;
  checking.ready = false;
  checking.checking = true;
  checking.drawn_day = base::Time();
  EXPECT_EQ(NextLivePreviewStep(&checking, day, true, now), LivePreviewStep::kKeep);
  EXPECT_EQ(NextLivePreviewStep(&checking, week, true, now), LivePreviewStep::kLoad);
}

// Checks that ran out never made the page ready. One that is still loading loads again; a loaded document that may
// show (it drew late on slow Wi-Fi) is checked again in place, never thrown away.
TEST(CluLivePreviewTest, APageThatNeverBecameReadyLoadsAgain) {
  const base::Time now = base::Time::Now();
  KeptLivePreview stuck;
  stuck.url = "https://calendar.google.com/calendar/u/0/r";
  stuck.sized = true;
  EXPECT_EQ(NextLivePreviewStep(&stuck, stuck.url, true, now), LivePreviewStep::kCheck);
  stuck.loading = true;
  EXPECT_EQ(NextLivePreviewStep(&stuck, stuck.url, true, now), LivePreviewStep::kLoad);
  // Another view or another day still loads.
  stuck.loading = false;
  EXPECT_EQ(NextLivePreviewStep(&stuck, "https://calendar.google.com/calendar/u/0/r/month", true, now),
            LivePreviewStep::kLoad);
  // A loaded error or sign-in page loads again at once, even while its checks still run, and even if it had been
  // ready before.
  KeptLivePreview failed = stuck;
  failed.checking = true;
  failed.failed = true;
  EXPECT_EQ(NextLivePreviewStep(&failed, failed.url, true, now), LivePreviewStep::kLoad);
  failed.checking = false;
  failed.ready = true;
  failed.drawn_day = now.LocalMidnight();
  EXPECT_EQ(NextLivePreviewStep(&failed, failed.url, true, now), LivePreviewStep::kLoad);
  // Still checking a document that may show: wait for it.
  KeptLivePreview checking = stuck;
  checking.checking = true;
  EXPECT_EQ(NextLivePreviewStep(&checking, checking.url, true, now), LivePreviewStep::kKeep);
}

// A page found showing another day than the account's loads again at once, then at most once every
// kLivePreviewStaleReload, so a page that keeps looking stale never reloads in a loop.
TEST(CluLivePreviewTest, AStalePageLoadsAgainAtMostOncePerInterval) {
  const base::TimeTicks now = base::TimeTicks::Now();
  EXPECT_TRUE(LivePreviewStaleReloadDue(base::TimeTicks(), now));
  EXPECT_FALSE(LivePreviewStaleReloadDue(now, now));
  EXPECT_FALSE(LivePreviewStaleReloadDue(now - kLivePreviewStaleReload + base::Seconds(1), now));
  EXPECT_TRUE(LivePreviewStaleReloadDue(now - kLivePreviewStaleReload, now));
}

// A page drawn on an earlier day never shows its old Today; it loads again in place.
TEST(CluLivePreviewTest, APageFromAnEarlierDayLoadsAgainBeforeItShows) {
  const base::Time now = base::Time::Now();
  const base::Time today = now.LocalMidnight();
  const base::Time yesterday = (today - base::Hours(12)).LocalMidnight();
  EXPECT_FALSE(LivePreviewDayChanged(today, now));
  EXPECT_TRUE(LivePreviewDayChanged(yesterday, now));
  EXPECT_TRUE(LivePreviewDayChanged(today, (today + base::Hours(36)).LocalMidnight()));
  // A clock set back a day counts too.
  EXPECT_TRUE(LivePreviewDayChanged(today, yesterday + base::Hours(6)));
  // A page that never drew has no day yet.
  EXPECT_FALSE(LivePreviewDayChanged(base::Time(), now));

  KeptLivePreview kept;
  kept.ready = true;
  kept.url = "https://calendar.google.com/calendar/u/0/r";
  kept.sized = true;
  kept.drawn_day = yesterday;
  EXPECT_EQ(NextLivePreviewStep(&kept, kept.url, true, now), LivePreviewStep::kLoad);
  EXPECT_EQ(NextLivePreviewStep(&kept, "https://calendar.google.com/calendar/u/0/r/month",
                                true, now),
            LivePreviewStep::kLoad);
}

// Only a live renderer's committed, non-error document under the page's own account may pass the readiness checks.
TEST(CluLivePreviewTest, OnlyTheAccountsOwnCommittedDocumentMayShow) {
  const std::string key = "https://calendar.google.com/calendar/u/0";
  LivePreviewDocument document;
  document.committed_url = "https://calendar.google.com/calendar/u/0/r/week/2026/11/20";
  EXPECT_TRUE(LivePreviewDocumentOk(document, key));
  LivePreviewDocument error = document;
  error.error = true;
  EXPECT_FALSE(LivePreviewDocumentOk(error, key));
  LivePreviewDocument crashed = document;
  crashed.crashed = true;
  EXPECT_FALSE(LivePreviewDocumentOk(crashed, key));
  for (const char* url :
       {"https://accounts.google.com/v3/signin/identifier?continue=x",
        "https://calendar.google.com/calendar/u/1/r", "about:blank", "",
        "chrome-error://chromewebdata/"}) {
    LivePreviewDocument other = document;
    other.committed_url = url;
    EXPECT_FALSE(LivePreviewDocumentOk(other, key)) << url;
  }
  EXPECT_FALSE(LivePreviewDocumentOk(LivePreviewDocument(), ""));
}

// Google answering an account's address with its index (or its index with its address), or
// spelling it another way, is the same account; two different indices or addresses never are.
TEST(CluLivePreviewTest, GoogleMayAnswerAnAccountInAnotherSpelling) {
  const std::string work = LivePreviewPageKey(
      "https://calendar.google.com/calendar/u/Work@Company.com/companion");
  for (const char* url :
       {"https://calendar.google.com/calendar/u/1/companion",
        "https://calendar.google.com/calendar/u/work%40company.com/companion",
        "https://calendar.google.com/calendar/u/WORK@company.com/r"}) {
    LivePreviewDocument redirected;
    redirected.committed_url = url;
    EXPECT_TRUE(LivePreviewDocumentOk(redirected, work)) << url;
  }
  const std::string second =
      LivePreviewPageKey("https://calendar.google.com/calendar/u/1/companion");
  for (const char* url :
       {"https://calendar.google.com/calendar/u/me@company.com/companion",
        "https://calendar.google.com/calendar/u/01/companion",
        "https://calendar.google.com/calendar/companion?authuser=1"}) {
    LivePreviewDocument redirected;
    redirected.committed_url = url;
    EXPECT_TRUE(LivePreviewDocumentOk(redirected, second)) << url;
  }
  for (const char* url :
       {"https://calendar.google.com/calendar/u/other@company.com/companion",
        "https://accounts.google.com/v3/signin/identifier?continue=x",
        "https://calendar.google.com/calendar/u//companion",
        "http://calendar.google.com/calendar/u/1/companion",
        "https://evil.test/calendar/u/1/companion"}) {
    LivePreviewDocument other;
    other.committed_url = url;
    EXPECT_FALSE(LivePreviewDocumentOk(other, work)) << url;
  }
  for (const char* url : {"https://calendar.google.com/calendar/u/0/companion",
                          "https://calendar.google.com/calendar/u/2/r"}) {
    LivePreviewDocument other;
    other.committed_url = url;
    EXPECT_FALSE(LivePreviewDocumentOk(other, second)) << url;
  }
}

// The day grid script answers "grid", "page" or "", and nothing else counts.
TEST(CluLivePreviewTest, TheDayGridScriptsAnswers) {
  EXPECT_EQ(LivePreviewDayOf("grid"), LivePreviewDay::kGrid);
  EXPECT_EQ(LivePreviewDayOf("page"), LivePreviewDay::kPage);
  for (const char* junk : {"", "Grid", "true", "grid ", "x"}) {
    EXPECT_EQ(LivePreviewDayOf(junk), LivePreviewDay::kNothing) << junk;
  }
}

// The day grid makes a page ready at once, on a document that may show, one question at a time.
TEST(CluLivePreviewTest, ReadyOnceTheDayGridDrew) {
  LivePreviewReadiness readiness;
  EXPECT_FALSE(readiness.checking());
  readiness.Restart();
  EXPECT_TRUE(readiness.checking());
  // Loading, or a redirect still on its way to a document that may not show: no question.
  for (int i = 0; i < 3; ++i) {
    EXPECT_FALSE(readiness.Check(/*loading=*/true, /*document_ok=*/true).ask);
    EXPECT_FALSE(readiness.Check(/*loading=*/true, /*document_ok=*/false).ask);
  }
  EXPECT_TRUE(readiness.Check(false, true).ask);
  EXPECT_FALSE(readiness.Check(false, true).ask);
  EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kNothing, true));
  EXPECT_TRUE(readiness.Check(false, true).ask);
  // Drawn early, without the grid yet: not ready before the fallback.
  EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kPage, true));
  EXPECT_TRUE(readiness.Check(false, true).ask);
  // The grid drew, but the document turned into an error page meanwhile: not ready.
  EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kGrid, false));
  EXPECT_FALSE(readiness.ready());
  EXPECT_TRUE(readiness.Check(false, true).ask);
  EXPECT_TRUE(readiness.OnDay(LivePreviewDay::kGrid, true));
  EXPECT_TRUE(readiness.ready());
  EXPECT_FALSE(readiness.checking());
  // Made ready by its grid, it shows again only with its grid (Calendar redrawing it hides it until it is back).
  EXPECT_TRUE(readiness.Keeps(LivePreviewDay::kGrid));
  EXPECT_FALSE(readiness.Keeps(LivePreviewDay::kPage));
  EXPECT_FALSE(readiness.Keeps(LivePreviewDay::kNothing));
}

// A page drawn without a day grid the script knows (hour labels in a shape it never saw) shows,
// unscrolled, once it has been loaded for kLivePreviewFallbackChecks checks, rather than the bare frame forever.
// A page that drew nothing never shows.
TEST(CluLivePreviewTest, ADrawnPageWithoutTheGridShowsAfterTheFallback) {
  LivePreviewReadiness readiness;
  readiness.Restart();
  int checks = 0;
  for (; checks < kLivePreviewFallbackChecks - 1; ++checks) {
    const LivePreviewReadiness::Step step = readiness.Check(false, true);
    ASSERT_TRUE(step.ask) << checks;
    EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kPage, true)) << checks;
  }
  ASSERT_TRUE(readiness.Check(false, true).ask);
  // Past the fallback: an empty page still never shows, nor a document that may not show; a drawn one does.
  EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kNothing, true));
  ASSERT_TRUE(readiness.Check(false, true).ask);
  EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kPage, false));
  ASSERT_TRUE(readiness.Check(false, true).ask);
  EXPECT_TRUE(readiness.OnDay(LivePreviewDay::kPage, true));
  EXPECT_TRUE(readiness.ready());
  EXPECT_FALSE(readiness.grid());
  // Shown by the fallback, it needs only to be drawn; its grid turning up later is fine too (the script scrolls it).
  EXPECT_TRUE(readiness.Keeps(LivePreviewDay::kPage));
  EXPECT_TRUE(readiness.Keeps(LivePreviewDay::kGrid));
  EXPECT_FALSE(readiness.Keeps(LivePreviewDay::kNothing));
  EXPECT_LT(kLivePreviewFallbackChecks, kLivePreviewMaxChecks);
}

// A page shown through the fallback keeps being checked, so a grid Google draws a moment later (slow
// Wi-Fi: loaded at 1 s, shown at 6 s, the grid at 7 s) is scrolled to the current hour while the card is open. The
// grid ends the checks; drawn but never the grid, they end at kLivePreviewMaxChecks and the page stays ready.
TEST(CluLivePreviewTest, AFallbackPageKeepsCheckingUntilItsGridDraws) {
  for (bool grid_draws : {true, false}) {
    LivePreviewReadiness readiness;
    readiness.Restart();
    int checks = 0;
    while (!readiness.ready()) {
      ASSERT_LT(checks++, kLivePreviewFallbackChecks);
      ASSERT_TRUE(readiness.Check(false, true).ask);
      readiness.OnDay(LivePreviewDay::kPage, true);
    }
    EXPECT_EQ(checks, kLivePreviewFallbackChecks);
    EXPECT_TRUE(readiness.checking());
    // Still only drawn, or blank for a moment, or a document that may not show: no change.
    ASSERT_TRUE(readiness.Check(false, true).ask);
    EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kPage, true));
    ASSERT_TRUE(readiness.Check(false, true).ask);
    EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kNothing, true));
    ASSERT_TRUE(readiness.Check(false, true).ask);
    EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kGrid, false));
    EXPECT_TRUE(readiness.ready());
    EXPECT_FALSE(readiness.grid());
    checks += 3;
    if (grid_draws) {
      ASSERT_TRUE(readiness.Check(false, true).ask);
      EXPECT_TRUE(readiness.OnDay(LivePreviewDay::kGrid, true));
      EXPECT_TRUE(readiness.ready());
      EXPECT_TRUE(readiness.grid());
      EXPECT_FALSE(readiness.checking());
      EXPECT_TRUE(readiness.Check(false, true).stop);
      // Now shown by its grid, Calendar redrawing it hides it until the grid is back.
      EXPECT_FALSE(readiness.Keeps(LivePreviewDay::kPage));
      EXPECT_TRUE(readiness.Keeps(LivePreviewDay::kGrid));
      continue;
    }
    while (!readiness.Check(false, true).stop) {
      ASSERT_LT(++checks, kLivePreviewMaxChecks);
      readiness.OnDay(LivePreviewDay::kPage, true);
    }
    EXPECT_EQ(checks + 1, kLivePreviewMaxChecks);
    EXPECT_TRUE(readiness.ready());
    EXPECT_FALSE(readiness.checking());
    EXPECT_FALSE(readiness.grid());
    EXPECT_TRUE(readiness.Keeps(LivePreviewDay::kPage));
    // A late answer after the checks ended changes nothing.
    EXPECT_FALSE(readiness.OnDay(LivePreviewDay::kGrid, true));
  }
}

// A page ready only through the fallback whose grid draws after its checks ended (slow Wi-Fi: shown
// at 6 s, checks over at 11 s, the grid at 12 s) is rechecked while the card shows it, and a show's retrim or a
// recheck that finds the grid makes it ready by its grid, so a sleeping row's next event can come from it.
TEST(CluLivePreviewTest, AFallbackPageWhoseGridDrawsLateBecomesReadyByItsGrid) {
  LivePreviewReadiness readiness;
  readiness.Restart();
  EXPECT_FALSE(readiness.Rechecks());
  for (int i = 0; i < kLivePreviewFallbackChecks; ++i) {
    ASSERT_TRUE(readiness.Check(false, true).ask) << i;
    readiness.OnDay(LivePreviewDay::kPage, true);
  }
  ASSERT_TRUE(readiness.ready());
  // Its checks still run: they find the grid, no recheck needed yet.
  EXPECT_FALSE(readiness.Rechecks());
  while (!readiness.Check(false, true).stop) {
    readiness.OnDay(LivePreviewDay::kPage, true);
  }
  EXPECT_FALSE(readiness.checking());
  EXPECT_FALSE(readiness.grid());
  EXPECT_TRUE(readiness.Rechecks());
  // Still only drawn, blank, or a document that may not show: no change, the rechecks go on.
  EXPECT_FALSE(readiness.OnLateGrid(LivePreviewDay::kPage, true));
  EXPECT_FALSE(readiness.OnLateGrid(LivePreviewDay::kNothing, true));
  EXPECT_FALSE(readiness.OnLateGrid(LivePreviewDay::kGrid, false));
  EXPECT_TRUE(readiness.Rechecks());
  EXPECT_FALSE(readiness.grid());
  // The grid drew.
  EXPECT_TRUE(readiness.OnLateGrid(LivePreviewDay::kGrid, true));
  EXPECT_TRUE(readiness.ready());
  EXPECT_TRUE(readiness.grid());
  EXPECT_FALSE(readiness.checking());
  EXPECT_FALSE(readiness.Rechecks());
  // Once only, and now Calendar redrawing it without the grid hides it until the checks find the grid again.
  EXPECT_FALSE(readiness.OnLateGrid(LivePreviewDay::kGrid, true));
  EXPECT_FALSE(readiness.Keeps(LivePreviewDay::kPage));
  EXPECT_TRUE(readiness.Keeps(LivePreviewDay::kGrid));

  // A page ready by its grid, one never ready, and a dead renderer's never take a late grid nor recheck.
  LivePreviewReadiness drawn;
  drawn.Restart();
  ASSERT_TRUE(drawn.Check(false, true).ask);
  ASSERT_TRUE(drawn.OnDay(LivePreviewDay::kGrid, true));
  EXPECT_FALSE(drawn.Rechecks());
  EXPECT_FALSE(drawn.OnLateGrid(LivePreviewDay::kGrid, true));
  LivePreviewReadiness waiting;
  waiting.Restart();
  EXPECT_FALSE(waiting.OnLateGrid(LivePreviewDay::kGrid, true));
  EXPECT_FALSE(waiting.ready());
  EXPECT_FALSE(waiting.Rechecks());
  readiness.Reset();
  EXPECT_FALSE(readiness.OnLateGrid(LivePreviewDay::kGrid, true));
  EXPECT_FALSE(readiness.Rechecks());
}

// The check budget counts from the document's load. A page that loads for 8 s and draws its grid at
// 12 s (slow hotel Wi-Fi) still becomes ready; a document that never stops loading is checked as loaded after
// kLivePreviewMaxLoadingChecks, so the checks always end.
TEST(CluLivePreviewTest, TheCheckBudgetCountsFromTheLoad) {
  LivePreviewReadiness slow;
  slow.Restart();
  for (int i = 0; i < 80; ++i) {
    const LivePreviewReadiness::Step step = slow.Check(/*loading=*/true, true);
    EXPECT_FALSE(step.ask) << i;
    EXPECT_FALSE(step.stop) << i;
  }
  for (int i = 0; i < 40; ++i) {
    const LivePreviewReadiness::Step step = slow.Check(false, true);
    ASSERT_FALSE(step.stop) << i;
    ASSERT_TRUE(step.ask) << i;
    EXPECT_FALSE(slow.OnDay(LivePreviewDay::kNothing, true));
  }
  ASSERT_TRUE(slow.Check(false, true).ask);
  EXPECT_TRUE(slow.OnDay(LivePreviewDay::kGrid, true));

  // Never stops loading: no question until kLivePreviewMaxLoadingChecks, then it is checked as loaded.
  LivePreviewReadiness stuck;
  stuck.Restart();
  for (int i = 1; i < kLivePreviewMaxLoadingChecks; ++i) {
    EXPECT_FALSE(stuck.Check(true, true).ask) << i;
  }
  EXPECT_TRUE(stuck.Check(true, true).ask);
  EXPECT_TRUE(stuck.OnDay(LivePreviewDay::kGrid, true));
}

// Never drawn (an error page, a sign-in page, an empty body): the checks run out and it is never ready.
TEST(CluLivePreviewTest, ChecksThatRunOutLeaveItNotReady) {
  // A loaded document that may not show (a sign-in or error page) gives up at its first check, one
  // that may show after the whole budget.
  for (bool document_ok : {true, false}) {
    LivePreviewReadiness never;
    never.Restart();
    const int budget = document_ok ? kLivePreviewMaxChecks : 1;
    for (int i = 1; i < budget; ++i) {
      const LivePreviewReadiness::Step step = never.Check(false, document_ok);
      EXPECT_FALSE(step.stop) << i;
      EXPECT_EQ(step.ask, document_ok) << i;
      if (step.ask) {
        EXPECT_FALSE(never.OnDay(LivePreviewDay::kNothing, true));
      }
    }
    EXPECT_FALSE(never.gave_up());
    EXPECT_TRUE(never.Check(false, document_ok).stop);
    EXPECT_FALSE(never.ready());
    EXPECT_FALSE(never.checking());
    EXPECT_TRUE(never.gave_up());
    // A late answer after the checks ran out does not make it ready either.
    EXPECT_FALSE(never.OnDay(LivePreviewDay::kGrid, true));
    EXPECT_FALSE(never.ready());
  }
  // A document that never stops loading ends too.
  LivePreviewReadiness loading;
  loading.Restart();
  int checks = 0;
  while (!loading.Check(true, false).stop) {
    ASSERT_LT(++checks, kLivePreviewMaxLoadingChecks + kLivePreviewMaxChecks);
  }
  EXPECT_FALSE(loading.checking());
  EXPECT_TRUE(loading.gave_up());
}

// A sign-in or error page is known at its first load, never after 5 s: the first check of a loaded
// document that may not show gives up. A sign-in redirect on its way, or a document still loading, never counts, and
// Google answering the account's page after a sign-in page starts the checks over (a new document, Restart()).
TEST(CluLivePreviewTest, ASignInOrErrorPageGivesUpAtItsFirstLoadedCheck) {
  LivePreviewReadiness readiness;
  readiness.Restart();
  // The companion loading, then redirecting: loading checks never count.
  for (int i = 0; i < 20; ++i) {
    ASSERT_FALSE(readiness.Check(true, i % 2 == 0).stop) << i;
  }
  EXPECT_FALSE(readiness.gave_up());
  // accounts.google.com loaded: given up at once.
  const LivePreviewReadiness::Step step = readiness.Check(false, false);
  EXPECT_TRUE(step.stop);
  EXPECT_FALSE(step.ask);
  EXPECT_TRUE(readiness.gave_up());
  EXPECT_FALSE(readiness.checking());
  EXPECT_FALSE(readiness.ready());
  // Google sends it on to the account's page (a session that was only stale): the new document is checked from the
  // start, still given up until its grid draws.
  readiness.Restart();
  EXPECT_TRUE(readiness.gave_up());
  ASSERT_TRUE(readiness.Check(false, true).ask);
  EXPECT_TRUE(readiness.OnDay(LivePreviewDay::kGrid, true));
  EXPECT_FALSE(readiness.gave_up());
}

// A page that gave up keeps the plain card while it tries again, until it is ready; ready through the
// fallback whose checks then ran out is not giving up.
TEST(CluLivePreviewTest, APageThatGaveUpStaysPlainUntilItIsReady) {
  LivePreviewReadiness readiness;
  readiness.Restart();
  while (!readiness.Check(false, true).stop) {
    readiness.OnDay(LivePreviewDay::kNothing, true);
  }
  ASSERT_TRUE(readiness.gave_up());
  // Tried again (a hover, a retry, a new document): still given up while it checks.
  readiness.Restart();
  EXPECT_TRUE(readiness.checking());
  EXPECT_TRUE(readiness.gave_up());
  ASSERT_TRUE(readiness.Check(false, true).ask);
  EXPECT_TRUE(readiness.OnDay(LivePreviewDay::kGrid, true));
  EXPECT_FALSE(readiness.gave_up());

  // Shown through the fallback, its checks run out without the grid: it stays ready, never plain.
  LivePreviewReadiness fallback;
  fallback.Restart();
  bool ready = false;
  while (!fallback.Check(false, true).stop) {
    ready = fallback.OnDay(LivePreviewDay::kPage, true) || ready;
  }
  EXPECT_TRUE(ready);
  EXPECT_TRUE(fallback.ready());
  EXPECT_FALSE(fallback.gave_up());
  // A dead renderer starts over; the hover builds it again behind the plain card.
  readiness.Reset();
  EXPECT_FALSE(readiness.gave_up());
}

// The card is the plain card (icon and title) from the first frame of a first hover, and stays so
// until its page is ready; only a ready page this hover keeps gives the day view.
TEST(CluLivePreviewTest, AFirstHoverIsPlainAtOnce) {
  const std::string url = "https://calendar.google.com/calendar/u/0/companion";
  const base::Time now = base::Time::Now();
  // No page yet: the hover builds one behind the plain card.
  EXPECT_TRUE(LivePreviewPlain(nullptr, url, true, now));
  KeptLivePreview kept;
  kept.url = url;
  kept.sized = true;
  // Loading, then on its first checks.
  kept.loading = true;
  kept.checking = true;
  EXPECT_TRUE(LivePreviewPlain(&kept, url, true, now));
  kept.loading = false;
  EXPECT_TRUE(LivePreviewPlain(&kept, url, true, now));
  // A dead renderer the hover builds again.
  KeptLivePreview crashed = kept;
  crashed.crashed = true;
  EXPECT_TRUE(LivePreviewPlain(&crashed, url, true, now));
}

// The page ready on today's document swaps the plain card for the day view; one from an earlier day
// loads again behind the plain card.
TEST(CluLivePreviewTest, AReadyPageSwapsToTheDayView) {
  const std::string url = "https://calendar.google.com/calendar/u/0/companion";
  const base::Time now = base::Time::Now();
  KeptLivePreview kept;
  kept.url = url;
  kept.sized = true;
  kept.checking = true;
  ASSERT_TRUE(LivePreviewPlain(&kept, url, true, now));
  kept.checking = false;
  kept.ready = true;
  kept.drawn_day = now.LocalMidnight();
  EXPECT_FALSE(LivePreviewPlain(&kept, url, true, now));
  // Ready through the fallback, its checks still running for the grid: the day view as drawn.
  kept.checking = true;
  EXPECT_FALSE(LivePreviewPlain(&kept, url, true, now));
  kept.checking = false;
  // Drawn yesterday: it loads again, plain until it is ready today.
  kept.drawn_day = (now - base::Days(1)).LocalMidnight();
  EXPECT_TRUE(LivePreviewPlain(&kept, url, true, now));
  // The open day view whose page Calendar redraws (checked again in place) is plain until it is ready again.
  KeptLivePreview redrawn;
  redrawn.url = url;
  redrawn.sized = true;
  redrawn.checking = true;
  redrawn.drawn_day = now.LocalMidnight();
  EXPECT_TRUE(LivePreviewPlain(&redrawn, url, true, now));
}

// Signed out, Google's sign-in page; offline, Chromium's error page. Both give up at their first
// loaded check and the card stays plain on this hover and every later one, also while the page tries again.
TEST(CluLivePreviewTest, ASignedOutOrErrorPageStaysPlain) {
  const std::string url = "https://calendar.google.com/calendar/u/0/companion";
  const base::Time now = base::Time::Now();
  {
    LivePreviewReadiness readiness;
    readiness.Restart();
    ASSERT_TRUE(readiness.Check(false, false).stop);
    KeptLivePreview kept;
    kept.url = url;
    kept.sized = true;
    kept.failed = true;
    kept.ready = readiness.ready();
    kept.checking = readiness.checking();
    kept.gave_up = readiness.gave_up();
    EXPECT_TRUE(LivePreviewPlain(&kept, url, true, now));
    // The next hover loads it again (kLoad), plain while it loads and checks.
    EXPECT_EQ(NextLivePreviewStep(&kept, url, true, now),
              LivePreviewStep::kLoad);
    readiness.Restart();
    kept.failed = false;
    kept.loading = true;
    kept.checking = readiness.checking();
    kept.gave_up = readiness.gave_up();
    EXPECT_TRUE(LivePreviewPlain(&kept, url, true, now));
    // Still signed out or offline when it loaded.
    kept.loading = false;
    kept.failed = true;
    EXPECT_TRUE(LivePreviewPlain(&kept, url, true, now));
  }
}

// The day grid script's answer stands for a show for a second, so the plain card turning into the day view lands
// its page at once instead of after a bare frame and another answer.
TEST(CluLivePreviewTest, AnAnswerJustGivenNeedsNoTrim) {
  const base::TimeTicks at = base::TimeTicks::Now();
  EXPECT_FALSE(LivePreviewAnswerFresh(base::TimeTicks(), at));
  EXPECT_TRUE(LivePreviewAnswerFresh(at, at));
  EXPECT_TRUE(LivePreviewAnswerFresh(at, at + base::Milliseconds(999)));
  EXPECT_FALSE(LivePreviewAnswerFresh(at, at + kLivePreviewAnswerFresh));
  EXPECT_FALSE(LivePreviewAnswerFresh(at, at + base::Hours(3)));
  EXPECT_FALSE(LivePreviewAnswerFresh(at + base::Seconds(1), at));
}

// A page that commits a new document is not ready until the new one passes the checks; a dead
// renderer is neither ready nor checking.
TEST(CluLivePreviewTest, ANewDocumentStartsTheChecksOver) {
  LivePreviewReadiness readiness;
  readiness.Restart();
  ASSERT_TRUE(readiness.Check(false, true).ask);
  ASSERT_TRUE(readiness.OnDay(LivePreviewDay::kGrid, true));
  readiness.Restart();
  EXPECT_FALSE(readiness.ready());
  EXPECT_TRUE(readiness.checking());
  // A header answer for the old document never counts once the caller drops it; the new one asks again.
  EXPECT_FALSE(readiness.Check(true, true).ask);
  EXPECT_TRUE(readiness.Check(false, true).ask);
  readiness.Reset();
  EXPECT_FALSE(readiness.ready());
  EXPECT_FALSE(readiness.checking());
  EXPECT_TRUE(readiness.Check(false, true).stop);
}

// A page lands 100 ms after the card's grow started (the overlay's animationstart), never
// counted from when the browser asked for the card. With no report, it lands kLivePreviewGrowWaitMax after the card
// opened.
TEST(CluLivePreviewTest, APageLandsOnceTheCardHasGrown) {
  const base::TimeTicks opened = base::TimeTicks::Now();
  const base::TimeTicks grow = opened + base::Milliseconds(30);
  EXPECT_EQ(LivePreviewPlaceDelay(opened, grow, grow), kLivePreviewCardGrow);
  EXPECT_EQ(LivePreviewPlaceDelay(opened, grow, grow + base::Milliseconds(40)),
            base::Milliseconds(60));
  EXPECT_EQ(LivePreviewPlaceDelay(opened, grow, grow + kLivePreviewCardGrow),
            base::TimeDelta());
  EXPECT_EQ(LivePreviewPlaceDelay(opened, grow, grow + base::Seconds(3)),
            base::TimeDelta());
  // No grow reported yet: wait for it, up to kLivePreviewGrowWaitMax after the card opened.
  EXPECT_EQ(LivePreviewPlaceDelay(opened, base::TimeTicks(), opened + base::Milliseconds(100)),
            kLivePreviewGrowWaitMax - base::Milliseconds(100));
  EXPECT_EQ(LivePreviewPlaceDelay(opened, base::TimeTicks(), opened + kLivePreviewGrowWaitMax),
            base::TimeDelta());
  EXPECT_EQ(LivePreviewPlaceDelay(base::TimeTicks(), base::TimeTicks(), opened),
            base::TimeDelta());
  EXPECT_EQ(kLivePreviewCardGrow, base::Milliseconds(100));
  EXPECT_GT(kLivePreviewGrowWaitMax, kLivePreviewCardGrow);
}

// Calendar's page shows only once ready on its current document, has its header trimmed
// again before it shows again (never after), then waits out the grow; a page already on the card only follows it
// (moving between accounts or a redraw adds no wait).
TEST(CluLivePreviewTest, APageIsTrimmedAgainBeforeItShows) {
  EXPECT_EQ(NextLivePreviewPlaceStep({}), LivePreviewPlaceStep::kHide);
  LivePreviewPlacement calendar;
  calendar.page = true;
  calendar.sized = true;
  // Not ready (checks running, ran out, an error or sign-in document, drew on an earlier day): the bare frame.
  EXPECT_EQ(NextLivePreviewPlaceStep(calendar), LivePreviewPlaceStep::kHide);
  calendar.shown = true;
  EXPECT_EQ(NextLivePreviewPlaceStep(calendar), LivePreviewPlaceStep::kHide);
  calendar.shown = false;
  calendar.ready = true;
  calendar.wait = base::Milliseconds(60);
  EXPECT_EQ(NextLivePreviewPlaceStep(calendar), LivePreviewPlaceStep::kTrim);
  calendar.trimmed = true;
  EXPECT_EQ(NextLivePreviewPlaceStep(calendar), LivePreviewPlaceStep::kWait);
  calendar.wait = base::TimeDelta();
  EXPECT_EQ(NextLivePreviewPlaceStep(calendar), LivePreviewPlaceStep::kShow);
  // On the card: it follows the card at once, whatever the wait.
  calendar.shown = true;
  calendar.trimmed = false;
  calendar.wait = base::Milliseconds(60);
  EXPECT_EQ(NextLivePreviewPlaceStep(calendar), LivePreviewPlaceStep::kShow);
  // A page sized to the card has no checks or trim: it shows once the card has grown.
  LivePreviewPlacement card_sized;
  card_sized.page = true;
  card_sized.wait = base::Milliseconds(60);
  EXPECT_EQ(NextLivePreviewPlaceStep(card_sized), LivePreviewPlaceStep::kWait);
  card_sized.wait = base::TimeDelta();
  EXPECT_EQ(NextLivePreviewPlaceStep(card_sized), LivePreviewPlaceStep::kShow);
}

// The card moving from account A's row to account B's never leaves A's page up while B's is hidden,
// scrolled to the current hour or waiting (A would show at the old place, for the wrong row). Only B landing keeps A
// for one task, so the card never blinks between two drawn pages.
TEST(CluLivePreviewTest, AnotherAccountsPageGoesUnlessThisOneLands) {
  EXPECT_FALSE(LivePreviewOthersStay(LivePreviewPlaceStep::kHide));
  EXPECT_FALSE(LivePreviewOthersStay(LivePreviewPlaceStep::kTrim));
  EXPECT_FALSE(LivePreviewOthersStay(LivePreviewPlaceStep::kWait));
  EXPECT_TRUE(LivePreviewOthersStay(LivePreviewPlaceStep::kShow));
  // B kept, ready, hidden: it is scrolled first, and A goes at once.
  LivePreviewPlacement second;
  second.page = true;
  second.sized = true;
  second.ready = true;
  EXPECT_FALSE(LivePreviewOthersStay(NextLivePreviewPlaceStep(second)));
  second.trimmed = true;
  EXPECT_TRUE(LivePreviewOthersStay(NextLivePreviewPlaceStep(second)));
}

// A pinned Calendar row reads its next event from its own tab while that tab is awake, and from the
// card's companion page only while the tab sleeps and once the companion's day grid drew. A companion shown through
// the fallback never gives the line, and never takes away the line a loaded tab gives.
TEST(CluLivePreviewTest, TheRowsNextEventComesFromItsTabUnlessItSleeps) {
  struct Case {
    bool tab_awake;
    bool tab_on_calendar;
    bool tab_loading_calendar;
    bool companion_grid;
    CalendarLineSource source;
  };
  for (const Case& c : std::vector<Case>{
           // Loaded on Calendar: the tab, whatever the companion did.
           {true, true, false, true, CalendarLineSource::kTab},
           {true, true, false, false, CalendarLineSource::kTab},
           // Waking, or loading Calendar again: the line it showed stays, never read from the companion.
           {true, false, true, true, CalendarLineSource::kKeep},
           {true, false, true, false, CalendarLineSource::kKeep},
           // On another site, or loading one: nothing, never the companion.
           {true, false, false, true, CalendarLineSource::kNone},
           {true, false, false, false, CalendarLineSource::kNone},
           // Asleep: the companion once its grid drew; one shown through the fallback (or none) gives nothing.
           {false, false, false, true, CalendarLineSource::kCompanion},
           {false, false, false, false, CalendarLineSource::kNone},
       }) {
    CalendarLineInputs inputs;
    inputs.tab_awake = c.tab_awake;
    inputs.tab_on_calendar = c.tab_on_calendar;
    inputs.tab_loading_calendar = c.tab_loading_calendar;
    inputs.companion_grid = c.companion_grid;
    EXPECT_EQ(CalendarLineSourceOf(inputs), c.source)
        << c.tab_awake << c.tab_on_calendar << c.tab_loading_calendar
        << c.companion_grid;
  }
  // grid() is set only by the day grid: a page made ready by the fallback is ready without it.
  LivePreviewReadiness fallback;
  fallback.Restart();
  for (int i = 0; i < kLivePreviewFallbackChecks; ++i) {
    ASSERT_TRUE(fallback.Check(false, true).ask) << i;
    fallback.OnDay(LivePreviewDay::kPage, true);
  }
  EXPECT_TRUE(fallback.ready());
  EXPECT_FALSE(fallback.grid());
  LivePreviewReadiness drawn;
  drawn.Restart();
  ASSERT_TRUE(drawn.Check(false, true).ask);
  EXPECT_TRUE(drawn.OnDay(LivePreviewDay::kGrid, true));
  EXPECT_TRUE(drawn.grid());
  EXPECT_FALSE(LivePreviewReadiness().grid());
}

// A waking row keeps the line its companion gave until its tab's own first read lands. Calendar
// draws its chips after the load, so an empty read on a page that never gave a line, inside its retry window, keeps
// the line and reads again in 5 s; once the page gave a line, its window ended, or it is the companion (read only once
// its grid drew), an empty read means no event is left today and clears it.
TEST(CluLivePreviewTest, AWakingRowKeepsItsLineUntilItsTabAnswers) {
  struct Case {
    bool answered;
    bool window_over;
    bool drawn;
    bool settled;
  };
  for (const Case& c : std::vector<Case>{
           {false, false, false, false},
           {true, false, false, true},
           {false, true, false, true},
           {false, false, true, true},
           {true, true, true, true},
       }) {
    CalendarReadState state;
    state.answered = c.answered;
    state.window_over = c.window_over;
    state.drawn = c.drawn;
    EXPECT_EQ(CalendarReadSettled(state), c.settled)
        << c.answered << c.window_over << c.drawn;
  }
}

// The next read comes from the page's own answers. The companion, read once its grid drew, clears
// the line at once on an empty answer but is read again in 5 s inside its retry window, as Google may draw its chips
// after the grid; once it gave a line or the window ended, every 30 s.
TEST(CluLivePreviewTest, TheNextReadIsSoonUntilThePageAnswersOrItsWindowEnds) {
  struct Case {
    bool answered;
    bool window_over;
    bool drawn;
    base::TimeDelta interval;
  };
  for (const Case& c : std::vector<Case>{
           {false, false, false, kCalendarRetryInterval},
           {false, false, true, kCalendarRetryInterval},
           {true, false, false, kCalendarReadInterval},
           {true, false, true, kCalendarReadInterval},
           {false, true, false, kCalendarReadInterval},
           {false, true, true, kCalendarReadInterval},
       }) {
    CalendarReadState state;
    state.answered = c.answered;
    state.window_over = c.window_over;
    state.drawn = c.drawn;
    EXPECT_EQ(CalendarReadInterval(state), c.interval)
        << c.answered << c.window_over << c.drawn;
  }
  EXPECT_EQ(kCalendarRetryInterval, base::Seconds(5));
  EXPECT_EQ(kCalendarReadInterval, base::Seconds(30));
}

// A line the row hid (it read nothing: its tab on another site, or asleep with no companion grid)
// is gone for good. Neither a later page's empty answer nor a waking tab brings it back; a new day clears every row.
TEST(CluLivePreviewTest, ALineTheRowHidIsNeverShownAgain) {
  CalendarLines lines;
  lines.Read("cal", 7);
  EXPECT_TRUE(lines.OnAnswer("cal", 7, false, "Event at 4:30 PM"));
  EXPECT_EQ(lines.Line("cal"), "Event at 4:30 PM");
  EXPECT_TRUE(lines.Answered("cal", 7));
  EXPECT_FALSE(lines.OnAnswer("cal", 7, false, "Event at 4:30 PM"));

  lines.Forget("cal");
  EXPECT_EQ(lines.Line("cal"), "");
  EXPECT_FALSE(lines.Answered("cal", 7));
  // The tab wakes: it keeps no line, and its first empty answer inside its window has none to keep.
  lines.Keep("cal");
  EXPECT_EQ(lines.Line("cal"), "");
  lines.Read("cal", 9);
  EXPECT_FALSE(lines.OnAnswer("cal", 9, false, ""));
  EXPECT_EQ(lines.Line("cal"), "");
  EXPECT_TRUE(lines.OnAnswer("cal", 9, false, "Event at 5:00 PM"));

  // An unsettled empty answer keeps the line; a settled one clears it.
  EXPECT_FALSE(lines.OnAnswer("cal", 9, false, ""));
  EXPECT_EQ(lines.Line("cal"), "Event at 5:00 PM");
  EXPECT_TRUE(lines.OnAnswer("cal", 9, true, ""));
  EXPECT_EQ(lines.Line("cal"), "");

  lines.Read("cal", 9);
  lines.Read("other", 3);
  ASSERT_TRUE(lines.OnAnswer("cal", 9, true, "Event at 6:00 PM"));
  ASSERT_TRUE(lines.OnAnswer("other", 3, true, "Event at 9:00 AM"));
  lines.Clear();
  EXPECT_EQ(lines.Line("cal"), "");
  EXPECT_EQ(lines.Line("other"), "");
  EXPECT_FALSE(lines.Answered("cal", 9));
  // Yesterday's read still on its way is dropped.
  EXPECT_FALSE(lines.OnAnswer("cal", 9, true, "Event at 6:00 PM"));
  EXPECT_EQ(lines.Line("cal"), "");
}

// An answer counts only from the page the row reads now. The companion's late answer after the row
// woke onto its tab, the tab's after it slept, or any answer while the row keeps its line or reads nothing is dropped.
TEST(CluLivePreviewTest, AnAnswerFromAPageTheRowNoLongerReadsIsDropped) {
  CalendarLines lines;
  EXPECT_FALSE(lines.OnAnswer("cal", 4, true, "Event at 4:30 PM"));
  EXPECT_EQ(lines.Line("cal"), "");

  lines.Read("cal", 4);  // The companion.
  ASSERT_TRUE(lines.OnAnswer("cal", 4, true, "Event at 4:30 PM"));
  lines.Read("cal", 8);  // The row's tab woke.
  EXPECT_FALSE(lines.OnAnswer("cal", 4, true, ""));
  EXPECT_FALSE(lines.OnAnswer("cal", 4, true, "Event at 11:00 PM"));
  EXPECT_EQ(lines.Line("cal"), "Event at 4:30 PM");
  EXPECT_TRUE(lines.OnAnswer("cal", 8, false, "Event at 5:00 PM"));
  EXPECT_TRUE(lines.Answered("cal", 8));

  // Loading again (kKeep): the old page's answer is dropped and the line stays.
  lines.Keep("cal");
  EXPECT_FALSE(lines.OnAnswer("cal", 8, true, ""));
  EXPECT_EQ(lines.Line("cal"), "Event at 5:00 PM");

  // Reading nothing (kNone): dropped, and no line comes back.
  lines.Read("cal", 8);
  lines.Forget("cal");
  EXPECT_FALSE(lines.OnAnswer("cal", 8, true, "Event at 5:00 PM"));
  EXPECT_EQ(lines.Line("cal"), "");

  // Another row's answer never touches this one.
  lines.Read("cal", 8);
  lines.Read("work", 8);
  ASSERT_TRUE(lines.OnAnswer("work", 8, true, "Event at 9:00 AM"));
  EXPECT_EQ(lines.Line("cal"), "");
}

// A background companion that failed or never became ready tries again 30 s after it first gave
// up, then every 60 s.
TEST(CluLivePreviewTest, ABackgroundPageRetriesWithABackoff) {
  EXPECT_EQ(LivePreviewRetryDelay(0), base::Seconds(30));
  EXPECT_EQ(LivePreviewRetryDelay(1), base::Seconds(60));
  EXPECT_EQ(LivePreviewRetryDelay(20), base::Seconds(60));

  // One Google sent elsewhere (signed out, another account) stops after kLivePreviewMaxRetries tries; an error page, a
  // page that never committed or its own document keeps trying.
  const std::string key = "https://calendar.google.com/calendar/u/0";
  for (const char* url :
       {"https://accounts.google.com/v3/signin/identifier?continue=x",
        "https://calendar.google.com/calendar/u/1/companion"}) {
    LivePreviewDocument elsewhere;
    elsewhere.committed_url = url;
    EXPECT_TRUE(LivePreviewRetries(kLivePreviewMaxRetries - 1, elsewhere, key))
        << url;
    EXPECT_FALSE(LivePreviewRetries(kLivePreviewMaxRetries, elsewhere, key))
        << url;
    EXPECT_TRUE(LivePreviewElsewhere(elsewhere, key)) << url;
  }
  LivePreviewDocument own;
  own.committed_url = "https://calendar.google.com/calendar/u/0/companion";
  EXPECT_TRUE(LivePreviewRetries(20, own, key));
  LivePreviewDocument offline = own;
  offline.error = true;
  EXPECT_TRUE(LivePreviewRetries(20, offline, key));
  LivePreviewDocument blank;
  blank.committed_url = "about:blank";
  EXPECT_TRUE(LivePreviewRetries(20, blank, key));
  EXPECT_TRUE(LivePreviewRetries(20, LivePreviewDocument(), key));
  // Only a page sent elsewhere loses the account's known day; offline keeps it.
  EXPECT_FALSE(LivePreviewElsewhere(own, key));
  EXPECT_FALSE(LivePreviewElsewhere(offline, key));
  EXPECT_FALSE(LivePreviewElsewhere(blank, key));
  EXPECT_FALSE(LivePreviewElsewhere(LivePreviewDocument(), key));
}

}  // namespace
}  // namespace clu
