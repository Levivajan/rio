// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_settings_registry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/json/json_reader.h"
#include "base/no_destructor.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "clu/browser/commands/clu_shortcuts.h"
#include "clu/browser/site/clu_site_key.h"
#include "url/gurl.h"

namespace clu {

namespace {

// The JSON text a settings.set value may hold: the generated guard already capped the string at the payload cap.
constexpr size_t kMaxValueDepth = 16;

bool IsModeValue(const base::Value& v) {
  return v.is_string() &&
         (v.GetString() == "auto" || v.GetString() == "light" ||
          v.GetString() == "dark");
}

bool IsIconStyleValue(const base::Value& v) {
  return v.is_string() &&
         (v.GetString() == "color" || v.GetString() == "gray" ||
          v.GetString() == "letter");
}

// Junk counts as completed, so any stored JSON value is kept as it is.
bool IsAnyValue(const base::Value&) {
  return true;
}

// An integer in [min, max]: 300 and 300.0 both count, 300.5 does not.
bool IsIntIn(const base::Value& v, double min, double max) {
  if (!v.is_int() && !v.is_double()) {
    return false;
  }
  const double d = v.GetDouble();
  return std::isfinite(d) && d == std::trunc(d) && d >= min && d <= max;
}

bool IsSidebarWidth(const base::Value& v) {
  return IsIntIn(v, 164, 500);
}

bool IsBool(const base::Value& v) {
  return v.is_bool();
}

// isMyFilters() of src/shared/myFilters.ts; the text's cap is in UTF-16 units there.
bool IsMyFilters(const base::Value& v) {
  if (v.is_none()) {
    return true;
  }
  const base::DictValue* dict = v.GetIfDict();
  const std::string* text = dict ? dict->FindString("text") : nullptr;
  const base::ListValue* rules = dict ? dict->FindList("rules") : nullptr;
  return text && base::UTF8ToUTF16(*text).size() <= 20000 && rules &&
         rules->size() <= 900 && dict->FindDict("cosmetic") &&
         std::ranges::all_of(
             *rules, [](const base::Value& rule) { return rule.is_dict(); });
}

// isFilterLists() of src/shared/filterLists.ts.
bool IsFilterLists(const base::Value& v) {
  if (!v.is_list() || v.GetList().size() > 40) {
    return false;
  }
  std::set<std::string> urls;
  return std::ranges::all_of(v.GetList(), [&](const base::Value& entry) {
    const base::DictValue* dict = entry.GetIfDict();
    const std::string* url = dict ? dict->FindString("url") : nullptr;
    const std::string* name = dict ? dict->FindString("name") : nullptr;
    if (!url || !name || dict->size() != 3 || !dict->FindBool("on") ||
        name->empty() || !base::IsStringUTF8(*name) ||
        base::UTF8ToUTF16(*name).size() > 80 || url->size() > 2048 ||
        !urls.insert(*url).second) {
      return false;
    }
    const GURL address(*url);
    return address.is_valid() && !address.has_username() &&
           !address.has_password() &&
           (address.SchemeIs("https") ||
            (address.SchemeIs("http") && (address.host() == "localhost" ||
                                          address.host() == "127.0.0.1")));
  });
}

// isLightSites() of src/shared/darkPages.ts.
bool IsLightSites(const base::Value& v) {
  if (!v.is_list() || v.GetList().size() > 200) {
    return false;
  }
  std::set<std::string> sites;
  return std::ranges::all_of(v.GetList(), [&](const base::Value& site) {
    return site.is_string() && site.GetString().size() <= 253 &&
           IsSiteKey(site.GetString()) && sites.insert(site.GetString()).second;
  });
}

// isCaptureLook() of src/shared/captureFrame.ts.
bool IsCaptureLook(const base::Value& v) {
  const base::DictValue* dict = v.GetIfDict();
  const std::string* background =
      dict ? dict->FindString("background") : nullptr;
  const base::Value* hue = dict ? dict->Find("hue") : nullptr;
  return background && hue && dict->size() == 3 &&
         (*background == "site" || *background == "color" ||
          *background == "wallpaper") &&
         IsIntIn(*hue, 0, 359) && dict->FindBool("mark");
}

// isShortNames() of src/shared/shortNames.ts.
bool IsShortNames(const base::Value& v) {
  if (!v.is_list() || v.GetList().size() > 100) {
    return false;
  }
  std::set<std::string> names;
  return std::ranges::all_of(v.GetList(), [&](const base::Value& entry) {
    const base::DictValue* dict = entry.GetIfDict();
    const std::string* name = dict ? dict->FindString("name") : nullptr;
    const std::string* url = dict ? dict->FindString("url") : nullptr;
    if (!name || !url || dict->size() != 2 || name->empty() ||
        !base::IsStringUTF8(*name) || base::UTF8ToUTF16(*name).size() > 24 ||
        url->size() > 2048 * 3 || !names.insert(*name).second ||
        std::ranges::any_of(*name, [](char c) {
          return base::IsAsciiWhitespace(c) || base::IsAsciiControl(c) ||
                 base::IsAsciiUpper(c);
        })) {
      return false;
    }
    const GURL address(*url);
    return address.is_valid() && address.SchemeIsHTTPOrHTTPS();
  });
}

bool IsAssistant(const base::Value& v) {
  return v.is_string() && (v.GetString() == "chatgpt" ||
                           v.GetString() == "claude" || v.GetString() == "grok");
}

bool IsShortcutsPriority(const base::Value& v) {
  return v.is_string() &&
         (v.GetString() == "page" || v.GetString() == "browser");
}

bool IsArchiveAfter(const base::Value& v) {
  if (!IsIntIn(v, -1, 720)) {
    return false;
  }
  const double d = v.GetDouble();
  // -1 is never (kArchiveNever in clu_archive_rules.h).
  return d == 12 || d == 24 || d == 168 || d == 720 || d == -1;
}

// The choices of Settings, Advanced, "Put unused tabs to sleep"; 0 is never.
bool IsSleepAfter(const base::Value& v) {
  if (!IsIntIn(v, 0, 240)) {
    return false;
  }
  const double d = v.GetDouble();
  return d == 0 || d == 30 || d == 60 || d == 120 || d == 240;
}

bool IsEngineId(const base::Value& v) {
  if (!v.is_string()) {
    return false;
  }
  const std::string& s = v.GetString();
  // Another engine of the profile, by its id in Chromium's list (EngineSettingId in clu_command_bar.cc).
  return s == "google" || s == "duckduckgo" || s == "bing" || s == "brave" ||
         s == "ecosia" || base::Uuid::ParseLowercase(s).is_valid();
}

// src/shared/appIcons.ts: the default first, then the six alternates.
bool IsAppIcon(const base::Value& v) {
  if (!v.is_string()) {
    return false;
  }
  const std::string& s = v.GetString();
  return s == "flatWarm" || s == "airySun" || s == "ocean" ||
         s == "flatBlue" || s == "sunset" || s == "warm" || s == "dusk";
}

// src/shared/reading.ts.
bool IsReaderFont(const base::Value& v) {
  return v.is_string() && (v.GetString() == "serif" ||
                           v.GetString() == "sans" || v.GetString() == "mono");
}

bool IsReaderSize(const base::Value& v) {
  return IsIntIn(v, 14, 32) &&
         std::ranges::contains(std::array{14, 16, 18, 20, 22, 25, 28, 32},
                               static_cast<int>(v.GetDouble()));
}

bool IsReaderWidth(const base::Value& v) {
  return v.is_string() &&
         (v.GetString() == "narrow" || v.GetString() == "medium" ||
          v.GetString() == "wide");
}

bool IsReaderTheme(const base::Value& v) {
  return v.is_string() &&
         (v.GetString() == "auto" || v.GetString() == "light" ||
          v.GetString() == "sepia" || v.GetString() == "dark");
}

// '' or a language tag as macOS names it: "fr", "zh-TW".
bool IsTranslateTarget(const base::Value& v) {
  if (!v.is_string() || v.GetString().size() > 24) {
    return false;
  }
  if (v.GetString().empty()) {
    return true;
  }
  const std::vector<std::string_view> parts = base::SplitStringPiece(
      v.GetString(), "-", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  if (parts.size() > 4 || parts[0].size() < 2 || parts[0].size() > 3 ||
      !std::ranges::all_of(parts[0], &base::IsAsciiLower<char>)) {
    return false;
  }
  return std::ranges::all_of(
      parts.begin() + 1, parts.end(), [](std::string_view part) {
        return part.size() >= 2 && part.size() <= 8 &&
               std::ranges::all_of(part, &base::IsAsciiAlphaNumeric<char>);
      });
}

base::Value ParseDefault(std::string_view json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  CHECK(value) << json;
  return std::move(*value);
}

}  // namespace

const std::vector<SettingDef>& SettingDefs() {
  static const base::NoDestructor<std::vector<SettingDef>> defs(
      std::vector<SettingDef>{
          {kAppearanceModeKey, SettingScope::kGlobal, &IsModeValue, "\"auto\""},
          {kOnboardingCompletedAtKey, SettingScope::kGlobal, &IsAnyValue,
           "null"},
          {kAiTidyTabsKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAiInstantLinksKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAiHoverPreviewsKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAiTidyTitlesKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAiTidyDownloadsKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAiAskRowKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAiAskAssistantKey, SettingScope::kGlobal, &IsAssistant,
           "\"chatgpt\""},
          {kBetaAgentControlKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaAgentHistoryKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaNotchCommandBarKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaNotchNowPlayingKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kBetaSpotlightKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kBetaFocusFiltersKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kBetaMenuBarExtraKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaShortcutsKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaSkillsKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kBetaShareToRioKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaPeekReaderKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaLibrarySearchKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBetaSpacePrivacyKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kBetaAskOnPageKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kBetaTidyPreviewKey, SettingScope::kGlobal, &IsBool, "false",
           /*held=*/true},
          {kAiAutoEnableKey, SettingScope::kGlobal, &IsBool, "true"},
          {kLinksMiniFromOtherAppsKey, SettingScope::kGlobal, &IsBool, "true"},
          {kLinksPeekOnShiftClickKey, SettingScope::kGlobal, &IsBool, "true"},
          {kLinksPeekOtherSitesKey, SettingScope::kGlobal, &IsBool, "true"},
          {kShortcutsCustomKey, SettingScope::kGlobal, &IsValidCustomShortcuts,
           "{}"},
          {kShortcutsPriorityKey, SettingScope::kGlobal, &IsShortcutsPriority,
           "\"page\""},
          {kLastSidebarWidthKey, SettingScope::kGlobal, &IsSidebarWidth,
           "214"},
          {kArchiveAfterHoursKey, SettingScope::kProfile, &IsArchiveAfter,
           "12"},
          {kSearchEngineIdKey, SettingScope::kProfile, &IsEngineId,
           "\"google\""},
          {kShortNamesKey, SettingScope::kGlobal, &IsShortNames, "[]"},
          {kAppIconKey, SettingScope::kGlobal, &IsAppIcon, "\"flatWarm\""},
          {kReaderFontKey, SettingScope::kGlobal, &IsReaderFont, "\"serif\""},
          {kReaderSizeKey, SettingScope::kGlobal, &IsReaderSize, "18"},
          {kReaderWidthKey, SettingScope::kGlobal, &IsReaderWidth,
           "\"medium\""},
          {kReaderThemeKey, SettingScope::kGlobal, &IsReaderTheme, "\"auto\""},
          {kTranslateOfferKey, SettingScope::kGlobal, &IsBool, "true"},
          {kTranslateTargetKey, SettingScope::kGlobal, &IsTranslateTarget,
           "\"\""},
          {kWarnBeforeQuitKey, SettingScope::kGlobal, &IsBool, "true"},
          {kRestoreWindowsKey, SettingScope::kGlobal, &IsBool, "true"},
          {kStartOnNewTabKey, SettingScope::kGlobal, &IsBool, "false"},
          {kAutoPictureInPictureKey, SettingScope::kGlobal, &IsBool, "true"},
          {kAutoUpdateKey, SettingScope::kGlobal, &IsBool, "true"},
          {kSleepAfterMinutesKey, SettingScope::kGlobal, &IsSleepAfter, "30"},
          {kBlockingEnabledKey, SettingScope::kGlobal, &IsBool, "true"},
          {kBlockingAdsKey, SettingScope::kGlobal, &IsBool, "true"},
          {kBlockingTrackersKey, SettingScope::kGlobal, &IsBool, "true"},
          {kBlockingCookieBannersKey, SettingScope::kGlobal, &IsBool, "false"},
          {kBlockingMyFiltersKey, SettingScope::kGlobal, &IsMyFilters, "null"},
          {kBlockingListsKey, SettingScope::kGlobal, &IsFilterLists, "[]"},
          {kSiteTweaksEnabledKey, SettingScope::kGlobal, &IsBool, "true"},
          {kToolbarFullUrlKey, SettingScope::kGlobal, &IsBool, "false"},
          {kReorderHapticKey, SettingScope::kGlobal, &IsBool, "true"},
          {kCaptureFrameKey, SettingScope::kGlobal, &IsCaptureLook,
           R"({"background":"site","hue":225,"mark":false})"},
          {kExtensionIconStyleKey, SettingScope::kGlobal, &IsIconStyleValue,
           "\"color\""},
          {kSpaceSwipeKey, SettingScope::kGlobal, &IsBool, "true"},
          {kSpaceHapticKey, SettingScope::kGlobal, &IsBool, "true"},
          {kPageTopDragKey, SettingScope::kGlobal, &IsBool, "true"},
          {kSidebarDragKey, SettingScope::kGlobal, &IsBool, "true"},
          {kDarkWebsitesKey, SettingScope::kGlobal, &IsBool, "false"},
          {kLightSitesKey, SettingScope::kGlobal, &IsLightSites, "[]"},
          {kFolderLoadedTabsKey, SettingScope::kGlobal, &IsBool, "false"},
          {kFolderSiteIconsKey, SettingScope::kGlobal, &IsBool, "false"},
          {kPlayerSidebarKey, SettingScope::kGlobal, &IsBool, "true"},
          {kPlayerSpaceColorKey, SettingScope::kGlobal, &IsBool, "false"},
          {kCommandBarRecentKey, SettingScope::kGlobal, &IsBool, "true"},
          {kCommandBarSpaceOnlyKey, SettingScope::kGlobal, &IsBool, "false"},
      });
  return *defs;
}

const SettingDef* FindSetting(std::string_view key) {
  for (const SettingDef& def : SettingDefs()) {
    if (def.key == key) {
      return &def;
    }
  }
  return nullptr;
}

base::Value ReadSetting(const SettingDef& def, const base::Value* stored) {
  if (stored && !def.held && def.validate(*stored)) {
    return stored->Clone();
  }
  return ParseDefault(def.default_json);
}

base::DictValue ResolveSettings(SettingScope scope,
                                const base::DictValue& stored) {
  base::DictValue out;
  for (const SettingDef& def : SettingDefs()) {
    if (def.scope == scope) {
      out.Set(def.key, ReadSetting(def, stored.Find(def.key)));
    }
  }
  return out;
}

std::string_view SettingErrorMessage(SettingError error) {
  switch (error) {
    case SettingError::kUnknownKey:
      return "unknown setting";
    case SettingError::kWrongScope:
      return "wrong scope for this setting";
    case SettingError::kBadValue:
      return "invalid value for this setting";
  }
}

base::expected<base::Value, SettingError> CheckSetting(
    std::string_view key,
    bool global_scope,
    std::string_view value_json) {
  const SettingDef* def = FindSetting(key);
  if (!def) {
    return base::unexpected(SettingError::kUnknownKey);
  }
  if ((def->scope == SettingScope::kGlobal) != global_scope) {
    return base::unexpected(SettingError::kWrongScope);
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(value_json, base::JSON_PARSE_RFC, kMaxValueDepth);
  if (!value || !def->validate(*value)) {
    return base::unexpected(SettingError::kBadValue);
  }
  return std::move(*value);
}

bool IsOnboardingCompleted(const base::Value* completed_at) {
  return completed_at && !completed_at->is_none();
}

bool ShouldShowOnboarding(bool first_run, bool started, const base::Value* completed_at) {
  return (first_run || started) && !IsOnboardingCompleted(completed_at);
}

}  // namespace clu
