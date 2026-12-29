// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_browser_pages.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/values.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

// Settings > Profiles' links open the page they name, in the profile picked in the list.
namespace clu {
namespace {

using Page = mojom::SettingsOpenBrowserInputPage;
using Kind = BrowserPageRoute::Kind;

constexpr char kHome[] = "11111111-1111-4111-8111-111111111111";
constexpr char kWork[] = "22222222-2222-4222-8222-222222222222";
constexpr char kUnused[] = "33333333-3333-4333-8333-333333333333";
constexpr char kS1[] = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1";
constexpr char kS2[] = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa2";
constexpr char kS3[] = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa3";

base::DictValue ProfileValue(const std::string& id, const std::string& dir, bool is_default) {
  return base::DictValue().Set("id", id).Set("dir", dir).Set("name", "P").Set("default", is_default);
}

base::DictValue SpaceValue(const std::string& id, const std::string& profile_id) {
  return base::DictValue()
      .Set("id", id)
      .Set("name", "S")
      .Set("icon_kind", "letter")
      .Set("icon_value", "")
      .Set("color", "blue")
      .Set("profile_id", profile_id);
}

// Home has S1; Work has S2 then S3; Unused has none.
class CluBrowserPagesTest : public testing::Test {
 protected:
  CluBrowserPagesTest() : list_(base::BindRepeating([] { return std::string(); })) {}

  void Load(std::string_view last_space) {
    base::ListValue profiles;
    profiles.Append(ProfileValue(kHome, "Default", true));
    profiles.Append(ProfileValue(kWork, "Profile 1", false));
    profiles.Append(ProfileValue(kUnused, "Profile 2", false));
    base::ListValue spaces;
    spaces.Append(SpaceValue(kS1, kHome));
    spaces.Append(SpaceValue(kS2, kWork));
    spaces.Append(SpaceValue(kS3, kWork));
    list_.Load(&profiles, &spaces, last_space);
  }

  CluSpaceList list_;
};

TEST(CluBrowserPagesUrlTest, EachPageIsTheChromiumPageItNames) {
  EXPECT_EQ(BrowserPageUrl(Page::kPasswords), GURL("chrome://password-manager/passwords"));
  EXPECT_EQ(BrowserPageUrl(Page::kPrivacy), GURL("chrome://settings/privacy"));
  EXPECT_EQ(BrowserPageUrl(Page::kPayments), GURL("chrome://settings/payments"));
  EXPECT_EQ(BrowserPageUrl(Page::kNotifications), GURL("chrome://settings/content/notifications"));
  EXPECT_EQ(BrowserPageUrl(Page::kSiteSettings), GURL("chrome://settings/content"));
  EXPECT_EQ(BrowserPageUrl(Page::kSearch), GURL("chrome://settings/search"));
  EXPECT_EQ(BrowserPageUrl(Page::kDownloads), GURL("chrome://settings/downloads"));
  EXPECT_EQ(BrowserPageUrl(Page::kPerformance), GURL("chrome://settings/performance"));
  EXPECT_EQ(BrowserPageUrl(Page::kAbout), GURL("chrome://settings/help"));
  EXPECT_EQ(BrowserPageUrl(Page::kRoot), GURL("chrome://settings/"));
  EXPECT_EQ(BrowserPageUrl(std::nullopt), GURL("chrome://settings/"));
  // The bug: Chromium 158's settings have no passwords page, so this URL showed their first page.
  EXPECT_NE(BrowserPageUrl(Page::kPasswords), GURL("chrome://settings/passwords"));
}

TEST_F(CluBrowserPagesTest, NoProfileOrTheWindowsOwnOpensInThisWindow) {
  Load(kS1);
  EXPECT_EQ(RouteBrowserPage(list_, kHome, std::nullopt).kind, Kind::kThisWindow);
  EXPECT_EQ(RouteBrowserPage(list_, kHome, std::string(kHome)).kind, Kind::kThisWindow);
  // A private window has no profile id: no request matches it by accident.
  EXPECT_EQ(RouteBrowserPage(list_, "", std::nullopt).kind, Kind::kThisWindow);
}

TEST_F(CluBrowserPagesTest, AnotherProfileOpensInItsWindowOnItsFirstSpace) {
  Load(kS1);
  const BrowserPageRoute route = RouteBrowserPage(list_, kHome, std::string(kWork));
  EXPECT_EQ(route.kind, Kind::kProfileWindow);
  EXPECT_EQ(route.space_id, kS2);
  // From a private window too.
  EXPECT_EQ(RouteBrowserPage(list_, "", std::string(kHome)).kind, Kind::kProfileWindow);
  EXPECT_EQ(RouteBrowserPage(list_, "", std::string(kHome)).space_id, kS1);
}

TEST_F(CluBrowserPagesTest, ANewWindowOpensOnTheProfilesLastSpace) {
  Load(kS3);
  const BrowserPageRoute route = RouteBrowserPage(list_, kHome, std::string(kWork));
  EXPECT_EQ(route.kind, Kind::kProfileWindow);
  EXPECT_EQ(route.space_id, kS3);
  // The last space is another profile's: the asked profile's first space.
  EXPECT_EQ(RouteBrowserPage(list_, kWork, std::string(kHome)).space_id, kS1);
}

TEST_F(CluBrowserPagesTest, AProfileNoSpaceUsesOrAnUnknownOneOpensNothing) {
  Load(kS1);
  EXPECT_EQ(RouteBrowserPage(list_, kHome, std::string(kUnused)).kind, Kind::kNoSpace);
  EXPECT_EQ(RouteBrowserPage(list_, kHome, std::string("44444444-4444-4444-8444-444444444444")).kind,
            Kind::kUnknownProfile);
  EXPECT_EQ(RouteBrowserPage(list_, kHome, std::string()).kind, Kind::kUnknownProfile);
}

}  // namespace
}  // namespace clu
