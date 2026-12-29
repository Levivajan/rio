// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_FRAMED_PICTURE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_FRAMED_PICTURE_H_

#include <optional>
#include <utility>

#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace clu {

// File ▸ Capture with Background: the visible page with round corners and a pale ring, on a gradient of its site's
// color. Everything scales with the picture, so a small window's capture looks like a large one's.
struct PictureFrame {
  gfx::Size canvas;
  gfx::Rect page;
  int ring = 0;
  int radius = 0;
};
PictureFrame PictureFrameFor(const gfx::Size& page);

// What the page sits on, as the dialog (capture.*) has it and capture.frame keeps it (src/shared/captureFrame.ts).
struct PictureLook {
  enum class Background { kSite, kColor, kWallpaper };
  Background background = Background::kSite;
  // The picked color's hue in degrees, for kColor.
  int hue = 225;
};

// The gradient's two ends for a site's `color`. A color with no hue to speak of (white, gray, black) gives Rio's own.
std::pair<SkColor, SkColor> PictureGradient(std::optional<SkColor> color);

// The gradient of a hue picked on the dialog's slider.
std::pair<SkColor, SkColor> PictureGradientForHue(int hue);

struct PictureParts {
  PictureParts();
  PictureParts(PictureParts&&);
  PictureParts& operator=(PictureParts&&);
  ~PictureParts();

  SkBitmap page;
  // The page's theme color; without one the picture's own main color stands in.
  std::optional<SkColor> site;
  // The desktop picture, for kWallpaper; without one the site's color stands in.
  SkBitmap wallpaper;
  // The line under the page ("Captured with Rio"), drawn for this page's width; empty for none.
  SkBitmap mark;
};

// The page framed. An empty bitmap for an empty page or when there is no memory for it. Slow on a large page: not for
// the UI thread.
SkBitmap FramePicture(const PictureParts& parts, const PictureLook& look);

// The type size of the line under a page this wide, in pixels.
int PictureMarkSize(int page_width);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_FRAMED_PICTURE_H_
