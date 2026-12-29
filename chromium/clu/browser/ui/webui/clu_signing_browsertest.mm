// Copyright 2026 The Rio Authors. All rights reserved.

#include <string>

#include "base/strings/string_util.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/webauthn/chrome_web_authentication_delegate.h"
#include "chrome/common/chrome_version.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"

// Chromium's Touch ID passkeys live in the keychain group
// MAC_TEAM_IDENTIFIER_STRING "." MAC_BUNDLE_IDENTIFIER_STRING ".webauthn", and Touch ID turns off unless the signed
// keychain-access-groups entitlement names that exact group. build.sh compiles the Developer ID team in as BRANDING's
// MAC_TEAM_ID for a release package.sh signs with a Developer ID, and leaves it empty for test and self-signed builds.
// The packaged app itself is checked by package.sh (entitlements.mjs signed), since browser tests never run on one.
namespace clu {
namespace {

using CluSigningBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(CluSigningBrowserTest, CluSigningTouchIdGroupNamesTheCompiledTeam) {
  const std::string team = MAC_TEAM_IDENTIFIER_STRING;
  // Empty (a build with no Developer ID set up) or an Apple team identifier: ten uppercase letters and digits.
  if (!team.empty()) {
    ASSERT_EQ(team.size(), 10u) << team;
    for (char c : team) {
      EXPECT_TRUE(base::IsAsciiUpper(c) || base::IsAsciiDigit(c)) << team;
    }
  }
  const auto config = ChromeWebAuthenticationDelegate::TouchIdAuthenticatorConfigForProfile(browser()->GetProfile());
  EXPECT_EQ(config.keychain_access_group, team + "." + MAC_BUNDLE_IDENTIFIER_STRING + ".webauthn");
}

}  // namespace
}  // namespace clu
