// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_page_top_drag_rules.h"

#include "clu/browser/ui/views/frame/clu_look_tokens.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

PagePress At(double from_card_top) {
  return {.from_window_top = look::kCardInset + from_card_top,
          .from_page_right = 400};
}

TEST(CluPageTopDragRulesTest, TheTopOfThePageMovesTheWindow) {
  EXPECT_TRUE(PageTopDragHolds(At(0)));
  EXPECT_TRUE(PageTopDragHolds(At(59)));
  EXPECT_FALSE(PageTopDragHolds(At(60)));
}

TEST(CluPageTopDragRulesTest, ThePageKeepsWhatItUses) {
  PagePress press = At(20);
  press.arrow = false;  // text or a link
  EXPECT_FALSE(PageTopDragHolds(press));
  press = At(20);
  press.clicks = 2;
  EXPECT_FALSE(PageTopDragHolds(press));
  press = At(20);
  press.modifiers = true;
  EXPECT_FALSE(PageTopDragHolds(press));
  press = At(20);
  press.from_page_right = 10;  // the scrollbar
  EXPECT_FALSE(PageTopDragHolds(press));
}

TEST(CluPageTopDragRulesTest, AClickIsNoDrag) {
  EXPECT_FALSE(PageTopDragStarts(0, 0));
  EXPECT_FALSE(PageTopDragStarts(2, 2));
  EXPECT_TRUE(PageTopDragStarts(-4, 0));
  EXPECT_TRUE(PageTopDragStarts(0, 3.5));
}

}  // namespace
}  // namespace clu
