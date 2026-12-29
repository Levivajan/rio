// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_update_rules.h"

#include <string>
#include <vector>

#include "base/test/simple_test_clock.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace clu {
namespace {

// base64 of 32 bytes, the shape of SUPublicEDKey.
constexpr char kKey[] = "7i3naQJSgCQEUycqa7pCGgNYG6Fp9205t++5GgJ851A=";

TEST(CluUpdateRulesTest, FeedsAreHttpsOrThisMac) {
  EXPECT_TRUE(IsAllowedFeedUrl(GURL("https://updates.example/clu/appcast.xml")));
  EXPECT_TRUE(IsAllowedFeedUrl(GURL("http://127.0.0.1:47811/appcast.xml")));
  EXPECT_TRUE(IsAllowedFeedUrl(GURL("http://localhost:8000/appcast.xml")));
  EXPECT_TRUE(IsAllowedFeedUrl(GURL("http://[::1]:8000/appcast.xml")));

  EXPECT_FALSE(IsAllowedFeedUrl(GURL("http://updates.example/appcast.xml")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("http://127.0.0.2/appcast.xml")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("http://foo.localhost/appcast.xml")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("ftp://updates.example/appcast.xml")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("file:///tmp/appcast.xml")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("javascript:alert(1)")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("https://user:pw@updates.example/a.xml")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("https://updates.example/a.xml#x")));
  EXPECT_FALSE(IsAllowedFeedUrl(GURL("not a url")));
  EXPECT_FALSE(IsAllowedFeedUrl(
      GURL("https://updates.example/" + std::string(kMaxFeedUrlLength, 'a'))));
}

TEST(CluUpdateRulesTest, ConfigNeedsAGoodFeedAndA32ByteKey) {
  base::expected<UpdateConfig, std::string> config =
      ParseUpdateConfig("https://updates.example/appcast.xml", kKey);
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(GURL("https://updates.example/appcast.xml"), config->feed_url);
  EXPECT_EQ(kKey, config->public_key);
  // Whitespace around the key, as a plist edit may leave it.
  EXPECT_TRUE(ParseUpdateConfig("https://updates.example/appcast.xml",
                                std::string(" ") + kKey + "\n")
                  .has_value());

  EXPECT_FALSE(ParseUpdateConfig("", kKey).has_value());
  EXPECT_FALSE(
      ParseUpdateConfig("http://updates.example/appcast.xml", kKey).has_value());
  EXPECT_FALSE(
      ParseUpdateConfig("https://updates.example/appcast.xml", "").has_value());
  EXPECT_FALSE(ParseUpdateConfig("https://updates.example/appcast.xml",
                                 "not base64!")
                   .has_value());
  // 31 and 34 bytes.
  EXPECT_FALSE(ParseUpdateConfig("https://updates.example/appcast.xml",
                                 "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==")
                   .has_value());
  EXPECT_FALSE(ParseUpdateConfig("https://updates.example/appcast.xml",
                                 "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==")
                   .has_value());
  EXPECT_FALSE(ParseUpdateConfig(std::string(kMaxFeedUrlLength + 1, 'h'), kKey)
                   .has_value());
}

TEST(CluUpdateRulesTest, VersionsFromTheFeedAreCleanedOrDropped) {
  EXPECT_EQ("158.0.8127.19", CleanUpdateVersion("158.0.8127.19"));
  EXPECT_EQ("159.0.1 beta", CleanUpdateVersion("  159.0.1 beta \n"));
  EXPECT_EQ("2.0+build_7-rc", CleanUpdateVersion("2.0+build_7-rc"));
  EXPECT_FALSE(CleanUpdateVersion(""));
  EXPECT_FALSE(CleanUpdateVersion("   "));
  EXPECT_FALSE(CleanUpdateVersion("<script>"));
  EXPECT_FALSE(CleanUpdateVersion("1.0\x07"));
  EXPECT_FALSE(CleanUpdateVersion("1.0\n2.0"));
  EXPECT_FALSE(CleanUpdateVersion("\xE2\x80\xAE" "1.0"));
  EXPECT_FALSE(CleanUpdateVersion(std::string(kMaxUpdateVersionLength + 1, '1')));
  EXPECT_EQ(std::string(kMaxUpdateVersionLength, '1'),
            CleanUpdateVersion(std::string(kMaxUpdateVersionLength, '1')));
}

TEST(CluUpdateRulesTest, NamesMatchTheTsTypes) {
  EXPECT_EQ("unavailable", UpdateStatusName(UpdateStatus::kUnavailable));
  EXPECT_EQ("idle", UpdateStatusName(UpdateStatus::kIdle));
  EXPECT_EQ("checking", UpdateStatusName(UpdateStatus::kChecking));
  EXPECT_EQ("downloading", UpdateStatusName(UpdateStatus::kDownloading));
  EXPECT_EQ("ready", UpdateStatusName(UpdateStatus::kReady));
  EXPECT_EQ("up-to-date", UpdateStatusName(UpdateStatus::kUpToDate));
  EXPECT_EQ("error", UpdateStatusName(UpdateStatus::kError));
  EXPECT_EQ("checking", UpdateCheckOutcomeName(UpdateCheckOutcome::kChecking));
  EXPECT_EQ("busy", UpdateCheckOutcomeName(UpdateCheckOutcome::kBusy));
  EXPECT_EQ("ready", UpdateCheckOutcomeName(UpdateCheckOutcome::kReady));
  EXPECT_EQ("unavailable",
            UpdateCheckOutcomeName(UpdateCheckOutcome::kUnavailable));
}

// Every Rio build shares Chromium's short version; sparkle:version (the CFBundleVersion) tells builds apart.
constexpr char kShort[] = "158.0.8127.18";
constexpr char kBuild[] = "8127.18.1350";
constexpr char kLaterBuild[] = "8127.18.1360";

TEST(CluUpdateRulesTest, TheShownVersionIsTheShortVersionWithTheBuild) {
  EXPECT_EQ("158.0.8127.18 (build 1322)",
            UpdateDisplayVersion("158.0.8127.18", "8127.18.1322"));
  EXPECT_EQ("158.0.8127.18 (build 1322)",
            UpdateDisplayVersion(" 158.0.8127.18 ", "1322"));
  EXPECT_EQ("build 1322", UpdateDisplayVersion("", "8127.18.1322"));
  EXPECT_EQ("build 1322", UpdateDisplayVersion("<b>", "8127.18.1322"));
  // A build whose last part is not a number, or junk, is left out.
  EXPECT_EQ("158.0.8127.18", UpdateDisplayVersion("158.0.8127.18", ""));
  EXPECT_EQ("158.0.8127.18",
            UpdateDisplayVersion("158.0.8127.18", "8127.18.beta"));
  EXPECT_EQ("158.0.8127.18", UpdateDisplayVersion("158.0.8127.18", "8127.18."));
  EXPECT_EQ("158.0.8127.18",
            UpdateDisplayVersion("158.0.8127.18", "8127.18.1322<x>"));
  EXPECT_FALSE(UpdateDisplayVersion("", ""));
  EXPECT_FALSE(UpdateDisplayVersion(std::string(500, '9'), "<script>"));
}

// Feeds may add the publish time to the short version, which older builds key a closed card on ("158.0.8127.18 from
// 2026-11-11 2330 UTC"); this build shows the version and the build once. A feed that names the build ("158.0.8127.18
// build 1360") is shown the same way.
TEST(CluUpdateRulesTest, AShortVersionWithMoreWordsShowsTheVersionAndBuild) {
  EXPECT_EQ("158.0.8127.18 (build 1380)",
            UpdateDisplayVersion("158.0.8127.18 from 2026-11-11 2330 UTC",
                                 "8127.18.1380"));
  EXPECT_EQ("158.0.8127.18 (build 1360)",
            UpdateDisplayVersion("158.0.8127.18 build 1360", "8127.18.1360"));
  EXPECT_EQ("build 1360", UpdateDisplayVersion("build 1360", "8127.18.1360"));
  EXPECT_EQ("158.0.8127.18 (build 1360)",
            UpdateDisplayVersion("158.0.8127.18 build 1341", "8127.18.1360"));
  EXPECT_EQ("158.0.8127.18rebuild (build 1360)",
            UpdateDisplayVersion("158.0.8127.18rebuild 1360", "8127.18.1360"));
  // A short version that does not start with a digit is shown whole.
  EXPECT_EQ("Rio next (build 1360)",
            UpdateDisplayVersion("Rio next", "8127.18.1360"));
  // Without a usable build the short version is shown as the feed wrote it.
  EXPECT_EQ("158.0.8127.18 build 1360",
            UpdateDisplayVersion("158.0.8127.18 build 1360", "8127.18.x"));
}

class CluUpdateModelTest : public testing::Test {
 protected:
  CluUpdateModelTest() {
    clock_.SetNow(base::Time::FromMillisecondsSinceUnixEpoch(1'800'000'000'000));
  }

