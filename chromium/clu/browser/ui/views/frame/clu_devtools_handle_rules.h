// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_VIEWS_FRAME_CLU_DEVTOOLS_HANDLE_RULES_H_
#define CLU_BROWSER_UI_VIEWS_FRAME_CLU_DEVTOOLS_HANDLE_RULES_H_

#include <optional>

#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

namespace clu {

// The grab handle between a page and its docked DevTools. The frontend's
// own divider is 1 pt, and only the 3 pt of it that the page does not cover take a press.
inline constexpr int kDevToolsHandleThickness = 10;
// How far the handle reaches over the frontend: its divider, which then never shows beside the handle.
inline constexpr int kDevToolsHandleOverlap = 1;
inline constexpr int kDevToolsHandleDot = 6;

// Where DevTools sit beside the page.
enum class DevToolsSide { kRight, kLeft, kBottom };

struct DevToolsSplit {
  DevToolsSide side = DevToolsSide::kRight;
  // The page, smaller by the handle's share of its room.
  gfx::Rect page;
  gfx::Rect handle;
};

// The page and the handle in `room`, the place the frontend left the page inside `container`. Null when nothing is
// docked, when the page sits free of the container's edges (the device toolbar's phone frame, where the divider is
// somewhere else) and when the room is too small to give any up.
std::optional<DevToolsSplit> SplitForDevTools(const gfx::Rect& container,
                                              const gfx::Rect& room);

// The point of the frontend's divider beside `pointer`, which is on `handle`: a press there takes hold of the divider.
// All in one coordinate space.
gfx::Point DevToolsDividerPoint(DevToolsSide side,
                                const gfx::Rect& handle,
                                const gfx::Point& pointer);

// The handle's dot, centered.
gfx::Rect DevToolsHandleDot(const gfx::Rect& handle);

}  // namespace clu

#endif  // CLU_BROWSER_UI_VIEWS_FRAME_CLU_DEVTOOLS_HANDLE_RULES_H_
