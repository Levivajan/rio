// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_dev_mode.h"

#include "base/functional/bind.h"
#include "base/supports_user_data.h"
#include "base/test/bind.h"
#include "clu/browser/site/clu_site_key.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

class TestProfile : public base::SupportsUserData {};

class CluDevModeTest : public testing::Test {
 protected:
  void SetUp() override {
    local_state_.registry()->RegisterDictionaryPref(kCluDevModeSitesPref);
    local_state_.registry()->RegisterDictionaryPref(kCluNoCacheSitesPref);
  }

  TestingPrefServiceSimple local_state_;
};

TEST_F(CluDevModeTest, ARegularChoiceIsStoredAndTheDefaultDropsItsRow) {
  EXPECT_FALSE(IsSiteInDevMode(&local_state_, nullptr, "a.test"));
  EXPECT_TRUE(IsSiteInDevMode(&local_state_, nullptr, "localhost"));
  SetSiteDevMode(&local_state_, nullptr, "a.test", true);
  EXPECT_TRUE(IsSiteInDevMode(&local_state_, nullptr, "a.test"));
  EXPECT_EQ(local_state_.GetDict(kCluDevModeSitesPref).size(), 1u);
  SetSiteDevMode(&local_state_, nullptr, "a.test", false);
  EXPECT_TRUE(local_state_.GetDict(kCluDevModeSitesPref).empty());
  SetSiteDevMode(&local_state_, nullptr, "not a site/", true);
  EXPECT_TRUE(local_state_.GetDict(kCluDevModeSitesPref).empty());
}

// The row did nothing in a private window. It works there, and nothing about the visit is stored.
TEST_F(CluDevModeTest, APrivateChoiceStaysInMemoryAndWinsThere) {
  SetSiteDevMode(&local_state_, nullptr, "b.test", true);
  const base::DictValue stored =
      local_state_.GetDict(kCluDevModeSitesPref).Clone();
  {
    TestProfile incognito;
    // A private window starts from the stored choices.
    EXPECT_TRUE(IsSiteInDevMode(&local_state_, &incognito, "b.test"));
    EXPECT_TRUE(IsSiteInDevMode(&local_state_, &incognito, "localhost"));
    SetSiteDevMode(&local_state_, &incognito, "localhost", false);
    SetSiteDevMode(&local_state_, &incognito, "a.test", true);
    EXPECT_FALSE(IsSiteInDevMode(&local_state_, &incognito, "localhost"));
    EXPECT_TRUE(IsSiteInDevMode(&local_state_, &incognito, "a.test"));
    // Regular windows see none of it.
    EXPECT_TRUE(IsSiteInDevMode(&local_state_, nullptr, "localhost"));
    EXPECT_FALSE(IsSiteInDevMode(&local_state_, nullptr, "a.test"));
    EXPECT_EQ(local_state_.GetDict(kCluDevModeSitesPref), stored);
  }
  TestProfile next;
  EXPECT_FALSE(IsSiteInDevMode(&local_state_, &next, "a.test"));
}

// The site keeps the choice, with or without Developer Mode.
TEST_F(CluDevModeTest, RefreshWithoutCacheIsPerSite) {
  EXPECT_FALSE(IsSiteReloadedWithoutCache(&local_state_, nullptr, "localhost"));
  SetSiteReloadedWithoutCache(&local_state_, nullptr, "localhost", true);
  EXPECT_TRUE(IsSiteReloadedWithoutCache(&local_state_, nullptr, "localhost"));
  EXPECT_FALSE(IsSiteReloadedWithoutCache(&local_state_, nullptr, "127.0.0.1"));
  SetSiteDevMode(&local_state_, nullptr, "localhost", false);
  EXPECT_TRUE(IsSiteReloadedWithoutCache(&local_state_, nullptr, "localhost"));
  SetSiteDevMode(&local_state_, nullptr, "localhost", true);
  EXPECT_TRUE(IsSiteReloadedWithoutCache(&local_state_, nullptr, "localhost"));

  TestProfile incognito;
  EXPECT_TRUE(IsSiteReloadedWithoutCache(&local_state_, &incognito, "localhost"));
  SetSiteReloadedWithoutCache(&local_state_, &incognito, "localhost", false);
  EXPECT_FALSE(
      IsSiteReloadedWithoutCache(&local_state_, &incognito, "localhost"));
  EXPECT_TRUE(IsSiteReloadedWithoutCache(&local_state_, nullptr, "localhost"));

  SetSiteReloadedWithoutCache(&local_state_, nullptr, "localhost", false);
  EXPECT_TRUE(local_state_.GetDict(kCluNoCacheSitesPref).empty());
}

TEST_F(CluDevModeTest, EveryPrivateWindowHearsAPrivateChoice) {
  TestProfile incognito;
  int first = 0;
  int second = 0;
  auto one = ObservePrivateDevMode(
      &incognito, base::BindLambdaForTesting([&] { ++first; }));
  auto two = ObservePrivateDevMode(
      &incognito, base::BindLambdaForTesting([&] { ++second; }));
  SetSiteDevMode(&local_state_, &incognito, "a.test", true);
  EXPECT_EQ(first, 1);
  EXPECT_EQ(second, 1);
  SetSiteDevMode(&local_state_, nullptr, "a.test", true);
  EXPECT_EQ(first, 1);
}

}  // namespace
}  // namespace clu
