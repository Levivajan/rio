// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_TAB_THUMBNAILS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_TAB_THUMBNAILS_H_

#include <map>
#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"

class TabStripModel;
class TabStripModelChange;
class ThumbnailTabHelper;

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace clu {

// The page previews of the Ctrl+Tab cards: Chromium's own ThumbnailTabHelper on every tab of one window.
// Chromium makes them only where hover cards show images, which is not the Mac; the tab strip asks a tab's helper for
// a picture as the tab is left, while its page is still on screen. Nothing subscribes to them, so no page is captured in
// the background or loaded for a picture. JPEG, in memory only, gone with the tab.
class CluTabThumbnails {
 public:
  explicit CluTabThumbnails(TabStripModel* strip);
  CluTabThumbnails(const CluTabThumbnails&) = delete;
  CluTabThumbnails& operator=(const CluTabThumbnails&) = delete;
  ~CluTabThumbnails();

  void OnTabStripModelChanged(const TabStripModelChange& change);

  // Takes a picture of a page on screen now.
  void Capture(tabs::TabInterface* tab);
  // The page's last picture as a data: URL; nullopt before the first, and for one over kMaxThumbnailBytes.
  std::optional<std::string> DataUrl(tabs::TabInterface* tab) const;

 private:
  void Add(tabs::TabInterface* tab, content::WebContents* contents);

  std::map<raw_ptr<tabs::TabInterface>, std::unique_ptr<ThumbnailTabHelper>>
      helpers_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_TAB_THUMBNAILS_H_
