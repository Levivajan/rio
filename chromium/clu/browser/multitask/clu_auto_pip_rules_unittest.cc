// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_auto_pip_rules.h"

#include <initializer_list>
#include <optional>

#include "base/time/time.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr AutoPipWindowFacts kOnScreen{.on_active_space = true,
                                       .full_screen = false};
constexpr AutoPipWindowFacts kOtherSpace{.on_active_space = false,
                                         .full_screen = false};
constexpr AutoPipWindowFacts kFullScreenLeft{.on_active_space = false,
                                             .full_screen = true};
// macOS may report the occlusion before the window leaves the active Space.
constexpr AutoPipWindowFacts kFullScreenStillActive{.on_active_space = true,
                                                    .full_screen = true};

// A 1440 by 900 laptop display under its 25 point menu bar.
const gfx::Rect kLaptop(0, 25, 1440, 875);
// The page frame of Chromium's document pop-out: a title bar only.
constexpr gfx::Size kFrame(0, 36);

// Mirroring the screen to a TV while a video plays must not pop it out. macOS covers the window for a moment as the
// displays change, so a covered or hidden window waits until they settle.
TEST(CluAutoPipRulesTest, ACoveredWindowRightAfterADisplayChangeWaits) {
  for (const base::TimeDelta since :
       {base::TimeDelta(), base::Milliseconds(500), base::Seconds(2),
        kDisplayChangeSettle - base::Milliseconds(1)}) {
    for (AutoPipOcclusion last :
         {AutoPipOcclusion::kVisible, AutoPipOcclusion::kOccluded,
          AutoPipOcclusion::kHidden}) {
      EXPECT_TRUE(
          HeldForDisplayChange(AutoPipOcclusion::kOccluded, last, since));
      EXPECT_TRUE(HeldForDisplayChange(AutoPipOcclusion::kHidden, last, since));
    }
  }
}

// A pop-out the user opened by covering Rio stays open through a display
// change: macOS may report the covered window shown for a moment.
TEST(CluAutoPipRulesTest, AShownWindowThatWasCoveredWaitsForTheDisplays) {
  EXPECT_TRUE(HeldForDisplayChange(AutoPipOcclusion::kVisible,
                                   AutoPipOcclusion::kOccluded,
                                   base::TimeDelta()));
  // A window that was shown or hidden shows at once.
  EXPECT_FALSE(HeldForDisplayChange(AutoPipOcclusion::kVisible,
                                    AutoPipOcclusion::kVisible,
                                    base::TimeDelta()));
  EXPECT_FALSE(HeldForDisplayChange(AutoPipOcclusion::kVisible,
                                    AutoPipOcclusion::kHidden,
                                    base::TimeDelta()));
}

// Once the displays have settled, or with no display change since launch,
// every report passes on as before.
TEST(CluAutoPipRulesTest, OtherOcclusionsAreNotADisplayChange) {
  for (AutoPipOcclusion reported :
       {AutoPipOcclusion::kVisible, AutoPipOcclusion::kOccluded,
        AutoPipOcclusion::kHidden}) {
    EXPECT_FALSE(HeldForDisplayChange(reported, AutoPipOcclusion::kOccluded,
                                      kDisplayChangeSettle));
    EXPECT_FALSE(HeldForDisplayChange(reported, AutoPipOcclusion::kVisible,
                                      base::Minutes(5)));
    EXPECT_FALSE(HeldForDisplayChange(reported, AutoPipOcclusion::kOccluded,
                                      std::nullopt));
  }
}

TEST(CluAutoPipRulesTest, AnotherAppCoveringTheWindowIsNotASpaceChange) {
  EXPECT_FALSE(OcclusionLeavesTheSpace(AutoPipOcclusion::kOccluded, kOnScreen));
}

// Rio full screen with a Meet call, the user swipes to Slack's full
// screen. The pop-out opens, and Rio moves it to the user's Space.
TEST(CluAutoPipRulesTest, LeavingAFullScreenWindowsSpaceIsASpaceChange) {
  EXPECT_TRUE(
      OcclusionLeavesTheSpace(AutoPipOcclusion::kOccluded, kFullScreenLeft));
  EXPECT_TRUE(OcclusionLeavesTheSpace(AutoPipOcclusion::kOccluded,
                                      kFullScreenStillActive));
}

