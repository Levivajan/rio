// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_DATA_CLU_BROWSING_DATA_H_
#define CLU_BROWSER_DATA_CLU_BROWSING_DATA_H_

#include <cstdint>
#include <string_view>

#include "base/functional/callback_forward.h"
#include "clu/browser/data/clu_clear_plan.h"

class GURL;
class Profile;

// Runs a ClearPlan on one profile (browsingData.clear): Chromium's BrowsingDataRemover of that profile
// clears the data types, the profile's CluModelService the archive rows. `done` runs once both have finished. Each
// Clu profile is a Chromium profile, so "the right partition" is the profile the payload names.
namespace clu {

void RunClearPlan(Profile* profile, const ClearPlan& plan, base::OnceClosure done);

// View ▸ Clear Cookies and Refresh, Clear Cache and Refresh: clears the `remove_mask` data types of `url`'s site
// (its registrable domain, else its host) on `profile`, then runs `done`. Only the data in `container_id`, or the
// profile's own for an empty id.
void ClearSiteData(Profile* profile,
                   const GURL& url,
                   uint64_t remove_mask,
                   std::string_view container_id,
                   base::OnceClosure done);

// Every removal on `profile`'s BrowsingDataRemover that clears cookies or site storage of every site, Rio's Clear
// Browsing Data dialog or Chromium's Delete browsing data (chrome://settings/clearBrowserData), also drops the site
// storage an import staged for the next launch (DeletePendingSiteStorage()), before the removal reports done. A
// removal of every site's cookies, site storage or cache clears the same in the profile's containers, which Chromium's
// remover leaves alone. Wraps
// the profile's own remover delegate, which keeps doing the rest. Once per profile; off-the-record profiles stage
// nothing and are left alone.
void ClearStagedSiteStorageWithBrowsingData(Profile* profile);

}  // namespace clu

#endif  // CLU_BROWSER_DATA_CLU_BROWSING_DATA_H_
