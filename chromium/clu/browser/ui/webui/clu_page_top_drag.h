// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_PAGE_TOP_DRAG_H_
#define CLU_BROWSER_UI_WEBUI_CLU_PAGE_TOP_DRAG_H_

#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr_exclusion.h"

namespace content {
class WebContents;
}  // namespace content

namespace clu {

// Advanced, Move the window by the top of a page (macOS): a drag that starts near the page card's top, where the page
// shows the ordinary arrow, moves the window (clu_page_top_drag_rules.h). The page gets the press at once, so a click
// there works as anywhere; as the drag starts it gets a release away from the press, so nothing under it is clicked.
// A local event monitor does it, so Chromium's own page view stays as it is.
class CluPageTopDrag {
 public:
  // The pages the window shows now.
  using Pages = base::RepeatingCallback<std::vector<content::WebContents*>()>;

  explicit CluPageTopDrag(Pages pages);
  CluPageTopDrag(const CluPageTopDrag&) = delete;
  CluPageTopDrag& operator=(const CluPageTopDrag&) = delete;
  ~CluPageTopDrag();

 private:
  // The NSEvent local monitor (an id, retained): an Objective-C object, so raw_ptr has nothing to protect.
  RAW_PTR_EXCLUSION void* monitor_ = nullptr;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_PAGE_TOP_DRAG_H_
