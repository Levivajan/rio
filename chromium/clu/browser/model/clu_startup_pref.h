// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_STARTUP_PREF_H_
#define CLU_BROWSER_MODEL_CLU_STARTUP_PREF_H_

class PrefRegistry;
class PrefService;

namespace clu {

// Rio's default for prefs::kRestoreOnStartup: Continue where you left off (SessionStartupPref::kPrefValueLast), so a
// quit and relaunch brings back every window of every profile open at quit, at its bounds, as a restart does
//. Chromium's default (a new tab page) restores no window and opens one new window
// for the last used profile only. A profile with its own stored choice keeps it. Does nothing when Chromium has not
// registered the pref.
void DefaultToContinueSession(PrefRegistry* registry);

// General ▸ Restore windows from the last session, for one profile: off stores Chromium's new tab page start, on drops
// the stored value, so the default above restores. Existing choices of the profile are not Rio's to drop the first
// time it applies the switch as it ships (on), so the caller skips that case (TakeAppliedChange()).
void SetRestoreWindows(PrefService* profile_prefs, bool on);

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_STARTUP_PREF_H_
