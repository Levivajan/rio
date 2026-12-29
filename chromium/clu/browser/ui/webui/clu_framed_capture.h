// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_FRAMED_CAPTURE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_FRAMED_CAPTURE_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "clu/browser/ui/webui/clu_framed_picture.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"

namespace content {
class WebContents;
}  // namespace content

namespace clu {

// One Capture with Background, from the picture of the page to Copy: the window keeps it while its dialog is open. The
// drawing (clu_framed_picture.h) and the wallpaper's file stay off the UI thread.
class CluFramedCapture {
 public:
  // The framed picture small, as a data: URL, and whether the wallpaper it was asked for could be read.
  using PreviewDone = base::OnceCallback<void(std::string, bool)>;
  using CopyDone = base::OnceCallback<void(const SkBitmap&)>;

  CluFramedCapture(base::WeakPtr<content::WebContents> contents,
                   SkBitmap page,
                   std::optional<SkColor> site);
  CluFramedCapture(const CluFramedCapture&) = delete;
  CluFramedCapture& operator=(const CluFramedCapture&) = delete;
  ~CluFramedCapture();

  // The page it is a picture of; null once that is gone.
  base::WeakPtr<content::WebContents> contents() const { return contents_; }

  // `mark`: "Captured with Rio" under the page. Neither callback runs after the capture is gone.
  void Preview(const PictureLook& look, bool mark, PreviewDone done);
  void Copy(const PictureLook& look, bool mark, CopyDone done);

 private:
  // Runs `next` once the wallpaper is read, at once when `look` needs none.
  void WithWallpaper(const PictureLook& look, base::OnceClosure next);
  // `mark_width`: the page width the line under it is for, 0 for no line.
  PictureParts PartsFor(const SkBitmap& page, int mark_width) const;
  void DrawPreview(PictureLook look, bool mark, PreviewDone done);
  void DrawCopy(PictureLook look, bool mark, CopyDone done);

  base::WeakPtr<content::WebContents> contents_;
  SkBitmap page_;
  // `page_` at the dialog's size, made with the first preview.
  SkBitmap small_;
  std::optional<SkColor> site_;
  bool wallpaper_read_ = false;
  SkBitmap wallpaper_;
  base::WeakPtrFactory<CluFramedCapture> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_FRAMED_CAPTURE_H_
