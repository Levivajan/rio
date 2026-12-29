// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_startup_pref.h"

#include "base/values.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_registry.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/pref_store.h"

namespace clu {

void DefaultToContinueSession(PrefRegistry* registry) {
  const base::Value* registered = nullptr;
  if (!registry ||
      !registry->defaults()->GetValue(prefs::kRestoreOnStartup, &registered)) {
    return;
  }
  registry->SetDefaultPrefValue(
      prefs::kRestoreOnStartup,
      base::Value(SessionStartupPref::kPrefValueLast));
}

void SetRestoreWindows(PrefService* profile_prefs, bool on) {
  if (on) {
    profile_prefs->ClearPref(prefs::kRestoreOnStartup);
  } else {
    profile_prefs->SetInteger(prefs::kRestoreOnStartup,
                              SessionStartupPref::kPrefValueNewTab);
  }
}

}  // namespace clu
