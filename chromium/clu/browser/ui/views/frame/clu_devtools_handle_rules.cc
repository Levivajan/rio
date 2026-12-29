// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_devtools_handle_rules.h"

namespace clu {

namespace {
// What the page gives up: the rest of the handle lies over the frontend's divider.
constexpr int kGive = kDevToolsHandleThickness - kDevToolsHandleOverlap;
}  // namespace

std::optional<DevToolsSplit> SplitForDevTools(const gfx::Rect& container,
                                              const gfx::Rect& room) {
  const bool full_height =
      room.y() == container.y() && room.bottom() == container.bottom();
  const bool full_width =
      room.x() == container.x() && room.right() == container.right();
  DevToolsSplit split;
  split.page = room;
  if (full_height && !full_width) {
    if (room.width() <= 2 * kDevToolsHandleThickness) {
      return std::nullopt;
    }
    split.page.set_width(room.width() - kGive);
    if (room.x() == container.x()) {
      split.side = DevToolsSide::kRight;
      split.handle = gfx::Rect(room.right() - kGive, room.y(),
                               kDevToolsHandleThickness, room.height());
      return split;
    }
    if (room.right() == container.right()) {
      split.side = DevToolsSide::kLeft;
      split.page.set_x(room.x() + kGive);
      split.handle = gfx::Rect(room.x() - kDevToolsHandleOverlap, room.y(),
                               kDevToolsHandleThickness, room.height());
      return split;
    }
    return std::nullopt;
  }
  if (full_width && !full_height && room.y() == container.y()) {
    if (room.height() <= 2 * kDevToolsHandleThickness) {
      return std::nullopt;
    }
    split.side = DevToolsSide::kBottom;
    split.page.set_height(room.height() - kGive);
    split.handle = gfx::Rect(room.x(), room.bottom() - kGive, room.width(),
                             kDevToolsHandleThickness);
    return split;
  }
  return std::nullopt;
}

gfx::Point DevToolsDividerPoint(DevToolsSide side,
                                const gfx::Rect& handle,
                                const gfx::Point& pointer) {
  switch (side) {
    case DevToolsSide::kRight:
      return gfx::Point(handle.right() - kDevToolsHandleOverlap, pointer.y());
    case DevToolsSide::kLeft:
      return gfx::Point(handle.x() + kDevToolsHandleOverlap - 1, pointer.y());
    case DevToolsSide::kBottom:
      return gfx::Point(pointer.x(), handle.bottom() - kDevToolsHandleOverlap);
  }
}

gfx::Rect DevToolsHandleDot(const gfx::Rect& handle) {
  gfx::Rect dot = handle;
  dot.ClampToCenteredSize(gfx::Size(kDevToolsHandleDot, kDevToolsHandleDot));
  return dot;
}

}  // namespace clu
