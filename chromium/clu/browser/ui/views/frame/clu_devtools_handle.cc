// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_devtools_handle.h"

#include <memory>
#include <optional>

#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"

namespace clu {
namespace {

// The pane toolbar's bar and divider (clu_pane_bar.cc), so the strip reads as the page card's own edge.
struct Palette {
  SkColor fill;
  SkColor edge;
  SkColor dot;
};
constexpr Palette kLight{SkColorSetRGB(0xfa, 0xfa, 0xfa),
                         SkColorSetRGB(0xe2, 0xe2, 0xe4),
                         SkColorSetRGB(0xc4, 0xc4, 0xc8)};
constexpr Palette kDark{SkColorSetRGB(0x23, 0x23, 0x25),
                        SkColorSetRGB(0x33, 0x33, 0x36),
                        SkColorSetRGB(0x5c, 0x5c, 0x60)};

}  // namespace

CluDevToolsHandle::CluDevToolsHandle(views::WebView* devtools)
    : devtools_(devtools) {
  // The frontend and the page draw in layers of their own; the strip lies over both.
  SetPaintToLayer();
}

CluDevToolsHandle::~CluDevToolsHandle() = default;

void CluDevToolsHandle::SetSide(DevToolsSide side) {
  if (side_ == side) {
    return;
  }
  side_ = side;
  SchedulePaint();
}

bool CluDevToolsHandle::Dark() const {
  const ui::ColorProvider* provider = GetColorProvider();
  return provider &&
         color_utils::IsDark(provider->GetColor(ui::kColorPrimaryBackground));
}

void CluDevToolsHandle::OnPaint(gfx::Canvas* canvas) {
  const Palette& p = Dark() ? kDark : kLight;
  const gfx::Rect bounds = GetLocalBounds();
  canvas->DrawColor(p.fill);
  if (side_ == DevToolsSide::kBottom) {
    canvas->FillRect(gfx::Rect(0, 0, width(), 1), p.edge);
    canvas->FillRect(gfx::Rect(0, height() - 1, width(), 1), p.edge);
  } else {
    canvas->FillRect(gfx::Rect(0, 0, 1, height()), p.edge);
    canvas->FillRect(gfx::Rect(width() - 1, 0, 1, height()), p.edge);
  }
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(p.dot);
  canvas->DrawCircle(gfx::RectF(DevToolsHandleDot(bounds)).CenterPoint(),
                     kDevToolsHandleDot / 2.f, flags);
}

void CluDevToolsHandle::OnThemeChanged() {
  views::View::OnThemeChanged();
  SchedulePaint();
}

ui::Cursor CluDevToolsHandle::GetCursor(const ui::MouseEvent& event) {
  return side_ == DevToolsSide::kBottom
             ? ui::mojom::CursorType::kNorthSouthResize
             : ui::mojom::CursorType::kEastWestResize;
}

bool CluDevToolsHandle::OnMousePressed(const ui::MouseEvent& event) {
  if (!event.IsOnlyLeftMouseButton()) {
    return false;
  }
  gfx::Point screen = event.location();
  ConvertPointToScreen(this, &screen);
  shift_ = DevToolsDividerPoint(side_, GetBoundsInScreen(), screen) - screen;
  dragging_ = true;
  Forward(blink::WebInputEvent::Type::kMouseDown, screen);
  return true;
}

bool CluDevToolsHandle::OnMouseDragged(const ui::MouseEvent& event) {
  if (!dragging_) {
    return false;
  }
  // The strip moves under the pointer as the page's room changes, so the pointer is read on the screen.
  gfx::Point screen = event.location();
  ConvertPointToScreen(this, &screen);
  Forward(blink::WebInputEvent::Type::kMouseMove, screen);
  return true;
}

void CluDevToolsHandle::OnMouseReleased(const ui::MouseEvent& event) {
  if (!dragging_) {
    return;
  }
  gfx::Point screen = event.location();
  ConvertPointToScreen(this, &screen);
  dragging_ = false;
  Forward(blink::WebInputEvent::Type::kMouseUp, screen);
}

void CluDevToolsHandle::OnMouseCaptureLost() {
  if (!dragging_) {
    return;
  }
  // The frontend would go on following the pointer.
  dragging_ = false;
  Forward(blink::WebInputEvent::Type::kMouseUp, last_);
}

void CluDevToolsHandle::Forward(blink::WebInputEvent::Type type,
                                const gfx::Point& screen) {
  last_ = screen;
  views::WebView* devtools =
      views::AsViewClass<views::WebView>(devtools_.view());
  content::WebContents* frontend =
      devtools ? devtools->web_contents() : nullptr;
  content::RenderWidgetHostView* view =
      frontend ? frontend->GetRenderWidgetHostView() : nullptr;
  if (!view) {
    return;
  }
  const gfx::Point at = screen + shift_;
  const gfx::Vector2d origin = view->GetViewBounds().OffsetFromOrigin();
  // A move carries the held button, as the frontend ends a drag whose move has none.
  blink::WebMouseEvent event(
      type, gfx::PointF(at - origin), gfx::PointF(at),
      blink::WebPointerProperties::Button::kLeft, /*click_count_param=*/1,
      type == blink::WebInputEvent::Type::kMouseUp
          ? blink::WebInputEvent::kNoModifiers
          : blink::WebInputEvent::kLeftButtonDown,
      base::TimeTicks::Now());
  view->GetRenderWidgetHost()->ForwardMouseEvent(event);
}

BEGIN_METADATA(CluDevToolsHandle)
END_METADATA

std::unique_ptr<views::View> CreateDevToolsHandle(
    BrowserWindowInterface* browser,
    views::View* devtools_web_view) {
  views::WebView* devtools =
      views::AsViewClass<views::WebView>(devtools_web_view);
  if (!browser || !devtools ||
      browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return nullptr;
  }
  auto handle = std::make_unique<CluDevToolsHandle>(devtools);
  handle->SetVisible(false);
  return handle;
}

views::View* PlaceDevToolsHandle(const views::View* container,
                                 const gfx::Rect& container_bounds,
                                 gfx::Rect& page,
                                 gfx::Rect& handle) {
  for (views::View* child : container->children()) {
    CluDevToolsHandle* strip = views::AsViewClass<CluDevToolsHandle>(child);
    if (!strip) {
      continue;
    }
    handle = gfx::Rect();
    if (const std::optional<DevToolsSplit> split =
            SplitForDevTools(container_bounds, page)) {
      strip->SetSide(split->side);
      page = split->page;
      handle = split->handle;
    }
    return strip;
  }
  return nullptr;
}

}  // namespace clu
