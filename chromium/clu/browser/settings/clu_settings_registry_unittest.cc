// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_settings_registry.h"

#include <iterator>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

// The settings rules: invalid stored values read as the default, unknown keys and wrong scopes are refused, and
// global and profile keys stay apart.
namespace clu {
namespace {

base::Value Json(std::string_view text) {
  return base::JSONReader::Read(text, base::JSON_PARSE_RFC).value();
}

std::string Text(const base::Value& value) {
  return base::WriteJson(value).value_or("?");
}

TEST(CluSettingsRegistryTest, EveryKeyOfTheSharedRegistryIsHereWithItsScope) {
  ASSERT_EQ(SettingDefs().size(), 70u);
  EXPECT_EQ(FindSetting("appearance.mode")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("onboarding.completedAt")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("shell.lastSidebarWidth")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("tabs.archiveAfterHours")->scope, SettingScope::kProfile);
  EXPECT_EQ(FindSetting("search.engineId")->scope, SettingScope::kProfile);
  EXPECT_EQ(FindSetting("appearance.appIcon")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("beta.agentControl")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("beta.agentHistory")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("beta.askOnPage")->scope, SettingScope::kGlobal);
  EXPECT_EQ(FindSetting("unknown.key"), nullptr);
}

TEST(CluSettingsRegistryTest, InvalidStoredValuesResolveToDefaults) {
  const base::DictValue stored =
      Json(R"({"appearance.mode":"purple","shell.lastSidebarWidth":9000,
               "onboarding.completedAt":null,"some.other":1})")
          .TakeDict();
  const base::DictValue global = ResolveSettings(SettingScope::kGlobal, stored);
  EXPECT_EQ(Text(*global.Find("appearance.mode")), "\"auto\"");
  EXPECT_EQ(Text(*global.Find("onboarding.completedAt")), "null");
  EXPECT_EQ(Text(*global.Find("shell.lastSidebarWidth")), "214");
  EXPECT_FALSE(global.Find("some.other"));
  EXPECT_EQ(Text(*global.Find("appearance.appIcon")), "\"flatWarm\"");
  const base::DictValue junk_profile =
      Json(R"({"tabs.archiveAfterHours":13,"search.engineId":7})").TakeDict();
  EXPECT_EQ(Text(base::Value(ResolveSettings(SettingScope::kProfile, junk_profile))),
            R"({"search.engineId":"google","tabs.archiveAfterHours":12})");
  // Missing values read as the default too.
  EXPECT_EQ(Text(ReadSetting(*FindSetting("appearance.mode"), nullptr)), "\"auto\"");
}

// The AI features, the Links switches and custom shortcuts.
TEST(CluSettingsRegistryTest, TheAppSettingsWindowKeysAreGlobalWithTheirDefaults) {
  const base::DictValue none;
  const base::DictValue global = ResolveSettings(SettingScope::kGlobal, none);
  for (const char* key :
       {"ai.tidyTabs", "ai.instantLinks", "ai.hoverPreviews", "ai.tidyTitles",
        "ai.tidyDownloads", "ai.askRow", "ai.autoEnable", "links.miniFromOtherApps",
        "links.peekOnShiftClick", "links.peekOtherSites",
        "general.warnBeforeQuit", "general.autoPictureInPicture",
        "general.restoreWindows", "blocking.enabled", "blocking.ads",
        "blocking.trackers",
        "general.autoUpdate", "tweaks.enabled", "tabs.reorderHaptic",
        "spaces.swipe", "spaces.switchHaptic", "window.dragByPageTop",
        "window.dragBySidebar", "player.sidebar", "commandBar.recentTabs"}) {
    ASSERT_TRUE(FindSetting(key)) << key;
    EXPECT_EQ(FindSetting(key)->scope, SettingScope::kGlobal) << key;
    EXPECT_EQ(global.FindBool(key), true) << key;
    EXPECT_TRUE(CheckSetting(key, true, "false").has_value()) << key;
    EXPECT_FALSE(CheckSetting(key, true, "1").has_value()) << key;
    EXPECT_FALSE(CheckSetting(key, false, "true").has_value()) << key;
  }
  EXPECT_EQ(global.FindBool("general.startOnNewTab"), false);
  EXPECT_EQ(global.FindBool("blocking.cookieBanners"), false);
  for (const char* key : {"pages.darkWebsites", "folders.loadedTabs", "folders.siteIcons", "player.spaceColor",
                          "commandBar.thisSpaceOnly"}) {
    EXPECT_EQ(global.FindBool(key), false) << key;
    EXPECT_TRUE(CheckSetting(key, true, "true").has_value()) << key;
  }
  EXPECT_TRUE(global.FindList("pages.lightSites")->empty());
  EXPECT_TRUE(CheckSetting("pages.lightSites", true, R"(["a.example","b.example"])").has_value());
  for (const char* junk : {"null", "[1]", R"(["a.example","a.example"])", R"(["www.a.example"])", R"(["A.example"])",
                           R"(["https://a.example"])", R"([""])"}) {
    EXPECT_FALSE(CheckSetting("pages.lightSites", true, junk).has_value()) << junk;
  }
  EXPECT_EQ(global.FindInt("memory.sleepAfterMinutes"), 30);
  EXPECT_TRUE(CheckSetting("general.startOnNewTab", true, "true").has_value());
  EXPECT_EQ(global.FindBool("toolbar.fullUrl"), false);
  EXPECT_EQ(*global.FindString("extensions.iconStyle"), "color");
  EXPECT_TRUE(
      CheckSetting("extensions.iconStyle", true, "\"gray\"").has_value());
  EXPECT_FALSE(
      CheckSetting("extensions.iconStyle", true, "\"neon\"").has_value());
  EXPECT_EQ(FindSetting("toolbar.fullUrl")->scope, SettingScope::kGlobal);
  EXPECT_TRUE(CheckSetting("toolbar.fullUrl", true, "true").has_value());
  EXPECT_FALSE(CheckSetting("toolbar.fullUrl", true, "\"yes\"").has_value());
  EXPECT_EQ(*global.FindString("ai.askAssistant"), "chatgpt");
  EXPECT_TRUE(CheckSetting("ai.askAssistant", true, "\"grok\"").has_value());
  EXPECT_FALSE(CheckSetting("ai.askAssistant", true, "\"bard\"").has_value());
  EXPECT_EQ(Text(*global.Find("shortcuts.custom")), "{}");
  // Who gets a key first, the page unless the user gives Rio the keys.
  EXPECT_EQ(*global.FindString("shortcuts.priority"), "page");
  EXPECT_EQ(FindSetting("shortcuts.priority")->scope, SettingScope::kGlobal);
  EXPECT_TRUE(CheckSetting("shortcuts.priority", true, "\"browser\"").has_value());
  EXPECT_FALSE(CheckSetting("shortcuts.priority", true, "\"rio\"").has_value());
  EXPECT_FALSE(CheckSetting("shortcuts.priority", true, "true").has_value());
  EXPECT_TRUE(CheckSetting("shortcuts.custom", true,
                           R"({"tabs.close":"Cmd+E","history.open":null})")
                  .has_value());
  EXPECT_FALSE(
      CheckSetting("shortcuts.custom", true, R"({"tabs.close":"Cmd+Q"})")
          .has_value());
  // Junk stored reads as no custom keys.
  const base::DictValue junk =
      Json(R"({"shortcuts.custom":["Cmd+K"],"ai.askRow":"yes"})").TakeDict();
  const base::DictValue read = ResolveSettings(SettingScope::kGlobal, junk);
  EXPECT_EQ(Text(*read.Find("shortcuts.custom")), "{}");
  EXPECT_EQ(read.FindBool("ai.askRow"), true);
}

// Reader's look and page translation, the values of src/shared/reading.ts.
TEST(CluSettingsRegistryTest, ReaderAndTranslationKeys) {
  const base::DictValue none;
  const base::DictValue global = ResolveSettings(SettingScope::kGlobal, none);
  EXPECT_EQ(*global.FindString("reader.font"), "serif");
  EXPECT_EQ(global.FindInt("reader.size"), 18);
  EXPECT_EQ(*global.FindString("reader.width"), "medium");
  EXPECT_EQ(*global.FindString("reader.theme"), "auto");
  EXPECT_EQ(global.FindBool("translate.offer"), true);
  EXPECT_EQ(*global.FindString("translate.target"), "");
  const auto ok = [](const char* key, const char* json) {
    return CheckSetting(key, true, json).has_value();
  };
  EXPECT_TRUE(ok("reader.font", "\"mono\""));
  EXPECT_FALSE(ok("reader.font", "\"Papyrus\""));
  EXPECT_TRUE(ok("reader.size", "25"));
  EXPECT_FALSE(ok("reader.size", "19"));
  EXPECT_FALSE(ok("reader.size", "\"18\""));
  EXPECT_FALSE(ok("reader.size", "1e9"));
  EXPECT_TRUE(ok("reader.width", "\"wide\""));
  EXPECT_FALSE(ok("reader.width", "\"\""));
  EXPECT_TRUE(ok("reader.theme", "\"sepia\""));
  EXPECT_FALSE(ok("reader.theme", "\"url(x)\""));
  EXPECT_TRUE(ok("translate.target", "\"\""));
  EXPECT_TRUE(ok("translate.target", "\"fr\""));
  EXPECT_TRUE(ok("translate.target", "\"zh-TW\""));
  for (const char* junk : {"\"english\"", "\"FR\"", "\"zh-\"", "\"fr--CA\"",
                           "\"fr; rm\"", "3", "null"}) {
    EXPECT_FALSE(ok("translate.target", junk)) << junk;
  }
}

// The Beta group's 13 switches are global and off by default.
TEST(CluSettingsRegistryTest, TheBetaKeysAreGlobalAndOffByDefault) {
  const base::DictValue none;
  const base::DictValue global = ResolveSettings(SettingScope::kGlobal, none);
  for (const char* key :
       {kBetaAgentControlKey, kBetaNotchCommandBarKey, kBetaNotchNowPlayingKey,
        kBetaSpotlightKey, kBetaFocusFiltersKey, kBetaMenuBarExtraKey,
        kBetaShortcutsKey, kBetaSkillsKey, kBetaShareToRioKey,
        kBetaPeekReaderKey, kBetaLibrarySearchKey, kBetaSpacePrivacyKey,
        kBetaAskOnPageKey}) {
    ASSERT_TRUE(FindSetting(key)) << key;
    EXPECT_EQ(FindSetting(key)->scope, SettingScope::kGlobal) << key;
    EXPECT_EQ(global.FindBool(key), false) << key;
    EXPECT_TRUE(CheckSetting(key, true, "true").has_value()) << key;
    EXPECT_FALSE(CheckSetting(key, true, "\"on\"").has_value()) << key;
    EXPECT_FALSE(CheckSetting(key, false, "true").has_value()) << key;
  }
  EXPECT_EQ(std::string_view(kBetaShareToRioKey), "beta.shareToRio");
  // Junk stored reads as off; a stored true is kept.
  const base::DictValue stored =
      Json(R"({"beta.menuBarExtra":"yes","beta.librarySearch":true})")
          .TakeDict();
  const base::DictValue read = ResolveSettings(SettingScope::kGlobal, stored);
  EXPECT_EQ(read.FindBool("beta.menuBarExtra"), false);
  EXPECT_EQ(read.FindBool("beta.librarySearch"), true);
}

// Seven beta features ship off by default and turn on when stored on.
TEST(CluSettingsRegistryTest, EachShippedBetaKeyDefaultsOffAndTurnsOn) {
  for (const char* key :
       {kBetaAgentControlKey, kBetaNotchCommandBarKey, kBetaMenuBarExtraKey,
        kBetaShortcutsKey, kBetaShareToRioKey, kBetaPeekReaderKey,
        kBetaLibrarySearchKey}) {
    const SettingDef* def = FindSetting(key);
    ASSERT_TRUE(def) << key;
    EXPECT_FALSE(def->held) << key;
    EXPECT_EQ(ReadSetting(*def, nullptr), base::Value(false)) << key;
    const base::Value on(true);
    EXPECT_EQ(ReadSetting(*def, &on), base::Value(true)) << key;
    base::DictValue stored;
    stored.Set(key, true);
    EXPECT_EQ(ResolveSettings(SettingScope::kGlobal, stored).FindBool(key),
              true)
        << key;
  }
}

// A held feature has no row in Settings (its def is held, which the beta pane skips)
// and its key reads off whatever is stored, so nothing of the feature runs.
TEST(CluSettingsRegistryTest, EachHeldBetaKeyReadsOffAndHasNoRow) {
  const char* const held_keys[] = {
      kBetaNotchNowPlayingKey, kBetaSpotlightKey,   kBetaFocusFiltersKey,
      kBetaSpacePrivacyKey,    kBetaSkillsKey,      kBetaAskOnPageKey,
      kBetaTidyPreviewKey};
  base::DictValue stored;
  for (const char* key : held_keys) {
    stored.Set(key, true);
  }
  const base::DictValue read = ResolveSettings(SettingScope::kGlobal, stored);
  for (const char* key : held_keys) {
    const SettingDef* def = FindSetting(key);
    ASSERT_TRUE(def) << key;
    EXPECT_TRUE(def->held) << key;
    EXPECT_EQ(def->scope, SettingScope::kGlobal) << key;
    const base::Value on(true);
    EXPECT_EQ(ReadSetting(*def, &on), base::Value(false)) << key;
    EXPECT_EQ(read.FindBool(key), false) << key;
  }
  // Only those seven are held.
  size_t held = 0;
  for (const SettingDef& def : SettingDefs()) {
    held += def.held ? 1 : 0;
  }
  EXPECT_EQ(held, std::size(held_keys));
}

TEST(CluSettingsRegistryTest, ValidStoredValuesAreKept) {
  const base::DictValue stored =
      Json(R"({"appearance.mode":"dark","shell.lastSidebarWidth":300.0,
               "onboarding.completedAt":"2026-11-08T01:00:00.000Z"})")
          .TakeDict();
  const base::DictValue global = ResolveSettings(SettingScope::kGlobal, stored);
  EXPECT_EQ(*global.FindString("appearance.mode"), "dark");
  EXPECT_EQ(global.FindDouble("shell.lastSidebarWidth"), 300);
  EXPECT_EQ(*global.FindString("onboarding.completedAt"),
            "2026-11-08T01:00:00.000Z");
}

TEST(CluSettingsRegistryTest, SetRefusesUnknownKeysWrongScopesAndBadValues) {
  EXPECT_EQ(CheckSetting("nope", true, "1").error(), SettingError::kUnknownKey);
  // A profile key with the global scope, and a global key with a profile id.
  EXPECT_EQ(CheckSetting("tabs.archiveAfterHours", true, "24").error(),
            SettingError::kWrongScope);
  EXPECT_EQ(CheckSetting("appearance.mode", false, "\"dark\"").error(),
            SettingError::kWrongScope);
  for (const char* junk : {"\"purple\"", "1", "null", "{", "", "[\"dark\"]"}) {
    EXPECT_EQ(CheckSetting("appearance.mode", true, junk).error(),
              SettingError::kBadValue)
        << junk;
  }
  for (const char* junk : {"163", "501", "260.5", "\"260\"", "1e400"}) {
    EXPECT_EQ(CheckSetting("shell.lastSidebarWidth", true, junk).error(),
              SettingError::kBadValue)
        << junk;
  }
  for (const char* junk : {"13", "0", "-12", "\"12\"", "true"}) {
    EXPECT_EQ(CheckSetting("tabs.archiveAfterHours", false, junk).error(),
              SettingError::kBadValue)
        << junk;
  }
  EXPECT_EQ(CheckSetting("search.engineId", false, "\"yahoo\"").error(),
            SettingError::kBadValue);
  // Deeply nested JSON is refused before any validator runs.
  std::string deep;
  for (int i = 0; i < 64; ++i) {
    deep += "[";
  }
  for (int i = 0; i < 64; ++i) {
    deep += "]";
  }
  EXPECT_EQ(CheckSetting("onboarding.completedAt", true, deep).error(),
            SettingError::kBadValue);
}

TEST(CluSettingsRegistryTest, SetAcceptsValidValues) {
  EXPECT_EQ(Text(CheckSetting("appearance.mode", true, "\"light\"").value()),
            "\"light\"");
  EXPECT_EQ(Text(CheckSetting("shell.lastSidebarWidth", true, "420").value()),
            "420");
  for (const char* minutes : {"0", "30", "60", "120", "240"}) {
    EXPECT_TRUE(
        CheckSetting("memory.sleepAfterMinutes", true, minutes).has_value())
        << minutes;
  }
  for (const char* junk : {"-1", "15", "31", "241", "true", "\"30\"", "null"}) {
    EXPECT_FALSE(
        CheckSetting("memory.sleepAfterMinutes", true, junk).has_value())
        << junk;
  }
  EXPECT_EQ(Text(CheckSetting("tabs.archiveAfterHours", false, "168").value()),
            "168");
  EXPECT_EQ(Text(CheckSetting("tabs.archiveAfterHours", false, "-1").value()),
            "-1");
  EXPECT_TRUE(CheckSetting("search.engineId", false, "\"duckduckgo\"").has_value());
  // An engine Rio has no name for goes by its id in Chromium's list, a lowercase UUID.
  EXPECT_TRUE(CheckSetting("search.engineId", false,
                           "\"00000000-0000-4000-8000-0000000000ab\"")
                  .has_value());
  EXPECT_FALSE(CheckSetting("search.engineId", false,
                            "\"00000000-0000-4000-8000-0000000000AB\"")
                   .has_value());
  EXPECT_TRUE(CheckSetting("onboarding.completedAt", true, "{\"any\":[1]}").has_value());
}

// Flat warm (flatWarm) unless a valid alternate is stored; ids are case-sensitive. A Sunset
// stored before Flat warm became the default stays Sunset.
TEST(CluSettingsRegistryTest, AppIconDefaultsToFlatWarmAndTakesTheSevenIds) {
  const SettingDef& def = *FindSetting("appearance.appIcon");
  EXPECT_EQ(Text(ReadSetting(def, nullptr)), "\"flatWarm\"");
  const base::Value sunset = Json("\"airySun\"");
  EXPECT_EQ(Text(ReadSetting(def, &sunset)), "\"airySun\"");
  for (const char* junk : {"\"Ocean\"", "\"neon\"", "\"\"", "7", "null", "[\"dusk\"]", "{\"id\":\"dusk\"}"}) {
    const base::Value stored = Json(junk);
    EXPECT_EQ(Text(ReadSetting(def, &stored)), "\"flatWarm\"") << junk;
    EXPECT_EQ(CheckSetting("appearance.appIcon", true, junk).error(), SettingError::kBadValue) << junk;
  }
  for (const char* id : {"flatWarm", "airySun", "ocean", "flatBlue", "sunset", "warm", "dusk"}) {
    const std::string json = std::string("\"") + id + "\"";
    EXPECT_EQ(Text(CheckSetting("appearance.appIcon", true, json).value()), json);
  }
  EXPECT_EQ(CheckSetting("appearance.appIcon", false, "\"dusk\"").error(), SettingError::kWrongScope);
}

TEST(CluSettingsRegistryTest, OnboardingCountsAnyStoredValueAsCompleted) {
  EXPECT_FALSE(IsOnboardingCompleted(nullptr));
  const base::Value null_value;
  EXPECT_FALSE(IsOnboardingCompleted(&null_value));
  for (const char* stored : {"\"2026-11-08T01:00:00.000Z\"", "\"junk\"", "0", "false", "{}", "[]"}) {
    const base::Value value = Json(stored);
    EXPECT_TRUE(IsOnboardingCompleted(&value)) << stored;
  }
}

TEST(CluSettingsRegistryTest, OnboardingComesBackUntilItIsFinished) {
  const base::Value done = Json("\"2026-11-08T01:00:00.000Z\"");
  EXPECT_TRUE(ShouldShowOnboarding(/*first_run=*/true, /*started=*/false, nullptr));
  // The launch after a quit halfway: Chromium's first run is over.
  EXPECT_TRUE(ShouldShowOnboarding(false, true, nullptr));
  EXPECT_FALSE(ShouldShowOnboarding(false, true, &done));
  EXPECT_FALSE(ShouldShowOnboarding(true, true, &done));
  // A returning user from before onboarding.
  EXPECT_FALSE(ShouldShowOnboarding(false, false, nullptr));
}

// src/shared/shortNames.test.ts has the same cases.
TEST(CluSettingsRegistryTest, ShortNamesAreWordsWithWebAddresses) {
  const SettingDef* def = FindSetting(kShortNamesKey);
  ASSERT_TRUE(def);
  auto valid = [&](std::string_view json) {
    return def->validate(Json(json));
  };
  EXPECT_TRUE(valid("[]"));
  EXPECT_TRUE(valid(R"([{"name": "gh", "url": "https://github.com/"}])"));
  for (std::string_view junk :
       {"null", "{}", R"(["gh"])", R"([{"name": "gh"}])",
        R"([{"name": "GH", "url": "https://github.com/"}])",
        R"([{"name": "a b", "url": "https://github.com/"}])",
        R"([{"name": "gh", "url": "javascript:alert"}])",
        R"([{"name": "gh", "url": "https://a.test/", "more": 1}])",
        R"([{"name": "gh", "url": "https://a.test/"},
            {"name": "gh", "url": "https://b.test/"}])"}) {
    EXPECT_FALSE(valid(junk)) << junk;
  }
}

// src/shared/captureFrame.test.ts has the same cases.
TEST(CluSettingsRegistryTest, CaptureFrameIsOneOfItsChoices) {
  EXPECT_TRUE(
      CheckSetting("capture.frame", true,
                   R"({"background":"wallpaper","hue":0,"mark":true})")
          .has_value());
  EXPECT_EQ(*ReadSetting(*FindSetting("capture.frame"), nullptr)
                 .GetDict()
                 .FindString("background"),
            "site");
  for (const char* junk :
       {"7", "{}", R"({"background":"site","hue":360,"mark":true})",
        R"({"background":"site","hue":1.5,"mark":true})",
        R"({"background":"x","hue":0,"mark":true})",
        R"({"background":"site","hue":0,"mark":1})",
        R"({"background":"site","hue":0,"mark":true,"more":1})"}) {
    EXPECT_FALSE(CheckSetting("capture.frame", true, junk).has_value())
        << junk;
  }
}

// src/shared/filterLists.test.ts has the same cases.
TEST(CluSettingsRegistryTest, FilterListsAreOnePerSecureAddress) {
  EXPECT_EQ(Text(ReadSetting(*FindSetting("blocking.lists"), nullptr)), "[]");
  EXPECT_TRUE(
      CheckSetting(
          "blocking.lists", true,
          R"([{"url":"https://lists.example/a.txt","name":"A","on":true},
              {"url":"http://127.0.0.1:8000/b.txt","name":"B","on":false}])")
          .has_value());
  for (const char* junk :
       {"7", "[7]", R"([{"url":"https://a.example/","name":"A"}])",
        R"([{"url":"https://a.example/","name":"","on":true}])",
        R"([{"url":"http://a.example/","name":"A","on":true}])",
        R"([{"url":"https://me:pw@a.example/","name":"A","on":true}])",
        R"([{"url":"https://a.example/","name":"A","on":true},
            {"url":"https://a.example/","name":"B","on":true}])"}) {
    EXPECT_FALSE(CheckSetting("blocking.lists", true, junk).has_value())
        << junk;
  }
}

