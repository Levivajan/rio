// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_settings_prefs.h"

#include <optional>
#include <string>

#include "base/time/time.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace clu {

void RegisterCluSettingsLocalStatePrefs(PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(kCluSettingsPref);
  registry->RegisterDictionaryPref(kCluSpaceThemesPref);
  registry->RegisterBooleanPref(kCluSidebarHiddenPref, false);
  registry->RegisterBooleanPref(kCluToolbarPref, false);
  registry->RegisterDictionaryPref(kCluImportMapPref);
  registry->RegisterListPref(kCluImportedFromPref);
  registry->RegisterBooleanPref(kCluOnboardingStartedPref, false);
  registry->RegisterDictionaryPref(kCluLiveFoldersPref);
  registry->RegisterDictionaryPref(kCluSettingsWindowOriginPref);
  registry->RegisterStringPref(kCluUpdateDismissedVersionPref, std::string());
  registry->RegisterTimePref(kCluUpdateDismissedAtPref, base::Time());
}

void RegisterCluSettingsProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(kCluAppliedSettingsPref);
}

AppliedChange TakeAppliedChange(PrefService* profile_prefs,
                                std::string_view key,
                                bool on) {
  const std::optional<bool> applied =
      profile_prefs->GetDict(kCluAppliedSettingsPref).FindBool(key);
  if (applied == on) {
    return AppliedChange::kNone;
  }
  ScopedDictPrefUpdate(profile_prefs, kCluAppliedSettingsPref)->Set(key, on);
  return applied ? AppliedChange::kChanged : AppliedChange::kFirst;
}

}  // namespace clu