  base::SimpleTestClock clock_;
  CluUpdateModel model_{&clock_};
};

TEST_F(CluUpdateModelTest, UnavailableUntilTheUpdaterStartsAndIgnoresEvents) {
  EXPECT_EQ(UpdateStatus::kUnavailable, model_.Snapshot().status);
  EXPECT_EQ(UpdateCheckOutcome::kUnavailable, model_.BeginCheck(true));
  EXPECT_FALSE(model_.OnFound(kBuild, kShort));
  EXPECT_FALSE(model_.OnReady(kBuild, kShort));
  EXPECT_FALSE(model_.OnError());
  EXPECT_EQ(UpdateStatus::kUnavailable, model_.Snapshot().status);
  EXPECT_FALSE(model_.Snapshot().checked_at);

  model_.SetAvailable();
  EXPECT_EQ(UpdateStatus::kIdle, model_.Snapshot().status);
}

TEST_F(CluUpdateModelTest, AUserCheckWithNothingNewToastsUpToDateOnTheClock) {
  model_.SetAvailable();
  EXPECT_EQ(UpdateCheckOutcome::kChecking, model_.BeginCheck(true));
  EXPECT_EQ(UpdateStatus::kChecking, model_.Snapshot().status);
  clock_.Advance(base::Seconds(3));
  EXPECT_EQ("Rio is up to date", model_.OnNotFound());
  const UpdateSnapshot snapshot = model_.Snapshot();
  EXPECT_EQ(UpdateStatus::kUpToDate, snapshot.status);
  EXPECT_FALSE(snapshot.version);
  EXPECT_EQ(1'800'000'003'000.0, snapshot.checked_at);
  // The cycle's end changes nothing more.
  model_.OnCycleFinished();
  EXPECT_EQ(UpdateStatus::kUpToDate, model_.Snapshot().status);
}

TEST_F(CluUpdateModelTest, ABackgroundCheckNeverToasts) {
  model_.SetAvailable();
  EXPECT_EQ(UpdateCheckOutcome::kChecking, model_.BeginCheck(false));
  EXPECT_FALSE(model_.OnNotFound());
  EXPECT_EQ(UpdateCheckOutcome::kChecking, model_.BeginCheck(false));
  EXPECT_FALSE(model_.OnFound(kBuild, kShort));
  EXPECT_EQ(UpdateStatus::kDownloading, model_.Snapshot().status);
  EXPECT_FALSE(model_.OnReady(kBuild, kShort));
  EXPECT_EQ(UpdateStatus::kReady, model_.Snapshot().status);
  EXPECT_EQ("158.0.8127.18 (build 1350)", model_.Snapshot().version);
}

TEST_F(CluUpdateModelTest, AFoundUpdateDownloadsThenStaysReady) {
  model_.SetAvailable();
  model_.BeginCheck(true);
  EXPECT_EQ("Downloading Rio 158.0.8127.18 (build 1350)…",
            model_.OnFound(kBuild, kShort));
  EXPECT_EQ(UpdateStatus::kDownloading, model_.Snapshot().status);
  EXPECT_EQ("Rio 158.0.8127.18 (build 1350) is ready",
            model_.OnReady(kBuild, kShort));
  EXPECT_TRUE(model_.ready());

  // Nothing takes the Relaunch button away: no check starts, a late error or "not found" changes nothing.
  EXPECT_EQ(UpdateCheckOutcome::kReady, model_.BeginCheck(true));
  EXPECT_EQ(UpdateCheckOutcome::kReady, model_.BeginCheck(false));
  EXPECT_FALSE(model_.OnError());
  EXPECT_FALSE(model_.OnNotFound());
  EXPECT_FALSE(model_.OnFound(kLaterBuild, kShort));
  model_.OnCycleFinished();
  EXPECT_EQ(UpdateStatus::kReady, model_.Snapshot().status);
  EXPECT_EQ("158.0.8127.18 (build 1350)", model_.Snapshot().version);
}

TEST_F(CluUpdateModelTest, AJunkVersionIsNeverShown) {
  model_.SetAvailable();
  model_.BeginCheck(true);
  EXPECT_EQ("Downloading the update…", model_.OnFound("<b>9</b>", "<b>9</b>"));
  EXPECT_FALSE(model_.Snapshot().version);
  EXPECT_EQ("The update is ready",
            model_.OnReady(std::string(500, '9'), std::string(500, '9')));
  EXPECT_FALSE(model_.Snapshot().version);
}

// The update card's close button hides the card for the ready build only.
TEST_F(CluUpdateModelTest, DismissHidesTheCardForThisBuildOnly) {
  EXPECT_FALSE(model_.Dismiss());
  model_.SetAvailable();
  EXPECT_FALSE(model_.Dismiss());
  EXPECT_FALSE(model_.dismissed_version());
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);

