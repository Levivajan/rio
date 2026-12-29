// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_CONTAINER_GUARD_H_
#define CLU_BROWSER_UI_WEBUI_CLU_CONTAINER_GUARD_H_

#include <optional>
#include <string>

#include "content/public/browser/web_contents_user_data.h"

struct NavigateParams;

namespace content {
class NavigationThrottleRegistry;
class WebContents;
}  // namespace content

// Containers and pages. A page's storage is fixed when it is made, and Chromium
// makes pages in many places (session restore, tab discard, links, extensions), so no list of those places can be
// trusted to be whole. The guard is: before a request of a tab's main frame goes out, the tab's container and the
// page's storage must agree, or the load is cancelled and the page is made again where it belongs.
namespace clu {

// The container Rio chose for a page before its first load. A page without one was made by Chromium: the row it
// becomes gets its container from the page and its opener (CluWindowState::ContainerForNewPage()).
class CluChosenContainer
    : public content::WebContentsUserData<CluChosenContainer> {
 public:
  CluChosenContainer(const CluChosenContainer&) = delete;
  CluChosenContainer& operator=(const CluChosenContainer&) = delete;
  ~CluChosenContainer() override;

  static void Set(content::WebContents* contents, const std::string& id);
  static std::optional<std::string> Get(content::WebContents* contents);

 private:
  friend class content::WebContentsUserData<CluChosenContainer>;
  CluChosenContainer(content::WebContents* contents, std::string id);

  std::string id_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// For every navigation: adds the guard where the page is, or may become, a tab of a profile with containers.
void MaybeAddContainerGuard(content::NavigationThrottleRegistry& registry);

// chrome::Navigate(), for a link that opens in a new tab or window and has no script tie to `source`: makes its page
// in the right container, loads it, and leaves it in `params->contents_to_insert` for Chromium to place. Does nothing
// in a profile without containers.
void PlaceNewPageInContainer(NavigateParams* params,
                             content::WebContents* source);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_CONTAINER_GUARD_H_
