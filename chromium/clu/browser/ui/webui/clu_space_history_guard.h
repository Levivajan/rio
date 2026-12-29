// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_SPACE_HISTORY_GUARD_H_
#define CLU_BROWSER_UI_WEBUI_CLU_SPACE_HISTORY_GUARD_H_

#include <string>

#include "content/public/browser/web_contents_user_data.h"

class BrowserWindowInterface;

namespace clu {

// Keep no history (Privacy per space, beta.spacePrivacy): a tab page of a space that keeps
// no history records nothing. While a page shows such a row, Chromium's HistoryTabHelper is taken off it, so no visit
// is added (redirect chains, 404s and titles included) and nothing is deleted afterwards (which would clear the
// profile's last session). This marker says the helper was taken off; when the page leaves the space, the space
// records history again or the switch goes off, the helper comes back and the marker goes. With the switch off and
// no marker, Apply() does nothing.
class CluSpaceHistoryGuard
    : public content::WebContentsUserData<CluSpaceHistoryGuard> {
 public:
  CluSpaceHistoryGuard(const CluSpaceHistoryGuard&) = delete;
  CluSpaceHistoryGuard& operator=(const CluSpaceHistoryGuard&) = delete;
  ~CluSpaceHistoryGuard() override;

  // Takes the history helper off `contents` or puts it back, from its row's space and the switch.
  static void Apply(content::WebContents* contents);
  // Apply() for every tab page of `browser` (a model change: new rows, moves between spaces).
  static void ApplyToPages(BrowserWindowInterface* browser);
  // Apply() for every tab page (the switch or a space's Keep no history changed).
  static void ApplyToOpenPages();
  // `contents` shows a row of a space that keeps no history, and the switch is on.
  static bool KeepsNoHistory(content::WebContents* contents);
  // The space is set to keep no history.
  static bool SpaceKeepsNoHistory(const std::string& space_id);

 private:
  friend class content::WebContentsUserData<CluSpaceHistoryGuard>;
  explicit CluSpaceHistoryGuard(content::WebContents* contents);

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_SPACE_HISTORY_GUARD_H_