  EXPECT_TRUE(model_.Dismiss());
  EXPECT_EQ("build 8127.18.1350", model_.dismissed_version());
  EXPECT_TRUE(model_.Snapshot().dismissed);
  // Still ready: Sparkle installs it on quit.
  EXPECT_EQ(UpdateStatus::kReady, model_.Snapshot().status);
  EXPECT_TRUE(model_.ready());

  // A later build that becomes ready shows the card again, although it shares the short
  // version.
  model_.OnReady(kLaterBuild, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);
  EXPECT_EQ("158.0.8127.18 (build 1360)", model_.Snapshot().version);
  EXPECT_TRUE(model_.Dismiss());
  EXPECT_EQ("build 8127.18.1360", model_.dismissed_version());
  EXPECT_TRUE(model_.Snapshot().dismissed);
}

TEST_F(CluUpdateModelTest, AStoredDismissalHidesTheSameBuildAfterRelaunch) {
  model_.LoadDismissedVersion("build 8127.18.1350", clock_.Now());
  model_.SetAvailable();
  // Not ready yet: nothing to hide.
  EXPECT_FALSE(model_.Snapshot().dismissed);
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_TRUE(model_.Snapshot().dismissed);
  // Loaded once: a later load does not replace it.
  model_.LoadDismissedVersion("build 1.0", clock_.Now());
  EXPECT_TRUE(model_.Snapshot().dismissed);
  // Another build with the same short version shows the card.
  model_.OnReady(kLaterBuild, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);
}

