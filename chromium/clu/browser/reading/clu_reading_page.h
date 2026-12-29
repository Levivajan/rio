// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_READING_CLU_READING_PAGE_H_
#define CLU_BROWSER_READING_CLU_READING_PAGE_H_

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "clu/browser/reading/clu_reading_rules.h"
#include "clu/browser/reading/clu_translator.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "components/translate/core/browser/translate_driver.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

namespace content {
class NavigationHandle;
}  // namespace content

namespace clu {

// Reader and translation of one page. The page's side is src/renderer/page/reading, run in
// Rio's isolated world of the main frame; Chromium's distiller finds the article, Chromium's language detection names
// the page's language, and Apple's translator (clu_translator.h) translates on the Mac. A translation also goes through
// the frames of other origins, one document at a time, each with its own words only. Windows read snapshot() as they
// publish and act through the methods here.
class CluReadingPage
    : public content::WebContentsObserver,
      public content::WebContentsUserData<CluReadingPage>,
      public translate::TranslateDriver::LanguageDetectionObserver,
      public CluAppSettings::Observer {
 public:
  ~CluReadingPage() override;

  // Made for a tab the first time a window publishes it; null for a profile Clu does not serve.
  static CluReadingPage* GetOrCreate(content::WebContents* contents);
  static CluReadingPage* Get(content::WebContents* contents);

  // Runs `callback` with a page whose snapshot() changed, so windows republish.
  static base::CallbackListSubscription AddChangedCallback(
      base::RepeatingCallback<void(content::WebContents*)> callback);
  // Runs `callback` when Reader's Aa button asks for its panel; the button's rect is in the page's DIPs.
  static base::CallbackListSubscription AddLookCallback(
      base::RepeatingCallback<void(content::WebContents*, const gfx::Rect&)>
          callback);

  // Tests: the page script in place of the overlay pak's IDR_CLU_OVERLAY_PAGE_READING_JS.
  static void SetScriptForTesting(std::string script);

  const ReadingSnapshot& snapshot() const { return shown_; }

  // Shows Reader, or the page again. `no_article` runs when the page has none.
  void ToggleReader(base::OnceClosure no_article);

  // Translates into `target` from `source` (macOS names), each the page's own when not given. What went wrong is
  // snapshot().translation->problem.
  void Translate(std::optional<std::string> source,
                 std::optional<std::string> target);
  void ShowOriginal();
  // The Translate panel opened: languages may have been added in System Settings since.
  void Recheck();

  // Rules of the page's profile, kept in Chromium's own translate lists. In a private window they end with it.
  enum class Rule { kAlwaysLanguage, kNeverLanguage, kNeverSite };
  void SetRule(Rule rule, bool on);

  // content::WebContentsObserver:
  void DidFinishNavigation(content::NavigationHandle* navigation) override;
  void DOMContentLoaded(content::RenderFrameHost* frame) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void RenderFrameDeleted(content::RenderFrameHost* frame) override;
  void OnVisibilityChanged(content::Visibility visibility) override;
  void WebContentsDestroyed() override;

  // translate::TranslateDriver::LanguageDetectionObserver:
  void OnTranslateDriverDestroyed(translate::TranslateDriver* driver) override;
  void OnLanguageDetermined(
      const translate::LanguageDetectionDetails& details) override;

  // CluAppSettings::Observer:
  void OnAppSettingsChanged() override;

 private:
  friend class content::WebContentsUserData<CluReadingPage>;

  struct PageLanguage {
    std::string code;
    // The page asks not to be translated.
    bool no_translate = false;
  };

  explicit CluReadingPage(content::WebContents* contents);

  void Begin();
  // Runs `body`, a function body with the page script's API as `rio`, in the page. `callback` gets what it returns,
  // awaited; none when the document went away.
  void Run(std::string_view body,
           base::OnceCallback<void(base::Value)> callback = {});
  // The same in `document`; `callback` gets none when it is gone.
  void RunIn(const content::WeakDocumentPtr& document,
             std::string_view body,
             base::OnceCallback<void(base::Value)> callback = {});
  // Everything about the old document goes.
  void ResetDocument();
  void Publish();
  ReadingSnapshot Current();

  // ---- Reader
  void CheckReader(bool again);
  void OnReaderChecked(int generation, bool again, base::Value readable);
  void OnShown(int generation, base::OnceClosure no_article, base::Value shown);
  void WaitForReader();
  void OnReaderEvent(int generation, base::Value event);

  // ---- translation
  bool CanTranslate();
  std::string Source() const;
  std::string Target();
  OfferInput Input();
  // Whether the page offers a translation now; starts one for an always-translate language.
  void Evaluate();
  void OnLanguages(const std::vector<std::string>& languages);
  void OnPairStatus(std::string source, std::string target, PairStatus status);
  void OnStartStatus(int generation,
                     std::string source,
                     std::string target,
                     PairStatus status);
  // Goes through every document of the page.
  void Collect();
  // The next batch of the first document in `round_`.
  void CollectNext();
  // `document` has words to translate: after what is being done now, or at once.
  void AddToRound(const content::WeakDocumentPtr& document);
  bool InMainDocument() const;
  // Its page's own words again in every document that was translated.
  void Restore();
  void OnBatch(int generation, base::Value value);
  void OnTexts(int generation, CluTranslation::Texts texts);
  void OnBatchDone(int generation, TranslationProblem problem);
  void OnMoreText(int generation,
                  content::WeakDocumentPtr document,
                  base::Value more);
  // The page is back in its own words, with `problem` to tell.
  void Fail(TranslationProblem problem);

  GURL url_;
  ReadingSnapshot shown_;

  bool reader_available_ = false;
  bool reader_on_ = false;
  // Bumped by every show, hide and document, so an answer to an older one is ignored.
  int reader_generation_ = 0;
  base::OneShotTimer reader_retry_;
  std::string look_json_;

  PageLanguage language_;
  // Languages of the documents in the back/forward cache, by main frame: detection doesn't run again for them.
  std::map<content::GlobalRenderFrameHostId, PageLanguage> cached_languages_;
  // Chosen in the panel, for this document.
  std::string chosen_source_;
  std::string chosen_target_;
  // The offer settings as last read.
  bool offer_ = true;
  std::string target_setting_;
  // rio-translate's languages, once known.
  std::optional<std::vector<std::string>> languages_;
  bool languages_asked_ = false;
  std::pair<std::string, std::string> pair_;
  std::optional<PairStatus> pair_status_;
  TranslationStatus status_ = TranslationStatus::kNone;
  TranslationProblem problem_ = TranslationProblem::kNone;
  int percent_ = 0;
  // The person translated or put the original back: an always-translate language no longer starts by itself.
  bool decided_ = false;
  int translate_generation_ = 0;
  std::unique_ptr<CluTranslation> job_;
  size_t batch_size_ = 0;
  size_t batch_done_ = 0;
  // The documents still to go through; the first is being translated.
  std::deque<content::WeakDocumentPtr> round_;
  // The frames of other origins a translation went into.
  std::vector<content::WeakDocumentPtr> frames_;
  // New text came while the tab was hidden; it is translated when the tab shows again.
  bool collect_when_shown_ = false;

  raw_ptr<translate::TranslateDriver> driver_ = nullptr;
  base::ScopedObservation<CluAppSettings, CluAppSettings::Observer>
      settings_observation_{this};
  base::WeakPtrFactory<CluReadingPage> weak_ptr_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace clu

#endif  // CLU_BROWSER_READING_CLU_READING_PAGE_H_
