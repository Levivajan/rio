// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_cookie_banners.h"

#include "base/no_destructor.h"
#include "base/strings/strcat.h"

namespace clu {

namespace {

constexpr const char* kSelectors[] = {
    // OneTrust and CookieLaw
    "#onetrust-consent-sdk",
    "#onetrust-banner-sdk",
    ".onetrust-pc-dark-filter",
    "#optanon",
    // Cookiebot
    "#CybotCookiebotDialog",
    "#CybotCookiebotDialogBodyUnderlay",
    // Google's consent messages
    ".fc-consent-root",
    // Usercentrics
    "#usercentrics-root",
    "#usercentrics-cmp-ui",
    // Didomi
    "#didomi-host",
    // Quantcast Choice, InMobi
    ".qc-cmp2-container",
    "#qc-cmp2-container",
    // Sourcepoint
    "div[id^=\"sp_message_container_\"]",
    // TrustArc
    "#truste-consent-track",
    ".truste_overlay",
    ".truste_box_overlay",
    ".trustarc-banner-wrapper",
    // Osano, and its older Cookie Consent script
    ".osano-cm-window",
    ".cc-window.cc-banner",
    ".cc-window.cc-floating",
    // CookieYes and the WordPress plugins
    ".cky-consent-container",
    ".cky-overlay",
    "#cookie-law-info-bar",
    "#cmplz-cookiebanner-container",
    "#moove_gdpr_cookie_info_bar",
    "#BorlabsCookieBox",
    "#cookie-notice",
    // iubenda
    "#iubenda-cs-banner",
    // Axeptio, tarteaucitron, Klaro
    "#axeptio_overlay",
    "#tarteaucitronAlertBig",
    "#tarteaucitronRoot.tarteaucitronBeforeVisible",
    ".klaro .cookie-notice",
    // Termly, CookieScript, CookieFirst, Ketch, Transcend
    "#termly-code-snippet-support",
    "#cookiescript_injected_wrapper",
    "#cookiescript_injected",
    ".cookiefirst-root",
    "#ketch-consent-banner",
    "#transcend-consent-manager",
    // consentmanager.net
    "#cmpbox",
    "#cmpbox2",
    // HubSpot, Shopify
    "#hs-eu-cookie-confirmation",
    "#shopify-pc__banner",
};

// The classes the tools put on the page while their banner is up.
constexpr char kScroll[] =
    "body.didomi-popup-open,html.didomi-popup-open,"
    "html.sp-message-open,body.sp-message-open,"
    "body.qc-cmp-ui-showing,"
    "body.cookiebot-scroll-lock,"
    "body.cmplz-banner-open,"
    "html.cmpbox-open,body.cmpbox-open"
    "{overflow:auto!important;position:static!important}\n";

}  // namespace

base::span<const char* const> CookieBannerSelectors() {
  return kSelectors;
}

const std::string& CookieBannerCss() {
  static const base::NoDestructor<std::string> css([] {
    std::string out;
    for (const char* selector : kSelectors) {
      base::StrAppend(&out, {selector, "{display:none!important}\n"});
    }
    out += kScroll;
    return out;
  }());
  return *css;
}

}  // namespace clu
