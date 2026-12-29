// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_READING_HANDLERS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_READING_HANDLERS_H_

#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "clu/browser/ui/webui/bridge/bridge_handlers.h"

class Profile;

// The reader.* and translate.* commands (src/shared/ipc/reading.ts). The generated guard has
// checked the surface and the caps; the page is a live row of the calling window, and the language or site a rule is
// about comes from that page. Rules of a profile are read and removed from Settings by its id.
namespace clu {

class CluWindowState;

class CluReaderHandler : public DefaultReaderHandler {
 public:
  explicit CluReaderHandler(base::WeakPtr<CluWindowState> window);
  ~CluReaderHandler() override;

  // mojom::ReaderHandler:
  void Toggle(mojom::ReaderToggleInputPtr input,
              ToggleCallback callback) override;
  void OpenLook(mojom::ReaderOpenLookInputPtr input,
                OpenLookCallback callback) override;

 private:
  base::WeakPtr<CluWindowState> window_;
};

class CluTranslateHandler : public DefaultTranslateHandler {
 public:
  explicit CluTranslateHandler(base::WeakPtr<CluWindowState> window);
  ~CluTranslateHandler() override;

  // mojom::TranslateHandler:
  void Open(mojom::TranslateOpenInputPtr input, OpenCallback callback) override;
  void Start(mojom::TranslateStartInputPtr input,
             StartCallback callback) override;
  void ShowOriginal(mojom::TranslateShowOriginalInputPtr input,
                    ShowOriginalCallback callback) override;
  void SetRule(mojom::TranslateSetRuleInputPtr input,
               SetRuleCallback callback) override;
  void Languages(LanguagesCallback callback) override;
  void OpenLanguageSettings(OpenLanguageSettingsCallback callback) override;
  void Rules(mojom::TranslateRulesInputPtr input,
             RulesCallback callback) override;
  void RemoveRule(mojom::TranslateRemoveRuleInputPtr input,
                  RemoveRuleCallback callback) override;

 private:
  // Runs `run` with the profile `profile_id` names, loaded first when it is not; kNotFound for an unknown id.
  void WithProfile(const std::string& profile_id,
                   base::OnceCallback<mojom::CallResultPtr(Profile*)> run,
                   base::OnceCallback<void(mojom::CallResultPtr)> callback);

  base::WeakPtr<CluWindowState> window_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_READING_HANDLERS_H_
