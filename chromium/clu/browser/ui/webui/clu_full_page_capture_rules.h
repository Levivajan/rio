// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_FULL_PAGE_CAPTURE_RULES_H_
#define CLU_BROWSER_UI_WEBUI_CLU_FULL_PAGE_CAPTURE_RULES_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/values.h"
#include "ui/gfx/geometry/size.h"

namespace clu {

// The tallest and widest picture the GPU draws in one piece, in pixels.
inline constexpr int kMaxCapturePixels = 16384;

// The part of a page to capture, in display points from its top left, and the picture's pixels per display pixel.
struct FullPageClip {
  gfx::Size size;
  double scale = 1;
};

// The clip for a Page.getLayoutMetrics `result` on a display of `scale`. A page too long at the display's scale is drawn
// at one pixel per point, and one too long for that is cut at its end. It reads the size in device pixels, which has the page's zoom in it: the capture's clip is in display
// points, so the CSS size would cut a zoomed page off. Null when the page has no size.
std::optional<FullPageClip> FullPageCaptureClip(const base::DictValue& result,
                                                float scale);

// The two messages of a capture, as DevTools protocol JSON.
std::string LayoutMetricsMessage(int id);
std::string CaptureMessage(int id, const FullPageClip& clip);

// The `result` of the answer to message `id`, or null when `message` is something else or an error. `ours` says
// whether it answers `id` at all.
std::optional<base::DictValue> CaptureAnswer(std::string_view message,
                                             int id,
                                             bool* ours);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_FULL_PAGE_CAPTURE_RULES_H_
