// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_framed_capture.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/thread_pool.h"
#include "clu/browser/ui/webui/clu_desktop_picture.h"
#include "content/public/browser/web_contents.h"
#include "skia/ext/image_operations.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_utils.h"

namespace clu {
namespace {

// Twice what the dialog shows, less its margins.
constexpr int kPreviewWidth = 600;
constexpr int kWallpaperSide = 3840;
constexpr char16_t kMark[] = u"Captured with Rio";

// Text is drawn on the UI thread; the picture takes it as a bitmap.
SkBitmap DrawMark(int page_width) {
  const gfx::FontList fonts(gfx::Font("", PictureMarkSize(page_width)));
  const gfx::Size size = gfx::GetStringSize(kMark, fonts);
  gfx::Canvas canvas(size, 1.0f, /*is_opaque=*/false);
  canvas.DrawStringRect(kMark, fonts, SkColorSetA(SK_ColorWHITE, 0xCC),
                        gfx::Rect(size));
  return canvas.GetBitmap();
}

struct DrawnPreview {
  SkBitmap small;
  std::string image;
};

DrawnPreview DrawSmall(PictureParts parts, PictureLook look) {
  if (parts.page.width() > kPreviewWidth) {
    parts.page = skia::ImageOperations::Resize(
        parts.page, skia::ImageOperations::RESIZE_BEST, kPreviewWidth,
        std::max(1, parts.page.height() * kPreviewWidth / parts.page.width()));
    parts.page.setImmutable();
  }
  const SkBitmap framed = FramePicture(parts, look);
  return {parts.page, framed.drawsNothing() ? std::string()
                                            : webui::GetBitmapDataUrl(framed)};
}

constexpr base::TaskTraits kDraw = {
    base::TaskPriority::USER_BLOCKING,
    base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN};

}  // namespace

CluFramedCapture::CluFramedCapture(base::WeakPtr<content::WebContents> contents,
                                   SkBitmap page,
                                   std::optional<SkColor> site)
    : contents_(std::move(contents)), page_(std::move(page)), site_(site) {
  page_.setImmutable();
}

CluFramedCapture::~CluFramedCapture() = default;

void CluFramedCapture::Preview(const PictureLook& look,
                               bool mark,
                               PreviewDone done) {
  WithWallpaper(look, base::BindOnce(&CluFramedCapture::DrawPreview,
                                     weak_ptr_factory_.GetWeakPtr(), look, mark,
                                     std::move(done)));
}

void CluFramedCapture::Copy(const PictureLook& look, bool mark, CopyDone done) {
  WithWallpaper(look, base::BindOnce(&CluFramedCapture::DrawCopy,
                                     weak_ptr_factory_.GetWeakPtr(), look, mark,
                                     std::move(done)));
}

void CluFramedCapture::WithWallpaper(const PictureLook& look,
                                     base::OnceClosure next) {
  if (wallpaper_read_ ||
      look.background != PictureLook::Background::kWallpaper) {
    std::move(next).Run();
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&LoadDesktopPicture, DesktopPicturePath(), kWallpaperSide),
      base::BindOnce(
          [](base::WeakPtr<CluFramedCapture> self, base::OnceClosure next,
             SkBitmap wallpaper) {
            if (!self) {
              return;
            }
            wallpaper.setImmutable();
            self->wallpaper_ = std::move(wallpaper);
            self->wallpaper_read_ = true;
            std::move(next).Run();
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(next)));
}

PictureParts CluFramedCapture::PartsFor(const SkBitmap& page,
                                        int mark_width) const {
  PictureParts parts;
  parts.page = page;
  parts.site = site_;
  parts.wallpaper = wallpaper_;
  if (mark_width > 0) {
    parts.mark = DrawMark(mark_width);
    parts.mark.setImmutable();
  }
  return parts;
}

void CluFramedCapture::DrawPreview(PictureLook look,
                                   bool mark,
                                   PreviewDone done) {
  PictureParts parts =
      PartsFor(small_.drawsNothing() ? page_ : small_,
               mark ? std::min(page_.width(), kPreviewWidth) : 0);
  const bool readable =
      look.background != PictureLook::Background::kWallpaper ||
      !wallpaper_.drawsNothing();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kDraw, base::BindOnce(&DrawSmall, std::move(parts), look),
      base::BindOnce(
          [](base::WeakPtr<CluFramedCapture> self, bool readable,
             PreviewDone done, DrawnPreview drawn) {
            if (self) {
              self->small_ = std::move(drawn.small);
              std::move(done).Run(std::move(drawn.image), readable);
            }
          },
          weak_ptr_factory_.GetWeakPtr(), readable, std::move(done)));
}

void CluFramedCapture::DrawCopy(PictureLook look, bool mark, CopyDone done) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kDraw,
      base::BindOnce(&FramePicture, PartsFor(page_, mark ? page_.width() : 0), look),
      base::BindOnce(
          [](base::WeakPtr<CluFramedCapture> self, CopyDone done,
             SkBitmap framed) {
            if (self) {
              std::move(done).Run(framed);
            }
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(done)));
}

}  // namespace clu