// 1250 and 1310 stored the short version, which every build shares. It names no build, so
// it hides no build's card.
TEST_F(CluUpdateModelTest, AShortVersionStoredByAnOlderBuildHidesNothing) {
  model_.LoadDismissedVersion(kShort, clock_.Now());
  EXPECT_FALSE(model_.dismissed_version());
  model_.SetAvailable();
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);
  // Even a feed whose sparkle:version is that short version.
  model_.OnReady(kShort, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);
}

TEST_F(CluUpdateModelTest, AJunkOrEmptyStoredDismissalHidesNothing) {
  for (const std::string& stored :
       {std::string(), std::string("<script>"), std::string("8127.18.1350"),
        std::string("build "), std::string("build <script>"),
        std::string("build  8127.18.1350"), std::string("build 8127.18.1350\n"),
        std::string("BUILD 8127.18.1350"), std::string("build\t8127.18.1350"),
        "build " + std::string(500, '9')}) {
    model_.LoadDismissedVersion(stored, clock_.Now());
    EXPECT_FALSE(model_.dismissed_version()) << stored;
  }
  model_.SetAvailable();
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);
}

TEST_F(CluUpdateModelTest, AnUpdateWithNoVersionCanBeDismissedForThisRun) {
  model_.SetAvailable();
  model_.BeginCheck(false);
  model_.OnReady(std::string(500, '9'), kShort);
  EXPECT_FALSE(model_.Snapshot().version);
  EXPECT_TRUE(model_.Dismiss());
  EXPECT_EQ("", model_.dismissed_version());
  EXPECT_TRUE(model_.Snapshot().dismissed);
  model_.OnReady(kLaterBuild, kShort);
  EXPECT_FALSE(model_.Snapshot().dismissed);
}

