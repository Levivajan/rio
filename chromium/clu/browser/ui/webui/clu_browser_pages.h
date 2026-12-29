// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_BROWSER_PAGES_H_
#define CLU_BROWSER_UI_WEBUI_CLU_BROWSER_PAGES_H_

#include <optional>
#include <string>
#include <string_view>

#include "clu/common/mojom/data.mojom.h"

class GURL;

// settings.openBrowser: the app settings' links into Chromium's own pages. Which
// URL each page is, and which window it opens in when Settings > Profiles names a profile. No browser objects, so
// the unit tests run without a profile.
namespace clu {

class CluSpaceList;

// The page's URL: chrome://settings/<sub page> as chrome::ShowSettingsSubPage() opens it, and for Passwords
// Chromium's Password Manager (chrome://password-manager/passwords, GetGooglePasswordManagerSubPageURLStr()), since
// Chromium 158's settings have no passwords page and send chrome://settings/passwords to their first page.
// No page: chrome://settings/.
GURL BrowserPageUrl(std::optional<mojom::SettingsOpenBrowserInputPage> page);

// Where the page opens.
struct BrowserPageRoute {
  enum class Kind {
    // The window the settings belong to: no profile asked for, or the one that window shows.
    kThisWindow,
    // A main window of the profile asked for, on the space it shows; with none open, a new one on `space_id`.
    kProfileWindow,
    // A profile no space uses: a Rio window of it moves to another profile's space at once, so nothing opens.
    kNoSpace,
    // Not a Rio profile.
    kUnknownProfile,
  };
  Kind kind = Kind::kThisWindow;
  std::string space_id;
};

// `window_profile_id` is the Clu id of the window the settings belong to (empty for a private window, which then
// sends every named profile to that profile's own window). A new window opens on the space a window showed last when
// it is the profile's, else on the profile's first space.
BrowserPageRoute RouteBrowserPage(const CluSpaceList& list,
                                  std::string_view window_profile_id,
                                  const std::optional<std::string>& profile_id);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_BROWSER_PAGES_H_
