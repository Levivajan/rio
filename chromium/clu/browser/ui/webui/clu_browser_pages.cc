// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_browser_pages.h"

#include <vector>

#include "base/strings/strcat.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "url/gurl.h"

namespace clu {

namespace {

// chrome::kChromeUISettingsURL, and chrome::kChromeUIPasswordManagerURL with chrome::kPasswordManagerSubPage
// (chrome/common/webui_url_constants.h). Spelled out so this target needs no //chrome/common; the browser test
// checks them against Chromium's.
constexpr char kSettingsUrl[] = "chrome://settings/";
constexpr char kPasswordManagerPasswordsUrl[] =
    "chrome://password-manager/passwords";

}  // namespace

GURL BrowserPageUrl(std::optional<mojom::SettingsOpenBrowserInputPage> page) {
  // Chromium's sub page names (chrome::kPrivacySubPage, kPaymentsSubPage, kSearchSubPage, ...).
  std::string_view sub_page;
  if (page) {
    switch (*page) {
      case mojom::SettingsOpenBrowserInputPage::kRoot:
        break;
      case mojom::SettingsOpenBrowserInputPage::kPrivacy:
        sub_page = "privacy";
        break;
      case mojom::SettingsOpenBrowserInputPage::kPasswords:
        return GURL(kPasswordManagerPasswordsUrl);
      case mojom::SettingsOpenBrowserInputPage::kPayments:
        sub_page = "payments";
        break;
      case mojom::SettingsOpenBrowserInputPage::kNotifications:
        sub_page = "content/notifications";
        break;
      case mojom::SettingsOpenBrowserInputPage::kSiteSettings:
        sub_page = "content";
        break;
      case mojom::SettingsOpenBrowserInputPage::kSearch:
        sub_page = "search";
        break;
      case mojom::SettingsOpenBrowserInputPage::kDownloads:
        sub_page = "downloads";
        break;
      case mojom::SettingsOpenBrowserInputPage::kPerformance:
        sub_page = "performance";
        break;
      case mojom::SettingsOpenBrowserInputPage::kAbout:
        sub_page = "help";
        break;
    }
  }
  return GURL(base::StrCat({kSettingsUrl, sub_page}));
}

BrowserPageRoute RouteBrowserPage(const CluSpaceList& list,
                                  std::string_view window_profile_id,
                                  const std::optional<std::string>& profile_id) {
  using Kind = BrowserPageRoute::Kind;
  if (!profile_id ||
      (!window_profile_id.empty() && *profile_id == window_profile_id)) {
    return {Kind::kThisWindow, std::string()};
  }
  if (!list.FindProfile(*profile_id)) {
    return {Kind::kUnknownProfile, std::string()};
  }
  const std::vector<SpaceEntry> spaces = list.SpacesOf(*profile_id);
  if (spaces.empty()) {
    return {Kind::kNoSpace, std::string()};
  }
  for (const SpaceEntry& space : spaces) {
    if (space.id == list.last_space()) {
      return {Kind::kProfileWindow, space.id};
    }
  }
  return {Kind::kProfileWindow, spaces.front().id};
}

}  // namespace clu
