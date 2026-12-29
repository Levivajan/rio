// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_startup_pref.h"

#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

// A relaunch restores the last session only when the profile's
// startup pref says so, so Rio's default has to be Continue where you left off.
namespace clu {
namespace {

// What SessionStartupPref::RegisterProfilePrefs() registers on the Mac: a new tab page.
void RegisterChromiumDefault(PrefRegistrySimple* registry) {
  registry->RegisterIntegerPref(prefs::kRestoreOnStartup,
                                SessionStartupPref::kPrefValueNewTab);
}

TEST(CluStartupPrefTest, DefaultRestoresTheLastSession) {
  TestingPrefServiceSimple service;
  RegisterChromiumDefault(service.registry());
  DefaultToContinueSession(service.registry());
  EXPECT_EQ(service.GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueLast);
  // Still the default, so first run (SessionStartupPref::TypeIsDefault()) keeps Chromium's first-run window.
  EXPECT_TRUE(
      service.FindPreference(prefs::kRestoreOnStartup)->IsDefaultValue());
}

TEST(CluStartupPrefTest, AStoredChoiceWins) {
  TestingPrefServiceSimple service;
  RegisterChromiumDefault(service.registry());
  DefaultToContinueSession(service.registry());
  service.SetInteger(prefs::kRestoreOnStartup,
                     SessionStartupPref::kPrefValueURLs);
  EXPECT_EQ(service.GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueURLs);
  // A managed value wins over both.
  service.SetManagedPref(prefs::kRestoreOnStartup,
                         base::Value(SessionStartupPref::kPrefValueNewTab));
  EXPECT_EQ(service.GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueNewTab);
}

// General's switch.
TEST(CluStartupPrefTest, TheSwitchStartsFreshAndRestoresAgain) {
  TestingPrefServiceSimple service;
  RegisterChromiumDefault(service.registry());
  DefaultToContinueSession(service.registry());
  SetRestoreWindows(&service, false);
  EXPECT_EQ(service.GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueNewTab);
  SetRestoreWindows(&service, true);
  EXPECT_EQ(service.GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueLast);
  EXPECT_TRUE(
      service.FindPreference(prefs::kRestoreOnStartup)->IsDefaultValue());
}

TEST(CluStartupPrefTest, NothingToChangeWhenThePrefIsNotRegistered) {
  TestingPrefServiceSimple service;
  DefaultToContinueSession(service.registry());
  DefaultToContinueSession(nullptr);
  EXPECT_FALSE(service.FindPreference(prefs::kRestoreOnStartup));
}

}  // namespace
}  // namespace clu
