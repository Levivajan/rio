// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_page_top_drag_rules.h"

#include <cmath>

#include "clu/browser/ui/views/frame/clu_look_tokens.h"

namespace clu {

bool PageTopDragHolds(const PagePress& press) {
  const double from_card_top = press.from_window_top - look::kCardInset;
  return press.clicks == 1 && !press.modifiers && press.arrow &&
         from_card_top >= 0 && from_card_top < kPageTopDragReach &&
         press.from_page_right > kPageTopDragScrollbar;
}

bool PageTopDragStarts(double dx, double dy) {
  return std::hypot(dx, dy) > kPageTopDragSlop;
}

}  // namespace clu
