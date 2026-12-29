// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SETTINGS_CLU_SETTINGS_REGISTRY_H_
#define CLU_BROWSER_SETTINGS_CLU_SETTINGS_REGISTRY_H_

#include <string_view>
#include <vector>

#include "base/types/expected.h"
#include "base/values.h"

// Clu's settings registry, ported from src/shared/settings.ts: each key
// has a scope, a default and a validator. Reading a key with a missing or invalid stored value gives the default;
// unknown stored keys are ignored and kept. Pure, so clu_unittests covers every key.
//
// Where the values live on Chromium: global keys in Local State (`clu.settings`, CluAppSettings), profile keys in the
// profile (tabs.archiveAfterHours in its clu.db through CluModelService, search.engineId as the profile's
// TemplateURLService default).
namespace clu {

enum class SettingScope { kGlobal, kProfile };

// The keys, by name, so callers never spell them twice.
inline constexpr char kAppearanceModeKey[] = "appearance.mode";
inline constexpr char kOnboardingCompletedAtKey[] = "onboarding.completedAt";
// The app settings window: New features (beta), the Links tab. Custom shortcuts
// are kShortcutsCustomKey in clu/browser/commands/clu_shortcuts.h.
inline constexpr char kAiTidyTabsKey[] = "ai.tidyTabs";
inline constexpr char kAiInstantLinksKey[] = "ai.instantLinks";
inline constexpr char kAiHoverPreviewsKey[] = "ai.hoverPreviews";
inline constexpr char kAiTidyTitlesKey[] = "ai.tidyTitles";
inline constexpr char kAiTidyDownloadsKey[] = "ai.tidyDownloads";
inline constexpr char kAiAskRowKey[] = "ai.askRow";
inline constexpr char kAiAskAssistantKey[] = "ai.askAssistant";
// AI features, Automatically enable future features: a feature added later starts on only while this is on.
inline constexpr char kAiAutoEnableKey[] = "ai.autoEnable";
// New features (beta), the Beta group: each feature's own switch, off by default (a feature does nothing while off).
inline constexpr char kBetaAgentControlKey[] = "beta.agentControl";
// Agents may ask to search the browsing history; each asks for it by itself.
inline constexpr char kBetaAgentHistoryKey[] = "beta.agentHistory";
inline constexpr char kBetaNotchCommandBarKey[] = "beta.notchCommandBar";
inline constexpr char kBetaNotchNowPlayingKey[] = "beta.notchNowPlaying";
inline constexpr char kBetaSpotlightKey[] = "beta.spotlight";
inline constexpr char kBetaFocusFiltersKey[] = "beta.focusFilters";
inline constexpr char kBetaMenuBarExtraKey[] = "beta.menuBarExtra";
inline constexpr char kBetaShortcutsKey[] = "beta.shortcuts";
inline constexpr char kBetaSkillsKey[] = "beta.skills";
inline constexpr char kBetaShareToRioKey[] = "beta.shareToRio";
inline constexpr char kBetaPeekReaderKey[] = "beta.peekReader";
inline constexpr char kBetaLibrarySearchKey[] = "beta.librarySearch";
inline constexpr char kBetaSpacePrivacyKey[] = "beta.spacePrivacy";
inline constexpr char kBetaAskOnPageKey[] = "beta.askOnPage";
// Tidy Tabs' preview card (Cancel and Tidy before anything moves). Held, so it has no row and the broom tidies at once.
inline constexpr char kBetaTidyPreviewKey[] = "beta.tidyPreview";
inline constexpr char kLinksMiniFromOtherAppsKey[] = "links.miniFromOtherApps";
inline constexpr char kLinksPeekOnShiftClickKey[] = "links.peekOnShiftClick";
inline constexpr char kLinksPeekOtherSitesKey[] = "links.peekOtherSites";
inline constexpr char kLastSidebarWidthKey[] = "shell.lastSidebarWidth";
inline constexpr char kArchiveAfterHoursKey[] = "tabs.archiveAfterHours";
inline constexpr char kSearchEngineIdKey[] = "search.engineId";
// Links, Short names: [{name, url}] (src/shared/shortNames.ts), read by the command bar.
inline constexpr char kShortNamesKey[] = "command.shortNames";
// The app icon in the Dock: one of the ids of src/shared/appIcons.ts.
inline constexpr char kAppIconKey[] = "appearance.appIcon";
// General, Warn before quitting: Chromium's own "Hold ⌘Q to quit" (browser.confirm_to_quit) follows it.
inline constexpr char kWarnBeforeQuitKey[] = "general.warnBeforeQuit";
// General, Picture in picture when leaving a tab: a playing video pops out when its tab stops showing.
inline constexpr char kAutoPictureInPictureKey[] = "general.autoPictureInPicture";
// General, When Rio opens: the last session's windows come back, and each starts on a new tab.
inline constexpr char kRestoreWindowsKey[] = "general.restoreWindows";
inline constexpr char kStartOnNewTabKey[] = "general.startOnNewTab";
// General, Automatically update Rio: Sparkle's scheduled checks and silent downloads follow it.
inline constexpr char kAutoUpdateKey[] = "general.autoUpdate";
// Minutes in the background after which a page sleeps; 0 is never.
inline constexpr char kSleepAfterMinutesKey[] = "memory.sleepAfterMinutes";
// Advanced, Ads and trackers: the blocker on every site.
inline constexpr char kBlockingEnabledKey[] = "blocking.enabled";
inline constexpr char kBlockingAdsKey[] = "blocking.ads";
inline constexpr char kBlockingTrackersKey[] = "blocking.trackers";
inline constexpr char kBlockingCookieBannersKey[] = "blocking.cookieBanners";
// My filters: {text, rules, cosmetic} (src/shared/myFilters.ts), null for none.
inline constexpr char kBlockingMyFiltersKey[] = "blocking.myFilters";
// File, Capture with Background: {background, hue, mark} (src/shared/captureFrame.ts).
inline constexpr char kCaptureFrameKey[] = "capture.frame";
// The filter lists the user added: [{url, name, on}] (src/shared/filterLists.ts).
inline constexpr char kBlockingListsKey[] = "blocking.lists";
// Advanced, Enable Site tweaks on websites you visit: off, no page shows a saved tweak (CluSitePage).
inline constexpr char kSiteTweaksEnabledKey[] = "tweaks.enabled";
// Advanced, Show full URL when Toolbar is enabled: read by the frame's URL pill only; off by default.
inline constexpr char kToolbarFullUrlKey[] = "toolbar.fullUrl";
// Extensions menu, Toolbar Icons: "color", "gray" or "letter"; the URL field's pins read it.
inline constexpr char kExtensionIconStyleKey[] = "extensions.iconStyle";
// Advanced, Haptic feedback when reordering tabs: a sidebar drop that moves tabs ticks the trackpad; on by default.
inline constexpr char kReorderHapticKey[] = "tabs.reorderHaptic";
// Advanced, Swipe in the sidebar to switch spaces and open the Library: read by the sidebar only; on by default.
inline constexpr char kSpaceSwipeKey[] = "spaces.swipe";
// Advanced, Haptic feedback when switching spaces: a swipe that sets off toward a space ticks; on by default.
inline constexpr char kSpaceHapticKey[] = "spaces.switchHaptic";
// Advanced, Move the window by the top of a page (CluPageTopDrag); on by default.
inline constexpr char kPageTopDragKey[] = "window.dragByPageTop";
// Advanced, Move the window by the sidebar's empty space: read by the frame's CSS only; on by default.
inline constexpr char kSidebarDragKey[] = "window.dragBySidebar";
// Advanced, Dark websites: while Rio looks dark, pages without a dark design are drawn dark, but for the sites listed.
inline constexpr char kDarkWebsitesKey[] = "pages.darkWebsites";
inline constexpr char kLightSitesKey[] = "pages.lightSites";
// Advanced, Sidebar: a closed folder lists its loaded tabs. The rest are read by the WebUIs only.
inline constexpr char kFolderLoadedTabsKey[] = "folders.loadedTabs";
inline constexpr char kFolderSiteIconsKey[] = "folders.siteIcons";
inline constexpr char kPlayerSidebarKey[] = "player.sidebar";
inline constexpr char kPlayerSpaceColorKey[] = "player.spaceColor";
inline constexpr char kCommandBarRecentKey[] = "commandBar.recentTabs";
inline constexpr char kCommandBarSpaceOnlyKey[] = "commandBar.thisSpaceOnly";
// Reader's look, one for the whole app, and page translation: offering it for pages in
// languages the person doesn't read, and the language to translate into ("" for the first of theirs the Mac has).
inline constexpr char kReaderFontKey[] = "reader.font";
inline constexpr char kReaderSizeKey[] = "reader.size";
inline constexpr char kReaderWidthKey[] = "reader.width";
inline constexpr char kReaderThemeKey[] = "reader.theme";
inline constexpr char kTranslateOfferKey[] = "translate.offer";
inline constexpr char kTranslateTargetKey[] = "translate.target";

struct SettingDef {
  std::string_view key;
  SettingScope scope;
  // True when `value` is valid for the key.
  bool (*validate)(const base::Value& value);
  // The default, as JSON text.
  std::string_view default_json;
  // A beta feature held back from this release until it is polished: Settings shows no
  // row for it and the key reads its default (off) whatever is stored, so nothing of the feature runs.
  bool held = false;
};

// Every registered key, in src/shared/settings.ts order.
const std::vector<SettingDef>& SettingDefs();
// Null for an unknown key.
const SettingDef* FindSetting(std::string_view key);

// The stored value when it is valid for the key, else the default. `stored` may be null (missing). A held key always
// reads its default.
base::Value ReadSetting(const SettingDef& def, const base::Value* stored);
// Every key of `scope` resolved from `stored` (a dict of raw stored values), for settings.global and
// settings.byProfile[id] in state.
base::DictValue ResolveSettings(SettingScope scope,
                                const base::DictValue& stored);

enum class SettingError {
  // Not a registered key: the generated guard lets any 64-char key through.
  kUnknownKey,
  // A global key with a profile scope, or the other way round.
  kWrongScope,
  // Not JSON, or not valid for the key.
  kBadValue,
};
std::string_view SettingErrorMessage(SettingError error);

// settings.set: the value parsed from `value_json` when `key` is registered for that scope and the value is valid.
base::expected<base::Value, SettingError> CheckSetting(
    std::string_view key,
    bool global_scope,
    std::string_view value_json);

// onboarding.completedAt: any stored value counts as completed, junk included (never trap a returning user); only
// absent or null does not.
bool IsOnboardingCompleted(const base::Value* completed_at);
// Setup shows on Chromium's first run, and again on each launch after one that ended before it was finished or skipped
// (`started`). A returning user from before onboarding has neither and never sees it.
bool ShouldShowOnboarding(bool first_run, bool started, const base::Value* completed_at);

}  // namespace clu

#endif  // CLU_BROWSER_SETTINGS_CLU_SETTINGS_REGISTRY_H_