// A closed card hides its build for a day, then comes back for the same build; closing it again hides it for another
// day.
TEST_F(CluUpdateModelTest, AClosedCardComesBackAfterADay) {
  model_.SetAvailable();
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_FALSE(model_.DismissalEnds());
  const base::Time closed = clock_.Now();
  EXPECT_TRUE(model_.Dismiss());
  EXPECT_EQ(closed, model_.dismissed_at());
  EXPECT_EQ(closed + kUpdateDismissalLifetime, model_.DismissalEnds());

  clock_.Advance(kUpdateDismissalLifetime - base::Seconds(1));
  EXPECT_TRUE(model_.Snapshot().dismissed);
  clock_.Advance(base::Seconds(1));
  EXPECT_FALSE(model_.Snapshot().dismissed);
  EXPECT_FALSE(model_.DismissalEnds());
  EXPECT_EQ(UpdateStatus::kReady, model_.Snapshot().status);

  EXPECT_TRUE(model_.Dismiss());
  EXPECT_TRUE(model_.Snapshot().dismissed);
  EXPECT_EQ(clock_.Now() + kUpdateDismissalLifetime, model_.DismissalEnds());
}

// A stored dismissal hides the card only within its day. A value stored without a time ("build 8127.41.1972" alone)
// has expired; so has a time ahead of the clock or a day old.
TEST_F(CluUpdateModelTest, AStoredDismissalHidesOnlyWithinItsDay) {
  constexpr char kStored[] = "build 8127.18.1350";
  const base::Time now = clock_.Now();
  for (const base::Time stored_at :
       {base::Time(), now - kUpdateDismissalLifetime,
        now - kUpdateDismissalLifetime - base::Days(30),
        now + base::Seconds(1), now + base::Days(400),
        base::Time::FromMillisecondsSinceUnixEpoch(1)}) {
    CluUpdateModel model(&clock_);
    model.LoadDismissedVersion(kStored, stored_at);
    EXPECT_FALSE(model.dismissed_version()) << stored_at;
    model.SetAvailable();
    model.BeginCheck(false);
    model.OnReady(kBuild, kShort);
    EXPECT_FALSE(model.Snapshot().dismissed) << stored_at;
  }

  model_.LoadDismissedVersion(kStored, now - base::Hours(23));
  model_.SetAvailable();
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_TRUE(model_.Snapshot().dismissed);
  EXPECT_EQ(now + base::Hours(1), model_.DismissalEnds());
  clock_.Advance(base::Hours(1));
  EXPECT_FALSE(model_.Snapshot().dismissed);

  // Junk stays junk with a good time.
  CluUpdateModel junk(&clock_);
  junk.LoadDismissedVersion("build <script>", clock_.Now());
  EXPECT_FALSE(junk.dismissed_version());
}

TEST(CluUpdateRulesTest, BuildsCompareAsNumbersPartByPart) {
  EXPECT_TRUE(IsNewerBuild("8154.55.1993", "8127.41.1972"));
  EXPECT_TRUE(IsNewerBuild("8127.41.1981", "8127.41.1972"));
  EXPECT_TRUE(IsNewerBuild("8127.41.10000", "8127.41.9999"));
  EXPECT_TRUE(IsNewerBuild("8127.41.1972.1", "8127.41.1972"));
  EXPECT_TRUE(IsNewerBuild("99999999999999999999999.1",
                           "99999999999999999999998.9"));
  EXPECT_FALSE(IsNewerBuild("8127.41.1972", "8127.41.1972"));
  EXPECT_FALSE(IsNewerBuild("8127.41.01972", "8127.41.1972"));
  EXPECT_FALSE(IsNewerBuild("8127.41.1972.0", "8127.41.1972"));
  EXPECT_FALSE(IsNewerBuild("8127.41.1914", "8127.41.1972"));
  EXPECT_FALSE(IsNewerBuild("8127.18.2000", "8154.55.1993"));
  // Junk on either side is never newer.
  for (const char* junk : {"", "build 1993", "8154..1993", ".1993", "1993.",
                           "8154.55.1993b", " 8154.55.1993", "<b>9999</b>",
                           "-1", "8154.55.1993\n"}) {
    EXPECT_FALSE(IsNewerBuild(junk, "8127.41.1972")) << junk;
    EXPECT_FALSE(IsNewerBuild("8154.55.1993", junk)) << junk;
  }
  EXPECT_FALSE(IsNewerBuild(std::string(500, '9'), "1"));
}

