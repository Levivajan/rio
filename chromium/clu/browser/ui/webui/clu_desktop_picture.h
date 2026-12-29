// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_DESKTOP_PICTURE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_DESKTOP_PICTURE_H_

#include "base/files/file_path.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace clu {

// The file of the main screen's wallpaper, empty without one. UI thread.
base::FilePath DesktopPicturePath();

// That picture, at most `max_side` pixels a side; empty for a file that is no picture or that macOS keeps from Rio.
// Reads the disk: not for the UI thread.
SkBitmap LoadDesktopPicture(const base::FilePath& path, int max_side);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_DESKTOP_PICTURE_H_