TEST(CluAutoPipRulesTest, SwitchingDesktopsIsASpaceChange) {
  EXPECT_TRUE(OcclusionLeavesTheSpace(AutoPipOcclusion::kOccluded, kOtherSpace));
}

TEST(CluAutoPipRulesTest, VisibleAndHiddenAreNoSpaceChange) {
  for (const AutoPipWindowFacts& facts :
       {kOnScreen, kOtherSpace, kFullScreenLeft, kFullScreenStillActive}) {
    EXPECT_FALSE(OcclusionLeavesTheSpace(AutoPipOcclusion::kVisible, facts));
    EXPECT_FALSE(OcclusionLeavesTheSpace(AutoPipOcclusion::kHidden, facts));
  }
}

// Meet's request, plus the title bar, in the bottom-right corner of the
// display the user is on.
TEST(CluAutoPipRulesTest, ThePopOutTakesThePagesSizeInTheCorner) {
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(
      {.work_area = kLaptop,
       .requested_inner = gfx::Size(360, 240),
       .frame_margin = kFrame});
  EXPECT_EQ(bounds.size(), gfx::Size(360, 276));
  EXPECT_TRUE(kLaptop.Contains(bounds));
  // Chromium's margin: 2% of the average of the free width and height.
  const int buffer =
      static_cast<int>(((1440 - 360) + (875 - 276)) / 2 * 0.02);
  EXPECT_EQ(bounds.right(), kLaptop.right() - buffer);
  EXPECT_EQ(bounds.bottom(), kLaptop.bottom() - buffer);
}

// The user's display is a second monitor left of and above the laptop.
TEST(CluAutoPipRulesTest, ThePopOutLandsOnTheUsersDisplayWhereverItIs) {
  const gfx::Rect left(-2560, -400, 2560, 1415);
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(
      {.work_area = left,
       .requested_inner = gfx::Size(360, 240),
       .frame_margin = kFrame});
  EXPECT_EQ(bounds.size(), gfx::Size(360, 276));
  EXPECT_TRUE(left.Contains(bounds));
  EXPECT_FALSE(kLaptop.Intersects(bounds));
}

// Never the size of the full-screen window left behind.
TEST(CluAutoPipRulesTest, AHugeRequestStopsAt80PercentOfTheUsersDisplay) {
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(
      {.work_area = kLaptop,
       .requested_inner = gfx::Size(5000, 4000),
       .frame_margin = kFrame});
  EXPECT_EQ(bounds.size(), gfx::Size(1152, 700));
  EXPECT_TRUE(kLaptop.Contains(bounds));
}

TEST(CluAutoPipRulesTest, NoRequestTakesAFifthOfTheDisplay) {
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(
      {.work_area = kLaptop, .frame_margin = kFrame});
  EXPECT_EQ(bounds.size(), gfx::Size(288, 175));
  EXPECT_TRUE(kLaptop.Contains(bounds));
}

TEST(CluAutoPipRulesTest, ATinyRequestGrowsToChromiumsMinimum) {
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(
      {.work_area = kLaptop,
       .requested_inner = gfx::Size(10, 10),
       .frame_margin = kFrame});
  EXPECT_EQ(bounds.size(), gfx::Size(240, 88));
}

TEST(CluAutoPipRulesTest, JunkInputGivesNoBoundsOrIsClamped) {
  EXPECT_TRUE(AutoPipBoundsOnUserDisplay({}).IsEmpty());
  EXPECT_TRUE(AutoPipBoundsOnUserDisplay(
                  {.work_area = gfx::Rect(0, 0, 0, 900),
                   .requested_inner = gfx::Size(360, 240)})
                  .IsEmpty());
  // A negative frame counts as none.
  const gfx::Rect bounds = AutoPipBoundsOnUserDisplay(
      {.work_area = kLaptop,
       .requested_inner = gfx::Size(360, 240),
       .frame_margin = gfx::Size(-50, -900)});
  EXPECT_EQ(bounds.size(), gfx::Size(360, 240));
  // A display smaller than the minimum keeps the pop-out inside it.
  const gfx::Rect tiny(0, 0, 200, 60);
  EXPECT_TRUE(tiny.Contains(AutoPipBoundsOnUserDisplay(
      {.work_area = tiny,
       .requested_inner = gfx::Size(360, 240),
       .frame_margin = kFrame})));
}

}  // namespace
}  // namespace clu
