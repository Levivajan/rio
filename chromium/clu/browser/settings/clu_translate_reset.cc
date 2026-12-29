// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_translate_reset.h"

#include "components/prefs/pref_service.h"
#include "components/translate/core/browser/translate_pref_names.h"
#include "components/translate/core/browser/translate_prefs.h"

namespace clu {

void ResetTranslatePrompts(PrefService* prefs) {
  if (!prefs) {
    return;
  }
  for (const char* name : {translate::prefs::kPrefNeverPromptSitesWithTime,
                           translate::TranslatePrefs::kPrefTranslateDeniedCount,
                           translate::TranslatePrefs::kPrefTranslateIgnoredCount,
                           translate::TranslatePrefs::kPrefTranslateAcceptedCount}) {
    // A profile without translate (none in Rio today) has no such pref.
    if (prefs->FindPreference(name)) {
      prefs->ClearPref(name);
    }
  }
}

}  // namespace clu
