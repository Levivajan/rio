// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_space_menu_icon.h"

#import <Cocoa/Cocoa.h>

#include <optional>
#include <string>

#include "base/strings/utf_string_conversions.h"
#include "cc/paint/paint_flags.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/ui/webui/clu_space_symbol_paths.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/utils/SkParsePath.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"

namespace clu {

namespace {

constexpr int kIconSize = 16;
// strokeWidth of SpaceSymbolGlyph (src/renderer/common/spaceSymbols.tsx).
constexpr float kSymbolStroke = 1.4f;
constexpr int kTextSize = 13;

class SpaceIconSource : public gfx::CanvasImageSource {
 public:
  explicit SpaceIconSource(const SpaceEntry& space)
      : gfx::CanvasImageSource(gfx::Size(kIconSize, kIconSize)),
        kind_(space.icon_kind),
        value_(space.icon_value),
        name_(space.name) {}

  void Draw(gfx::Canvas* canvas) override {
    if (kind_ == "symbol" && DrawSymbol(canvas)) {
      return;
    }
    const std::u16string text = kind_ == "emoji" && !value_.empty()
                                    ? base::UTF8ToUTF16(value_)
                                    : SpaceMenuLetter(name_);
    const gfx::FontList base;
    canvas->DrawStringRectWithFlags(
        text, base.DeriveWithSizeDelta(kTextSize - base.GetFontSize()),
        SK_ColorBLACK, gfx::Rect(size()), gfx::Canvas::TEXT_ALIGN_CENTER);
  }

 private:
  // False for a symbol this build has no glyph for: the row shows the letter.
  bool DrawSymbol(gfx::Canvas* canvas) {
    for (const SpaceSymbolPaths& symbol : kSpaceSymbolPaths) {
      if (value_ != symbol.name) {
        continue;
      }
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(kSymbolStroke);
      flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
      flags.setStrokeJoin(cc::PaintFlags::kRound_Join);
      flags.setColor(SK_ColorBLACK);
      for (const char* d : symbol.paths) {
        if (!d) {
          break;
        }
        if (const std::optional<SkPath> path = SkParsePath::FromSVGString(d)) {
          canvas->DrawPath(*path, flags);
        }
      }
      return true;
    }
    return false;
  }

  const std::string kind_;
  const std::string value_;
  const std::string name_;
};

}  // namespace

ui::ImageModel SpaceMenuIcon(const SpaceEntry& space) {
  gfx::Image image(
      gfx::CanvasImageSource::MakeImageSkia<SpaceIconSource>(space));
  // The menu reads this same NSImage back from the image's shared storage.
  if (space.icon_kind != "emoji" || space.icon_value.empty()) {
    [image.ToNSImage() setTemplate:YES];
  }
  return ui::ImageModel::FromImage(image);
}

}  // namespace clu
