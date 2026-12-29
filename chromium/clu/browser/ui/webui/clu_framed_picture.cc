// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_framed_picture.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/effects/SkGradient.h"
#include "ui/gfx/color_analysis.h"

namespace clu {
namespace {

constexpr SkColor kRioColor = SkColorSetRGB(0x58, 0x74, 0xE6);
constexpr float kLeastSaturation = 0.12f;
// How far the start of the gradient turns the hue back.
constexpr float kHueTurn = 30;

int Part(int width, double share) {
  return std::max(1, static_cast<int>(std::lround(width * share)));
}

}  // namespace

PictureFrame PictureFrameFor(const gfx::Size& page) {
  const int margin = Part(page.width(), 0.09);
  return {.canvas = gfx::Size(page.width() + 2 * margin,
                              page.height() + 2 * margin),
          .page = gfx::Rect(gfx::Point(margin, margin), page),
          .ring = Part(page.width(), 0.004),
          .radius = Part(page.width(), 0.008)};
}

std::pair<SkColor, SkColor> PictureGradient(std::optional<SkColor> color) {
  std::array<SkScalar, 3> hsv;
  SkColorToHSV(color.value_or(kRioColor), hsv.data());
  if (hsv[1] < kLeastSaturation || hsv[2] < 0.1f) {
    SkColorToHSV(kRioColor, hsv.data());
  }
  // A dark color as a background would hide the ring.
  hsv[2] = std::max(hsv[2], 0.85f);
  std::array<SkScalar, 3> start = hsv;
  start[0] = std::fmod(start[0] - kHueTurn + 360, 360.0f);
  return {SkHSVToColor(start.data()), SkHSVToColor(hsv.data())};
}

std::pair<SkColor, SkColor> PictureGradientForHue(int hue) {
  const std::array<SkScalar, 3> hsv = {static_cast<float>(hue % 360), 0.7f,
                                       0.95f};
  return PictureGradient(SkHSVToColor(hsv.data()));
}

PictureParts::PictureParts() = default;
PictureParts::PictureParts(PictureParts&&) = default;
PictureParts& PictureParts::operator=(PictureParts&&) = default;
PictureParts::~PictureParts() = default;

int PictureMarkSize(int page_width) {
  return Part(page_width, 0.014);
}

SkBitmap FramePicture(const PictureParts& parts, const PictureLook& look) {
  const SkBitmap& page = parts.page;
  SkBitmap framed;
  if (page.drawsNothing()) {
    return framed;
  }
  const PictureFrame frame =
      PictureFrameFor(gfx::Size(page.width(), page.height()));
  if (!framed.tryAllocN32Pixels(frame.canvas.width(), frame.canvas.height(),
                                /*isOpaque=*/true)) {
    return SkBitmap();
  }
  const bool wallpaper =
      look.background == PictureLook::Background::kWallpaper &&
      !parts.wallpaper.drawsNothing();
  SkCanvas canvas(framed);
  std::pair<SkColor, SkColor> ends;
  if (look.background == PictureLook::Background::kColor) {
    ends = PictureGradientForHue(look.hue);
  } else if (!wallpaper) {
    ends = PictureGradient(
        parts.site ? *parts.site
                   : color_utils::CalculateKMeanColorOfBitmap(page));
  }
  const auto [start, end] = ends;

  const std::array<SkPoint, 2> across = {
      SkPoint::Make(0, 0),
      SkPoint::Make(frame.canvas.width(), frame.canvas.height())};
  const std::array<SkColor4f, 2> colors = {SkColor4f::FromColor(start),
                                           SkColor4f::FromColor(end)};
  SkPaint background;
  background.setShader(SkShaders::LinearGradient(
      across.data(),
      SkGradient(SkGradient::Colors(colors, SkTileMode::kClamp), {})));
  if (wallpaper) {
    // The desktop picture covers the canvas from its middle, as it covers the screen.
    const float scale = std::max(
        static_cast<float>(frame.canvas.width()) / parts.wallpaper.width(),
        static_cast<float>(frame.canvas.height()) / parts.wallpaper.height());
    const float width = parts.wallpaper.width() * scale;
    const float height = parts.wallpaper.height() * scale;
    canvas.drawImageRect(
        SkImages::RasterFromBitmap(parts.wallpaper),
        SkRect::MakeXYWH((frame.canvas.width() - width) / 2,
                         (frame.canvas.height() - height) / 2, width, height),
        SkSamplingOptions(SkCubicResampler::Mitchell()));
  } else {
    canvas.drawPaint(background);
  }
  if (!parts.mark.drawsNothing()) {
    canvas.drawImage(
        SkImages::RasterFromBitmap(parts.mark),
        (frame.canvas.width() - parts.mark.width()) / 2,
        (frame.page.bottom() + frame.canvas.height() - parts.mark.height()) /
            2);
  }

  const SkRect inner = SkRect::MakeXYWH(frame.page.x(), frame.page.y(),
                                        frame.page.width(), frame.page.height());
  SkPaint ring;
  ring.setAntiAlias(true);
  ring.setColor(SkColorSetA(SK_ColorWHITE, 0x80));
  canvas.drawRRect(
      SkRRect::MakeRectXY(inner.makeOutset(frame.ring, frame.ring),
                          frame.radius + frame.ring, frame.radius + frame.ring),
      ring);

  canvas.clipRRect(SkRRect::MakeRectXY(inner, frame.radius, frame.radius),
                   /*doAntiAlias=*/true);
  canvas.drawImage(SkImages::RasterFromBitmap(page), inner.x(), inner.y());
  return framed;
}

}  // namespace clu