// src/shared/myFilters.test.ts has the same cases.
TEST(CluSettingsRegistryTest, MyFiltersTakesTheTextWithWhatItCompiledTo) {
  EXPECT_EQ(Text(ReadSetting(*FindSetting("blocking.myFilters"), nullptr)),
            "null");
  for (const char* good :
       {"null", R"({"text":"","rules":[],"cosmetic":{}})",
        R"({"text":"||a.test^","rules":[{"id":1}],"cosmetic":{}})"}) {
    EXPECT_TRUE(CheckSetting("blocking.myFilters", true, good).has_value())
        << good;
  }
  const std::string long_text = R"({"text":")" + std::string(20001, 'a') +
                                R"(","rules":[],"cosmetic":{}})";
  for (const std::string& junk :
       {std::string("\"||a.test^\""), std::string("[]"), std::string("{}"),
        std::string(R"({"text":1,"rules":[],"cosmetic":{}})"),
        std::string(R"({"text":"","rules":[1],"cosmetic":{}})"),
        std::string(R"({"text":"","rules":[],"cosmetic":[]})"), long_text}) {
    EXPECT_EQ(CheckSetting("blocking.myFilters", true, junk).error(),
              SettingError::kBadValue)
        << junk.substr(0, 60);
  }
}

}  // namespace
}  // namespace clu
