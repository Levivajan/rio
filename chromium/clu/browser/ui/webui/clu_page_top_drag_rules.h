// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_PAGE_TOP_DRAG_RULES_H_
#define CLU_BROWSER_UI_WEBUI_CLU_PAGE_TOP_DRAG_RULES_H_

namespace clu {

// How far below the page card's top a drag still moves the window, a toolbar or pane bar over the page included.
inline constexpr double kPageTopDragReach = 60;
// The page's right edge, where its scrollbar is.
inline constexpr double kPageTopDragScrollbar = 14;
// How far a press moves before it is a drag.
inline constexpr double kPageTopDragSlop = 3;

// A press on a page, in points.
struct PagePress {
  double from_window_top = 0;
  double from_page_right = 0;
  int clicks = 1;
  // Shift, Control, Option or Command is down.
  bool modifiers = false;
  // The page shows the ordinary arrow there: no text to select, no link, nothing with a cursor of its own.
  bool arrow = true;
};

// Whether a drag that starts with `press` moves the window.
bool PageTopDragHolds(const PagePress& press);
// Whether a pointer `dx`, `dy` from its press has left it.
bool PageTopDragStarts(double dx, double dy);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_PAGE_TOP_DRAG_RULES_H_
