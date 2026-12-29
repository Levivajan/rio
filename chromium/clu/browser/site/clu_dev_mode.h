// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SITE_CLU_DEV_MODE_H_
#define CLU_BROWSER_SITE_CLU_DEV_MODE_H_

#include <string>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"

class PrefService;

namespace base {
class SupportsUserData;
}  // namespace base

// Developer Mode of a site: the user's choice, else on for local sites. A regular
// window's choice is a row in Local State (kCluDevModeSitesPref), so every window and the next launch follow it. A
// private window starts from those choices and keeps its own in memory on its private profile: every private window
// follows it, nothing about the visit is stored, and it is gone with the last private window.
//
// `private_profile` is the off-the-record profile of a private window and null for a regular window.
namespace clu {

bool IsSiteInDevMode(PrefService* local_state,
                     base::SupportsUserData* private_profile,
                     const std::string& site);

// Does nothing for a `site` that is no site key (SiteKey()).
void SetSiteDevMode(PrefService* local_state,
                    base::SupportsUserData* private_profile,
                    const std::string& site,
                    bool on);

// Refresh Without Cache: every reload of the pages of `site` asks the
// network again. Off until the user turns it on, from the reload button's menu, Site controls or the View menu; kept
// next to Developer Mode's own choice, and in force with or without it.
bool IsSiteReloadedWithoutCache(PrefService* local_state,
                                base::SupportsUserData* private_profile,
                                const std::string& site);
void SetSiteReloadedWithoutCache(PrefService* local_state,
                                 base::SupportsUserData* private_profile,
                                 const std::string& site,
                                 bool on);

// Runs `callback` when a private window of `private_profile` changes a choice.
base::CallbackListSubscription ObservePrivateDevMode(
    base::SupportsUserData* private_profile,
    base::RepeatingClosure callback);

}  // namespace clu

#endif  // CLU_BROWSER_SITE_CLU_DEV_MODE_H_
