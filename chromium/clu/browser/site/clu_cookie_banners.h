// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SITE_CLU_COOKIE_BANNERS_H_
#define CLU_BROWSER_SITE_CLU_COOKIE_BANNERS_H_

#include <string>

#include "base/containers/span.h"

// Hide cookie banners (blocking.cookieBanners): the containers of the consent tools most sites
// use, by the ids and classes those tools give them, hidden with user-origin CSS like the blocker's ad slots. Nothing
// is clicked and nothing is accepted, so a site that asks first keeps treating the visit as not asked.
namespace clu {

// Each hidden by a rule of its own, so a selector Blink does not know never drops the others.
base::span<const char* const> CookieBannerSelectors();

// The hiding rules, then the rules that let a page scroll again where a tool locks it while its banner is up.
const std::string& CookieBannerCss();

}  // namespace clu

#endif  // CLU_BROWSER_SITE_CLU_COOKIE_BANNERS_H_
