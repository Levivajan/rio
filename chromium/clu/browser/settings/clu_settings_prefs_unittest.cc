// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_settings_prefs.h"

#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// Every new window wrote Rio's automatic picture in picture over what
// the user had chosen in the browser's site settings.
TEST(CluSettingsPrefsTest, ASwitchIsAppliedToAProfileOnlyWhenItChanged) {
  TestingPrefServiceSimple prefs;
  RegisterCluSettingsProfilePrefs(prefs.registry());
  EXPECT_EQ(TakeAppliedChange(&prefs, "a", true), AppliedChange::kFirst);
  EXPECT_EQ(TakeAppliedChange(&prefs, "a", true), AppliedChange::kNone);
  EXPECT_EQ(TakeAppliedChange(&prefs, "a", false), AppliedChange::kChanged);
  EXPECT_EQ(TakeAppliedChange(&prefs, "a", false), AppliedChange::kNone);
  EXPECT_EQ(TakeAppliedChange(&prefs, "b", false), AppliedChange::kFirst);
  // A junk record counts as none.
  prefs.SetDict(kCluAppliedSettingsPref, base::DictValue().Set("a", "yes"));
  EXPECT_EQ(TakeAppliedChange(&prefs, "a", true), AppliedChange::kFirst);
}

}  // namespace
}  // namespace clu