// While build 1972 waits, a feed that published 1981 and 1993 replaces it with 1993, the newest this Mac runs.
TEST(CluUpdateRulesTest, TheNewestFeedItemThisMacRunsReplacesTheWaitingBuild) {
  const std::vector<FeedItem> feed = {
      {"8154.55.1993", "159.0.8154.55 from 2026-12-03 1800 UTC", "12.0"},
      {"8127.41.1981", "158.0.8127.41", "12.0"},
      {"8127.41.1972", "158.0.8127.41", "12.0"},
      {"8127.41.1914", "158.0.8127.41", ""},
  };
  std::optional<FeedItem> newer =
      NewerFeedItem(feed, "8127.41.1972", "15.6.1");
  ASSERT_TRUE(newer);
  EXPECT_EQ("8154.55.1993", newer->build);
  EXPECT_EQ("159.0.8154.55 from 2026-12-03 1800 UTC", newer->short_version);

  // The feed's order does not matter.
  const std::vector<FeedItem> reversed(feed.rbegin(), feed.rend());
  EXPECT_EQ("8154.55.1993",
            NewerFeedItem(reversed, "8127.41.1972", "15.6.1")->build);
  // Nothing newer than what waits, or what waits is the newest.
  EXPECT_FALSE(NewerFeedItem(feed, "8154.55.1993", "15.6.1"));
  EXPECT_FALSE(NewerFeedItem({}, "8127.41.1972", "15.6.1"));
  // What waits is junk (a feed that named no build): nothing to compare, nothing replaces it.
  EXPECT_FALSE(NewerFeedItem(feed, "", "15.6.1"));
  EXPECT_FALSE(NewerFeedItem(feed, "<script>", "15.6.1"));
}

TEST(CluUpdateRulesTest, AFeedItemThisMacCannotRunOrJunkIsSkipped) {
  const std::vector<FeedItem> feed = {
      // Needs a newer macOS.
      {"8154.55.2010", "159.0.8154.55", "27.0"},
      // Another channel, or an informational item: Sparkle would not install it silently.
      {"8154.55.2005", "159.0.8154.55", "", /*other_channel=*/true},
      // Junk.
      {"8154.55.2003<x>", "159.0.8154.55", ""},
      {"", "159.0.8154.55", ""},
      {"8154.55.2002", "159.0.8154.55", "twelve"},
      {"8154.55.1993", "<b>", "12.0"},
  };
  std::optional<FeedItem> newer = NewerFeedItem(feed, "8127.41.1972", "15.6.1");
  ASSERT_TRUE(newer);
  EXPECT_EQ("8154.55.1993", newer->build);
  EXPECT_EQ("8154.55.2010", NewerFeedItem(feed, "8127.41.1972", "27.0")->build);
  // A system version Rio cannot read takes only items with no minimum.
  EXPECT_FALSE(NewerFeedItem(feed, "8127.41.1972", ""));

  // At most kMaxUpdateFeedItems are read.
  std::vector<FeedItem> long_feed(kMaxUpdateFeedItems, FeedItem{"1.0", "", ""});
  long_feed.push_back({"8154.55.1993", "", ""});
  EXPECT_FALSE(NewerFeedItem(long_feed, "8127.41.1972", "15.6.1"));
}

