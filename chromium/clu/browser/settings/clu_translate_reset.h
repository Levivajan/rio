// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SETTINGS_CLU_TRANSLATE_RESET_H_
#define CLU_BROWSER_SETTINGS_CLU_TRANSLATE_RESET_H_

class PrefService;

namespace clu {

// Advanced's Reset Translated-site Prompts, for one profile's prefs: the sites marked "Never translate this site"
// and the per-language counts of offers the user accepted, dismissed or ignored, so Chromium's translate bubble
// offers again everywhere. The user's language lists (never and always translate) and the translate switch in
// rio://settings/languages stay.
void ResetTranslatePrompts(PrefService* prefs);

}  // namespace clu

#endif  // CLU_BROWSER_SETTINGS_CLU_TRANSLATE_RESET_H_
