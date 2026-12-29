// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_devtools_handle_rules.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr gfx::Rect kContainer(0, 0, 1000, 600);

TEST(CluDevToolsHandleRulesTest, DockedRightThePageEndsAtTheHandle) {
  const auto split = SplitForDevTools(kContainer, gfx::Rect(0, 0, 600, 600));
  ASSERT_TRUE(split);
  EXPECT_EQ(split->side, DevToolsSide::kRight);
  EXPECT_EQ(split->page, gfx::Rect(0, 0, 591, 600));
  // The last point covers the frontend's divider at x = 600.
  EXPECT_EQ(split->handle, gfx::Rect(591, 0, 10, 600));
}

TEST(CluDevToolsHandleRulesTest, DockedLeftThePageStartsAtTheHandle) {
  const auto split = SplitForDevTools(kContainer, gfx::Rect(400, 0, 600, 600));
  ASSERT_TRUE(split);
  EXPECT_EQ(split->side, DevToolsSide::kLeft);
  EXPECT_EQ(split->page, gfx::Rect(409, 0, 591, 600));
  EXPECT_EQ(split->handle, gfx::Rect(399, 0, 10, 600));
}

TEST(CluDevToolsHandleRulesTest, DockedAtTheBottomThePageStopsAtTheHandle) {
  const auto split = SplitForDevTools(kContainer, gfx::Rect(0, 0, 1000, 350));
  ASSERT_TRUE(split);
  EXPECT_EQ(split->side, DevToolsSide::kBottom);
  EXPECT_EQ(split->page, gfx::Rect(0, 0, 1000, 341));
  EXPECT_EQ(split->handle, gfx::Rect(0, 341, 1000, 10));
}

TEST(CluDevToolsHandleRulesTest, NoHandleWithoutADividerBesideThePage) {
  // Nothing docked.
  EXPECT_FALSE(SplitForDevTools(kContainer, kContainer));
  // The page is hidden, or has no room to give.
  EXPECT_FALSE(SplitForDevTools(kContainer, gfx::Rect()));
  EXPECT_FALSE(SplitForDevTools(kContainer, gfx::Rect(0, 0, 20, 600)));
  EXPECT_FALSE(SplitForDevTools(kContainer, gfx::Rect(0, 0, 1000, 20)));
  // The device toolbar's phone frame.
  EXPECT_FALSE(SplitForDevTools(kContainer, gfx::Rect(100, 40, 375, 500)));
  // The device toolbar over a page as wide as its room.
  EXPECT_FALSE(SplitForDevTools(kContainer, gfx::Rect(0, 26, 600, 574)));
}

TEST(CluDevToolsHandleRulesTest, APressAnywhereOnTheHandleTakesTheDivider) {
  // The frontend's resizer is 6 pt centered on its divider.
  const gfx::Rect right(591, 0, 10, 600);
  EXPECT_EQ(DevToolsDividerPoint(DevToolsSide::kRight, right, {592, 40}),
            gfx::Point(600, 40));
  EXPECT_EQ(DevToolsDividerPoint(DevToolsSide::kRight, right, {600, 40}),
            gfx::Point(600, 40));
  const gfx::Rect left(399, 0, 10, 600);
  EXPECT_EQ(DevToolsDividerPoint(DevToolsSide::kLeft, left, {405, 7}),
            gfx::Point(399, 7));
  const gfx::Rect bottom(0, 341, 1000, 10);
  EXPECT_EQ(DevToolsDividerPoint(DevToolsSide::kBottom, bottom, {500, 342}),
            gfx::Point(500, 350));
}

TEST(CluDevToolsHandleRulesTest, TheDotIsCentered) {
  EXPECT_EQ(DevToolsHandleDot(gfx::Rect(0, 0, 10, 600)),
            gfx::Rect(2, 297, 6, 6));
}

}  // namespace
}  // namespace clu
