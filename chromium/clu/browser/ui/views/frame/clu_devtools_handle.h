// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_VIEWS_FRAME_CLU_DEVTOOLS_HANDLE_H_
#define CLU_BROWSER_UI_VIEWS_FRAME_CLU_DEVTOOLS_HANDLE_H_

#include "clu/browser/ui/views/frame/clu_devtools_handle_rules.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"

namespace views {
class WebView;
}  // namespace views

namespace clu {

// The strip with a dot between a page and its docked DevTools. ContentsContainerView lays it out (clu_shell_hooks.h);
// a drag on it goes to the DevTools frontend as a drag of the frontend's own divider, so the frontend keeps DevTools
// within its limits, remembers the size and answers with the page's new room.
class CluDevToolsHandle : public views::View {
  METADATA_HEADER(CluDevToolsHandle, views::View)

 public:
  explicit CluDevToolsHandle(views::WebView* devtools);
  CluDevToolsHandle(const CluDevToolsHandle&) = delete;
  CluDevToolsHandle& operator=(const CluDevToolsHandle&) = delete;
  ~CluDevToolsHandle() override;

  DevToolsSide side() const { return side_; }
  void SetSide(DevToolsSide side);

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override;
  void OnThemeChanged() override;
  ui::Cursor GetCursor(const ui::MouseEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  bool OnMouseDragged(const ui::MouseEvent& event) override;
  void OnMouseReleased(const ui::MouseEvent& event) override;
  void OnMouseCaptureLost() override;

 private:
  bool Dark() const;
  // Sends the frontend a mouse event for a pointer at `screen`, moved by `shift_` onto its divider.
  void Forward(blink::WebInputEvent::Type type, const gfx::Point& screen);

  // A sibling that the container deletes first.
  views::ViewTracker devtools_;
  DevToolsSide side_ = DevToolsSide::kRight;
  bool dragging_ = false;
  // From where the handle was pressed to the frontend's divider.
  gfx::Vector2d shift_;
  gfx::Point last_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_VIEWS_FRAME_CLU_DEVTOOLS_HANDLE_H_
