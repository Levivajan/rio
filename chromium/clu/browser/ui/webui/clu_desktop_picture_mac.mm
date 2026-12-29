// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_desktop_picture.h"

#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "skia/ext/skia_utils_mac.h"

namespace clu {

base::FilePath DesktopPicturePath() {
  NSScreen* screen = NSScreen.mainScreen;
  NSURL* url = screen ? [NSWorkspace.sharedWorkspace desktopImageURLForScreen:screen]
                      : nil;
  return url ? base::apple::NSURLToFilePath(url) : base::FilePath();
}

SkBitmap LoadDesktopPicture(const base::FilePath& path, int max_side) {
  if (path.empty()) {
    return SkBitmap();
  }
  base::apple::ScopedCFTypeRef<CGImageSourceRef> source(CGImageSourceCreateWithURL(
      base::apple::NSToCFPtrCast(base::apple::FilePathToNSURL(path)), nullptr));
  if (!source) {
    return SkBitmap();
  }
  NSDictionary* options = @{
    base::apple::CFToNSPtrCast(kCGImageSourceCreateThumbnailFromImageAlways) : @YES,
    base::apple::CFToNSPtrCast(kCGImageSourceCreateThumbnailWithTransform) : @YES,
    base::apple::CFToNSPtrCast(kCGImageSourceThumbnailMaxPixelSize) : @(max_side),
  };
  base::apple::ScopedCFTypeRef<CGImageRef> image(CGImageSourceCreateThumbnailAtIndex(
      source.get(), 0, base::apple::NSToCFPtrCast(options)));
  return image ? skia::CGImageToSkBitmap(image.get()) : SkBitmap();
}

}  // namespace clu
