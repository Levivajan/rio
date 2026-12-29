// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_reading_handlers.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "clu/browser/reading/clu_reading_page.h"
#include "clu/browser/reading/clu_reading_rules.h"
#include "clu/browser/reading/clu_translator.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "clu/browser/ui/webui/clu_window_reading.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/language/core/browser/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

namespace clu {

namespace {

// System Settings, General, Language & Region: "Translation Languages…" there adds languages to the Mac.
constexpr char kLanguageSettingsUrl[] =
    "x-apple.systempreferences:com.apple.Localization-Settings.extension";
// A never list longer than this is not a list a person reads.
constexpr size_t kMaxRules = 1000;

mojom::CallResultPtr WindowGone() {
  return ErrorResult(mojom::ErrorCode::kRejected, "the window is closing");
}

mojom::CallResultPtr TabNotFound() {
  return ErrorResult(mojom::ErrorCode::kNotFound, "no such page here");
}

gfx::Rect RectOf(const mojom::Rect& rect) {
  return gfx::ToEnclosingRect(
      gfx::RectF(static_cast<float>(rect.x), static_cast<float>(rect.y),
                 static_cast<float>(std::max(0.0, rect.width)),
                 static_cast<float>(std::max(0.0, rect.height))));
}

// Languages as macOS names them, once each.
base::ListValue LanguageList(const std::vector<std::string>& languages) {
  base::ListValue out;
  for (const std::string& tag : languages) {
    const std::string language = MacLanguage(tag);
    if (!language.empty() && !out.contains(language) &&
        out.size() < kMaxRules) {
      out.Append(language);
    }
  }
  return out;
}

mojom::CallResultPtr ProfileRules(Profile* profile) {
  const std::unique_ptr<translate::TranslatePrefs> rules =
      ChromeTranslateClient::CreateTranslatePrefs(profile->GetPrefs());
  // Chromium starts the never list with the languages the person reads; only what they added to it is a rule.
  std::vector<std::string> never = rules->GetNeverTranslateLanguages();
  const std::string reads =
      profile->GetPrefs()->GetString(language::prefs::kAcceptLanguages);
  std::erase_if(never, [&](const std::string& tag) {
    return ReadsLanguage(reads, tag);
  });
  base::ListValue sites;
  for (const std::string& site :
       rules->GetNeverPromptSitesBetween(base::Time(), base::Time::Max())) {
    if (sites.size() < kMaxRules) {
      sites.Append(site);
    }
  }
  return ValueResult(base::Value(
      base::DictValue()
          .Set("always", LanguageList(rules->GetAlwaysTranslateLanguages()))
          .Set("never", LanguageList(never))
          .Set("sites", std::move(sites))));
}

mojom::CallResultPtr RemoveProfileRule(mojom::TranslateRemoveRuleInputRule rule,
                                       const std::string& value,
                                       Profile* profile) {
  const std::unique_ptr<translate::TranslatePrefs> rules =
      ChromeTranslateClient::CreateTranslatePrefs(profile->GetPrefs());
  if (rule == mojom::TranslateRemoveRuleInputRule::kNeverSite) {
    if (value.empty() || !rules->IsSiteOnNeverPromptList(value)) {
      return ErrorResult(mojom::ErrorCode::kNotFound, "no such rule");
    }
    rules->RemoveSiteFromNeverPromptList(value);
    return NullResult();
  }
  const bool always =
      rule == mojom::TranslateRemoveRuleInputRule::kAlwaysLanguage;
  // Removed under the code it is stored with, which may be another name of the same language.
  for (const std::string& stored : always
                                       ? rules->GetAlwaysTranslateLanguages()
                                       : rules->GetNeverTranslateLanguages()) {
    if (!SameLanguage(stored, value)) {
      continue;
    }
    if (always) {
      rules->RemoveLanguagePairFromAlwaysTranslateList(stored);
    } else {
      rules->UnblockLanguage(stored);
      if (rules->IsBlockedLanguage(stored)) {
        // Chromium keeps the last language a person reads.
        return RejectedResult("last-language");
      }
    }
    return NullResult();
  }
  return ErrorResult(mojom::ErrorCode::kNotFound, "no such rule");
}

}  // namespace

// reader.* -----------------------------------------------------------------------------------------------------------

CluReaderHandler::CluReaderHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluReaderHandler::~CluReaderHandler() = default;

void CluReaderHandler::Toggle(mojom::ReaderToggleInputPtr input,
                              ToggleCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluReadingPage* page = input->tab_id
                             ? window_->reading().PageOf(*input->tab_id)
                             : window_->reading().ActivePage();
  if (!page) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  window_->reading().ToggleReader(*page);
  std::move(callback).Run(NullResult());
}

void CluReaderHandler::OpenLook(mojom::ReaderOpenLookInputPtr input,
                                OpenLookCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->reading().OpenLook(RectOf(*input->anchor));
  std::move(callback).Run(NullResult());
}

// translate.* --------------------------------------------------------------------------------------------------------

CluTranslateHandler::CluTranslateHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluTranslateHandler::~CluTranslateHandler() = default;

void CluTranslateHandler::Open(mojom::TranslateOpenInputPtr input,
                               OpenCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->reading().OpenTranslate(RectOf(*input->anchor));
  std::move(callback).Run(NullResult());
}

void CluTranslateHandler::Start(mojom::TranslateStartInputPtr input,
                                StartCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluReadingPage* page = window_->reading().PageOf(input->tab_id);
  if (!page || !page->snapshot().translation) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  page->Translate(input->source, input->target);
  std::move(callback).Run(NullResult());
}

void CluTranslateHandler::ShowOriginal(
    mojom::TranslateShowOriginalInputPtr input,
    ShowOriginalCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluReadingPage* page = window_->reading().PageOf(input->tab_id);
  if (!page) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  page->ShowOriginal();
  std::move(callback).Run(NullResult());
}

void CluTranslateHandler::SetRule(mojom::TranslateSetRuleInputPtr input,
                                  SetRuleCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluReadingPage* page = window_->reading().PageOf(input->tab_id);
  if (!page || !page->snapshot().translation) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  switch (input->rule) {
    case mojom::TranslateSetRuleInputRule::kAlwaysLanguage:
      page->SetRule(CluReadingPage::Rule::kAlwaysLanguage, input->on);
      break;
    case mojom::TranslateSetRuleInputRule::kNeverLanguage:
      page->SetRule(CluReadingPage::Rule::kNeverLanguage, input->on);
      break;
    case mojom::TranslateSetRuleInputRule::kNeverSite:
      page->SetRule(CluReadingPage::Rule::kNeverSite, input->on);
      break;
  }
  std::move(callback).Run(NullResult());
}

void CluTranslateHandler::Languages(LanguagesCallback callback) {
  GetTranslatorLanguages(base::BindOnce(
      [](LanguagesCallback callback, const std::vector<std::string>& tags) {
        base::ListValue list;
        for (const std::string& tag : tags) {
          list.Append(tag);
        }
        std::move(callback).Run(ValueResult(base::Value(
            base::DictValue().Set("languages", std::move(list)))));
      },
      std::move(callback)));
}

void CluTranslateHandler::OpenLanguageSettings(
    OpenLanguageSettingsCallback callback) {
  platform_util::OpenExternal(GURL(kLanguageSettingsUrl));
  std::move(callback).Run(NullResult());
}

void CluTranslateHandler::Rules(mojom::TranslateRulesInputPtr input,
                                RulesCallback callback) {
  WithProfile(input->profile_id, base::BindOnce(&ProfileRules),
              std::move(callback));
}

void CluTranslateHandler::RemoveRule(mojom::TranslateRemoveRuleInputPtr input,
                                     RemoveRuleCallback callback) {
  WithProfile(input->profile_id,
              base::BindOnce(&RemoveProfileRule, input->rule, input->value),
              std::move(callback));
}

void CluTranslateHandler::WithProfile(
    const std::string& profile_id,
    base::OnceCallback<mojom::CallResultPtr(Profile*)> run,
    base::OnceCallback<void(mojom::CallResultPtr)> callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces || !spaces->list().FindProfile(profile_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
    return;
  }
  spaces->LoadProfile(
      profile_id,
      base::BindOnce(
          [](base::OnceCallback<mojom::CallResultPtr(Profile*)> run,
             base::OnceCallback<void(mojom::CallResultPtr)> callback,
             Profile* profile) {
            std::move(callback).Run(
                profile ? std::move(run).Run(profile)
                        : ErrorResult(mojom::ErrorCode::kNotFound,
                                      "no such profile"));
          },
          std::move(run), std::move(callback)));
}

}  // namespace clu