// The waiting build is replaced: the status downloads the newer build, the dropped cycle's error says nothing,
// and the newer build ends ready with its own card (the card closed for the old build does not hide it).
TEST_F(CluUpdateModelTest, ANewerBuildReplacesTheWaitingOne) {
  const FeedItem newer{"8127.18.1360", "158.0.8127.18", ""};
  EXPECT_FALSE(model_.BeginReplace(newer));
  model_.SetAvailable();
  EXPECT_FALSE(model_.BeginReplace(newer));
  model_.BeginCheck(false);
  model_.OnReady(kBuild, kShort);
  EXPECT_EQ(kBuild, model_.build());
  model_.Dismiss();

  EXPECT_TRUE(model_.BeginReplace(newer));
  EXPECT_FALSE(model_.ready());
  EXPECT_EQ(UpdateStatus::kDownloading, model_.Snapshot().status);
  EXPECT_EQ("158.0.8127.18 (build 1360)", model_.Snapshot().version);
  EXPECT_EQ(UpdateCheckOutcome::kBusy, model_.BeginCheck(false));
  // The dropped cycle ends with an error, quietly.
  EXPECT_FALSE(model_.OnError());
  model_.OnCycleFinished();
  EXPECT_EQ(UpdateStatus::kIdle, model_.Snapshot().status);

  model_.BeginCheck(false);
  EXPECT_FALSE(model_.OnFound(kLaterBuild, kShort));
  EXPECT_FALSE(model_.OnReady(kLaterBuild, kShort));
  EXPECT_TRUE(model_.ready());
  EXPECT_EQ(kLaterBuild, model_.build());
  EXPECT_FALSE(model_.Snapshot().dismissed);
}

TEST_F(CluUpdateModelTest, ErrorsToastOnlyForTheUserAndOnlyOnce) {
  model_.SetAvailable();
  model_.BeginCheck(false);
  EXPECT_FALSE(model_.OnError());
  EXPECT_EQ(UpdateStatus::kIdle, model_.Snapshot().status);

  model_.BeginCheck(true);
  EXPECT_EQ("Couldn't check for updates", model_.OnError());
  EXPECT_EQ(UpdateStatus::kError, model_.Snapshot().status);
  // The abort that follows a failed download is the same failure.
  EXPECT_FALSE(model_.OnError());
  EXPECT_EQ(UpdateStatus::kError, model_.Snapshot().status);
  // A new check after an error runs.
  EXPECT_EQ(UpdateCheckOutcome::kChecking, model_.BeginCheck(true));
}

TEST_F(CluUpdateModelTest, AUserCheckWhileOneRunsJoinsIt) {
  model_.SetAvailable();
  EXPECT_EQ(UpdateCheckOutcome::kChecking, model_.BeginCheck(false));
  EXPECT_EQ(UpdateCheckOutcome::kBusy, model_.BeginCheck(true));
  EXPECT_EQ("Rio is up to date", model_.OnNotFound());

  model_.BeginCheck(false);
  model_.OnFound(kBuild, kShort);
  EXPECT_EQ(UpdateCheckOutcome::kBusy, model_.BeginCheck(true));
  EXPECT_EQ("Rio 158.0.8127.18 (build 1350) is ready",
            model_.OnReady(kBuild, kShort));
}

TEST_F(CluUpdateModelTest, ACycleThatEndsWithoutAResultGoesIdle) {
  model_.SetAvailable();
  model_.BeginCheck(true);
  model_.OnFound(kBuild, kShort);
  // Sparkle dismissed the update (an update that needs the user, closed).
  model_.OnCycleFinished();
  EXPECT_EQ(UpdateStatus::kIdle, model_.Snapshot().status);
  EXPECT_TRUE(model_.Snapshot().checked_at);
  // The next background result does not toast for the old user check.
  model_.BeginCheck(false);
  EXPECT_FALSE(model_.OnNotFound());
}

TEST_F(CluUpdateModelTest, OutcomeToasts) {
  EXPECT_FALSE(ToastForCheckOutcome(UpdateCheckOutcome::kChecking));
  EXPECT_EQ("Rio is already checking for updates",
            ToastForCheckOutcome(UpdateCheckOutcome::kBusy));
  EXPECT_EQ("Relaunch Rio to install the update",
            ToastForCheckOutcome(UpdateCheckOutcome::kReady));
  EXPECT_EQ("Updates are off in this copy of Rio",
            ToastForCheckOutcome(UpdateCheckOutcome::kUnavailable));
}

}  // namespace
}  // namespace clu
