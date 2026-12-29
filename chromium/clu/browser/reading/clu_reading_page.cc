// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/reading/clu_reading_page.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/site/clu_site_page.h"
#include "clu/grit/clu_overlay_resources.h"
#include "components/language/core/browser/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/translate/content/browser/content_translate_driver.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/translate/core/common/language_detection_details.h"
#include "components/web_distiller/core/distiller_options.h"
#include "components/web_distiller/core/extraction_utils.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"

namespace clu {

namespace {

// A page that builds its article after loading gets a second look.
constexpr base::TimeDelta kReaderRetry = base::Milliseconds(1500);
constexpr char kPdfMimeType[] = "application/pdf";
constexpr double kMaxCoordinate = 100000;
// Frames of other origins one translation goes into, and the smallest one with something to read in it.
constexpr size_t kMaxFrames = 10;
constexpr gfx::Size kSmallestFrame(120, 60);

std::optional<std::string>& ScriptOverride() {
  static base::NoDestructor<std::optional<std::string>> script;
  return *script;
}

const std::string& Script() {
  if (const std::optional<std::string>& test = ScriptOverride()) {
    return *test;
  }
  static base::NoDestructor<std::string> script(
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          IDR_CLU_OVERLAY_PAGE_READING_JS));
  return *script;
}

base::RepeatingCallbackList<void(content::WebContents*)>& ChangedCallbacks() {
  static base::NoDestructor<
      base::RepeatingCallbackList<void(content::WebContents*)>>
      callbacks;
  return *callbacks;
}

base::RepeatingCallbackList<void(content::WebContents*, const gfx::Rect&)>&
LookCallbacks() {
  static base::NoDestructor<base::RepeatingCallbackList<void(
      content::WebContents*, const gfx::Rect&)>>
      callbacks;
  return *callbacks;
}

// ReaderLook in src/shared/reading.ts; the settings registry has checked the values.
std::string LookJson() {
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings) {
    return "null";
  }
  const base::DictValue global = settings->Global();
  base::DictValue look;
  for (const auto& [field, key] :
       {std::pair("font", kReaderFontKey), std::pair("size", kReaderSizeKey),
        std::pair("width", kReaderWidthKey),
        std::pair("theme", kReaderThemeKey)}) {
    if (const base::Value* value = global.Find(key)) {
      look.Set(field, value->Clone());
    }
  }
  return base::WriteJson(look).value_or("null");
}

std::unique_ptr<translate::TranslatePrefs> Rules(
    content::WebContents* contents) {
  return ChromeTranslateClient::CreateTranslatePrefs(
      Profile::FromBrowserContext(contents->GetBrowserContext())->GetPrefs());
}

bool IsAlways(const translate::TranslatePrefs& rules,
              const std::string& source) {
  return std::ranges::any_of(
      rules.GetAlwaysTranslateLanguages(),
      [&](const std::string& tag) { return SameLanguage(tag, source); });
}

// A frame the page script of its parent can't see into. One of the parent's own origin is translated with the parent.
bool IsOwnDocument(content::RenderFrameHost* frame) {
  content::RenderFrameHost* parent = frame->GetParent();
  if (!parent || !frame->IsRenderFrameLive() || !frame->IsDOMContentLoaded() ||
      frame->IsErrorDocument() || frame->IsFrameDisplayNone() ||
      !frame->GetLastCommittedURL().SchemeIsHTTPOrHTTPS() ||
      frame->GetLastCommittedOrigin() == parent->GetLastCommittedOrigin()) {
    return false;
  }
  const std::optional<gfx::Size>& size = frame->GetFrameSize();
  return !size || (size->width() >= kSmallestFrame.width() &&
                   size->height() >= kSmallestFrame.height());
}

std::vector<content::WeakDocumentPtr> OwnDocuments(
    content::WebContents* contents) {
  std::vector<content::WeakDocumentPtr> out;
  content::RenderFrameHost* main = contents->GetPrimaryMainFrame();
  main->ForEachRenderFrameHost([&](content::RenderFrameHost* frame) {
    if (out.size() < kMaxFrames && frame->GetMainFrame() == main &&
        IsOwnDocument(frame)) {
      out.push_back(frame->GetWeakDocumentPtr());
    }
  });
  return out;
}

double Coordinate(const base::DictValue& rect, std::string_view key) {
  return std::clamp(rect.FindDouble(key).value_or(0), 0.0, kMaxCoordinate);
}

}  // namespace

// static
CluReadingPage* CluReadingPage::GetOrCreate(content::WebContents* contents) {
  if (!contents) {
    return nullptr;
  }
  if (CluReadingPage* page = FromWebContents(contents)) {
    return page;
  }
  // The scripts run on behalf of Clu's component extension, which only the profiles Clu serves have.
  if (!CluSitePage::GetOrCreate(contents)) {
    return nullptr;
  }
  CreateForWebContents(contents);
  return FromWebContents(contents);
}

// static
CluReadingPage* CluReadingPage::Get(content::WebContents* contents) {
  return contents ? FromWebContents(contents) : nullptr;
}

// static
base::CallbackListSubscription CluReadingPage::AddChangedCallback(
    base::RepeatingCallback<void(content::WebContents*)> callback) {
  return ChangedCallbacks().Add(std::move(callback));
}

// static
base::CallbackListSubscription CluReadingPage::AddLookCallback(
    base::RepeatingCallback<void(content::WebContents*, const gfx::Rect&)>
        callback) {
  return LookCallbacks().Add(std::move(callback));
}

// static
void CluReadingPage::SetScriptForTesting(std::string script) {
  ScriptOverride() = std::move(script);
}

CluReadingPage::CluReadingPage(content::WebContents* contents)
    : content::WebContentsObserver(contents),
      content::WebContentsUserData<CluReadingPage>(*contents),
      url_(contents->GetLastCommittedURL()),
      look_json_(LookJson()) {
  if (CluAppSettings* settings = CluAppSettings::Get()) {
    settings_observation_.Observe(settings);
    offer_ = settings->GetBool(kTranslateOfferKey);
    const base::DictValue global = settings->Global();
    if (const std::string* target = global.FindString(kTranslateTargetKey)) {
      target_setting_ = *target;
    }
  }
  if (ChromeTranslateClient* client =
          ChromeTranslateClient::FromWebContents(contents)) {
    driver_ = client->translate_driver();
    driver_->AddLanguageDetectionObserver(this);
    // A page that finished before its tab was first published.
    const translate::LanguageState& state = client->GetLanguageState();
    language_ = {.code = state.source_language(),
                 .no_translate = !state.source_language().empty() &&
                                 !state.page_level_translation_criteria_met()};
  }
  shown_ = Current();
  // The window is publishing this tab right now, so what this finds is published after it.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&CluReadingPage::Begin, weak_ptr_factory_.GetWeakPtr()));
}

CluReadingPage::~CluReadingPage() {
  if (driver_) {
    driver_->RemoveLanguageDetectionObserver(this);
  }
}

void CluReadingPage::Begin() {
  Evaluate();
  if (web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame()) {
    CheckReader(/*again=*/true);
  }
}

void CluReadingPage::Run(std::string_view body,
                         base::OnceCallback<void(base::Value)> callback) {
  RunIn(web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr(), body,
        std::move(callback));
}

void CluReadingPage::RunIn(const content::WeakDocumentPtr& document,
                           std::string_view body,
                           base::OnceCallback<void(base::Value)> callback) {
  content::RenderFrameHost* frame = document.AsRenderFrameHostIfValid();
  CluSitePage* page =
      frame ? CluSitePage::GetOrCreate(web_contents()) : nullptr;
  if (!page) {
    if (callback) {
      std::move(callback).Run(base::Value());
    }
    return;
  }
  const bool want_result = !callback.is_null();
  page->RunScript(
      base::StrCat({Script(),
                    "\n;(() => {\nconst rio = globalThis.__rioReading;\n", body,
                    "\n})()"}),
      want_result,
      base::BindOnce(
          [](base::OnceCallback<void(base::Value)> callback,
             std::vector<extensions::ScriptExecutor::FrameResult> results) {
            if (!callback) {
              return;
            }
            std::move(callback).Run(results.empty() || !results[0].error.empty()
                                        ? base::Value()
                                        : std::move(results[0].value));
          },
          std::move(callback)),
      frame->IsInPrimaryMainFrame() ? nullptr : frame);
}

void CluReadingPage::ResetDocument() {
  ++reader_generation_;
  reader_available_ = false;
  reader_on_ = false;
  reader_retry_.Stop();
  ++translate_generation_;
  job_.reset();
  round_.clear();
  frames_.clear();
  language_ = PageLanguage();
  chosen_source_.clear();
  chosen_target_.clear();
  status_ = TranslationStatus::kNone;
  problem_ = TranslationProblem::kNone;
  percent_ = 0;
  decided_ = false;
  collect_when_shown_ = false;
}

ReadingSnapshot CluReadingPage::Current() {
  ReadingSnapshot s;
  s.reader_available = reader_available_ || reader_on_;
  s.reader_on = reader_on_;
  if (!CanTranslate()) {
    return s;
  }
  const OfferInput input = Input();
  s.translation = TranslationSnapshot{
      .source = input.source,
      .target = input.target,
      .status = status_,
      .problem = CanTranslateHere() ? problem_ : TranslationProblem::kOldMacos,
      .percent = percent_,
      .always_language = input.always_language,
      .never_language = input.never_language,
      .never_site = input.never_site};
  return s;
}

void CluReadingPage::Publish() {
  ReadingSnapshot now = Current();
  if (now == shown_) {
    return;
  }
  shown_ = std::move(now);
  ChangedCallbacks().Notify(web_contents());
}

// Navigation ----------------------------------------------------------------------------------------------------------

void CluReadingPage::DidFinishNavigation(
    content::NavigationHandle* navigation) {
  if (!navigation->IsInPrimaryMainFrame() || !navigation->HasCommitted()) {
    return;
  }
  const GURL old_url = url_;
  url_ = navigation->IsErrorPage() ? GURL() : navigation->GetURL();
  if (navigation->IsSameDocument()) {
    if (url_.GetWithoutRef() == old_url.GetWithoutRef()) {
      return;
    }
    // Another article in the same document: Reader shows the old one.
    if (reader_on_) {
      reader_on_ = false;
      Run("rio.hide()");
    }
    ++reader_generation_;
    reader_available_ = false;
    CheckReader(/*again=*/true);
    // Translated text stays translated and new text follows; an offer is for the new address.
    Evaluate();
    return;
  }
  const content::GlobalRenderFrameHostId previous =
      navigation->GetPreviousRenderFrameHostId();
  const content::GlobalRenderFrameHostId current =
      navigation->GetRenderFrameHost()->GetGlobalId();
  if (previous != current && !language_.code.empty()) {
    cached_languages_[previous] = language_;
  }
  ResetDocument();
  if (auto it = cached_languages_.find(current);
      it != cached_languages_.end()) {
    if (navigation->IsServedFromBackForwardCache()) {
      language_ = it->second;
    }
    cached_languages_.erase(it);
  }
  if (navigation->IsServedFromBackForwardCache()) {
    // It comes back as its site made it, as a reload would show it.
    Run("rio.reset()");
    for (const content::WeakDocumentPtr& frame : OwnDocuments(web_contents())) {
      RunIn(frame, "rio.reset()");
    }
    CheckReader(/*again=*/false);
    Evaluate();
    return;
  }
  Publish();
}

void CluReadingPage::DOMContentLoaded(content::RenderFrameHost* frame) {
  if (frame->IsInPrimaryMainFrame()) {
    CheckReader(/*again=*/true);
    return;
  }
  // A frame that came, or went to another page, after the translation.
  std::erase_if(frames_, [](const content::WeakDocumentPtr& f) {
    return !f.AsRenderFrameHostIfValid();
  });
  if ((status_ == TranslationStatus::kTranslating ||
       status_ == TranslationStatus::kTranslated) &&
      frame->GetMainFrame() == web_contents()->GetPrimaryMainFrame() &&
      frames_.size() < kMaxFrames && IsOwnDocument(frame)) {
    AddToRound(frame->GetWeakDocumentPtr());
  }
}

void CluReadingPage::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (!reader_available_) {
    CheckReader(/*again=*/true);
  }
}

void CluReadingPage::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  ResetDocument();
  Publish();
}

void CluReadingPage::RenderFrameDeleted(content::RenderFrameHost* frame) {
  cached_languages_.erase(frame->GetGlobalId());
}

void CluReadingPage::OnVisibilityChanged(content::Visibility visibility) {
  if (visibility != content::Visibility::VISIBLE ||
      !std::exchange(collect_when_shown_, false)) {
    return;
  }
  // While the languages are still being looked up, Collect() is to come and finds every document itself.
  if (status_ == TranslationStatus::kTranslated ||
      (status_ == TranslationStatus::kTranslating && !round_.empty())) {
    // The page counts its texts anew, so nothing of the batch that is out may still reach it.
    ++translate_generation_;
    job_.reset();
    Collect();
  }
}

void CluReadingPage::WebContentsDestroyed() {
  job_.reset();
  reader_retry_.Stop();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void CluReadingPage::OnAppSettingsChanged() {
  std::string look = LookJson();
  if (look != look_json_) {
    look_json_ = std::move(look);
    if (reader_on_) {
      Run(base::StrCat({"rio.look(", look_json_, ")"}));
    }
  }
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings) {
    return;
  }
  const bool offer = settings->GetBool(kTranslateOfferKey);
  const base::DictValue global = settings->Global();
  const std::string* target = global.FindString(kTranslateTargetKey);
  if (offer != offer_ || (target && *target != target_setting_)) {
    offer_ = offer;
    target_setting_ = target ? *target : std::string();
    Evaluate();
  }
}

// Reader --------------------------------------------------------------------------------------------------------------

void CluReadingPage::CheckReader(bool again) {
  reader_retry_.Stop();
  if (!OffersReader(url_)) {
    Publish();
    return;
  }
  Run(base::StrCat({"const readable = ",
                    web_distiller::GetDistillerTriggeringScript(),
                    "\nreturn readable === true;"}),
      base::BindOnce(&CluReadingPage::OnReaderChecked,
                     weak_ptr_factory_.GetWeakPtr(), reader_generation_,
                     again));
}

void CluReadingPage::OnReaderChecked(int generation,
                                     bool again,
                                     base::Value readable) {
  // Reader being on says more than the guess does.
  if (generation != reader_generation_ || reader_on_) {
    return;
  }
  reader_available_ = readable.is_bool() && readable.GetBool();
  Publish();
  if (!reader_available_ && again) {
    reader_retry_.Start(FROM_HERE, kReaderRetry,
                        base::BindOnce(&CluReadingPage::CheckReader,
                                       base::Unretained(this),
                                       /*again=*/false));
  }
}

void CluReadingPage::ToggleReader(base::OnceClosure no_article) {
  ++reader_generation_;
  if (reader_on_) {
    reader_on_ = false;
    Run("rio.hide()");
    Publish();
    return;
  }
  if (!IsReadableUrl(url_)) {
    std::move(no_article).Run();
    return;
  }
  // The distiller's script is one call expression with its own semicolon; Reader runs it on the page's own words.
  Run(base::StrCat({"return rio.show(() => {\nconst article = ",
                    web_distiller::GetDistillerScript(
                        web_distiller::DistillerOptions()),
                    "\nreturn article;\n}, ", look_json_, ");"}),
      base::BindOnce(&CluReadingPage::OnShown, weak_ptr_factory_.GetWeakPtr(),
                     reader_generation_, std::move(no_article)));
}

void CluReadingPage::OnShown(int generation,
                             base::OnceClosure no_article,
                             base::Value shown) {
  if (generation != reader_generation_) {
    return;
  }
  if (!shown.is_bool() || !shown.GetBool()) {
    reader_available_ = false;
    Publish();
    std::move(no_article).Run();
    return;
  }
  reader_on_ = true;
  reader_available_ = true;
  Publish();
  WaitForReader();
  // The column holds the page's own words, so a translated page's Reader is translated too.
  // Its document is asked again anyway while a batch of it is out.
  if (status_ == TranslationStatus::kTranslated &&
      !(job_ && InMainDocument())) {
    AddToRound(web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr());
  }
}

void CluReadingPage::WaitForReader() {
  Run("return rio.readerEvent();",
      base::BindOnce(&CluReadingPage::OnReaderEvent,
                     weak_ptr_factory_.GetWeakPtr(), reader_generation_));
}

void CluReadingPage::OnReaderEvent(int generation, base::Value event) {
  if (generation != reader_generation_ || !reader_on_) {
    return;
  }
  const base::DictValue* dict = event.GetIfDict();
  const std::string* kind = dict ? dict->FindString("kind") : nullptr;
  if (kind && *kind == "look") {
    WaitForReader();
    if (const base::DictValue* rect = dict->FindDict("rect")) {
      const double zoom = blink::ZoomLevelToZoomFactor(
          content::HostZoomMap::GetZoomLevel(web_contents()));
      gfx::RectF at(static_cast<float>(Coordinate(*rect, "x")),
                    static_cast<float>(Coordinate(*rect, "y")),
                    static_cast<float>(Coordinate(*rect, "width")),
                    static_cast<float>(Coordinate(*rect, "height")));
      at.Scale(static_cast<float>(zoom));
      LookCallbacks().Notify(web_contents(), gfx::ToEnclosingRect(at));
    }
    return;
  }
  // Escape or the close button; anything else means the page lost Reader.
  ++reader_generation_;
  reader_on_ = false;
  Publish();
}

// Translation ---------------------------------------------------------------------------------------------------------

bool CluReadingPage::CanTranslate() {
  return IsReadableUrl(url_) &&
         web_contents()->GetContentsMimeType() != kPdfMimeType;
}

std::string CluReadingPage::Source() const {
  return chosen_source_.empty() ? MacLanguage(language_.code) : chosen_source_;
}

std::string CluReadingPage::Target() {
  if (!chosen_target_.empty()) {
    return chosen_target_;
  }
  PrefService* prefs =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext())
          ->GetPrefs();
  return TargetLanguage(
      target_setting_, prefs->GetString(language::prefs::kAcceptLanguages),
      Source(), languages_.value_or(std::vector<std::string>()));
}

OfferInput CluReadingPage::Input() {
  OfferInput in;
  in.source = Source();
  in.target = Target();
  in.reads = Profile::FromBrowserContext(web_contents()->GetBrowserContext())
                 ->GetPrefs()
                 ->GetString(language::prefs::kAcceptLanguages);
  in.offer = offer_;
  in.no_translate = language_.no_translate;
  const std::unique_ptr<translate::TranslatePrefs> rules =
      Rules(web_contents());
  if (!in.source.empty()) {
    in.always_language = IsAlways(*rules, in.source);
    in.never_language =
        !in.always_language &&
        rules->IsBlockedLanguage(ChromiumLanguage(in.source));
  }
  if (!url_.host().empty()) {
    in.never_site = rules->IsSiteOnNeverPromptList(url_.host());
  }
  return in;
}

void CluReadingPage::OnTranslateDriverDestroyed(
    translate::TranslateDriver* driver) {
  // The page's own parts go in no fixed order, so the driver can end first, and its list has to be empty by then.
  driver->RemoveLanguageDetectionObserver(this);
  driver_ = nullptr;
}

void CluReadingPage::OnLanguageDetermined(
    const translate::LanguageDetectionDetails& details) {
  // The answer can race a navigation; another site's language says nothing about this page.
  if (details.url.host() != url_.host()) {
    return;
  }
  language_ = {.code = details.adopted_language,
               .no_translate = details.has_notranslate};
  Evaluate();
}

void CluReadingPage::Evaluate() {
  if (status_ == TranslationStatus::kTranslating ||
      status_ == TranslationStatus::kTranslated) {
    Publish();
    return;
  }
  status_ = TranslationStatus::kNone;
  if (!CanTranslate() || !CanTranslateHere()) {
    Publish();
    return;
  }
  OfferInput input = Input();
  if (!ShouldOffer(input)) {
    problem_ = TranslationProblem::kNone;
    Publish();
    return;
  }
  // Which languages this Mac has decides the target and whether there is anything to offer: both are asked before a
  // button shows, so it never shows and goes again.
  if (!languages_) {
    if (!languages_asked_) {
      languages_asked_ = true;
      GetTranslatorLanguages(base::BindOnce(&CluReadingPage::OnLanguages,
                                            weak_ptr_factory_.GetWeakPtr()));
    }
    return;
  }
  if (pair_ != std::pair(input.source, input.target)) {
    pair_ = {input.source, input.target};
    pair_status_.reset();
    problem_ = TranslationProblem::kNone;
    GetPairStatus(input.source, input.target,
                  base::BindOnce(&CluReadingPage::OnPairStatus,
                                 weak_ptr_factory_.GetWeakPtr(), input.source,
                                 input.target));
    return;
  }
  if (!pair_status_) {
    Publish();
    return;
  }
  switch (*pair_status_) {
    case PairStatus::kUnsupported:
      problem_ = TranslationProblem::kUnsupported;
      break;
    case PairStatus::kSupported:
      status_ = TranslationStatus::kOffer;
      problem_ = TranslationProblem::kNotInstalled;
      break;
    case PairStatus::kInstalled:
      status_ = TranslationStatus::kOffer;
      problem_ = TranslationProblem::kNone;
      if (input.always_language && !decided_) {
        Translate(std::nullopt, std::nullopt);
        return;
      }
      break;
  }
  Publish();
}

void CluReadingPage::OnLanguages(const std::vector<std::string>& languages) {
  languages_ = languages;
  Evaluate();
}

void CluReadingPage::OnPairStatus(std::string source,
                                  std::string target,
                                  PairStatus status) {
  if (pair_ != std::pair(source, target)) {
    return;
  }
  pair_status_ = status;
  Evaluate();
}

void CluReadingPage::Recheck() {
  if (pair_.first.empty() || !pair_status_) {
    Evaluate();
    return;
  }
  // The offer stays up while the Mac is asked again.
  GetPairStatus(pair_.first, pair_.second,
                base::BindOnce(&CluReadingPage::OnPairStatus,
                               weak_ptr_factory_.GetWeakPtr(), pair_.first,
                               pair_.second));
}

void CluReadingPage::Translate(std::optional<std::string> source,
                               std::optional<std::string> target) {
  if (!CanTranslate() || !CanTranslateHere()) {
    return;
  }
  if (source) {
    chosen_source_ = std::move(*source);
  }
  if (target) {
    chosen_target_ = std::move(*target);
  }
  decided_ = true;
  collect_when_shown_ = false;
  ++translate_generation_;
  job_.reset();
  const std::string from = Source();
  const std::string to = Target();
  if (from.empty() || SameLanguage(from, to)) {
    Fail(TranslationProblem::kUnsupported);
    return;
  }
  // They stay as they are for this document, whatever the settings say later.
  chosen_source_ = from;
  chosen_target_ = to;
  status_ = TranslationStatus::kTranslating;
  problem_ = TranslationProblem::kNone;
  percent_ = 0;
  Publish();
  GetPairStatus(from, to,
                base::BindOnce(&CluReadingPage::OnStartStatus,
                               weak_ptr_factory_.GetWeakPtr(),
                               translate_generation_, from, to));
}

void CluReadingPage::OnStartStatus(int generation,
                                   std::string source,
                                   std::string target,
                                   PairStatus status) {
  if (generation != translate_generation_) {
    return;
  }
  pair_ = {std::move(source), std::move(target)};
  pair_status_ = status;
  switch (status) {
    case PairStatus::kInstalled:
      Collect();
      return;
    case PairStatus::kSupported:
      Fail(TranslationProblem::kNotInstalled);
      return;
    case PairStatus::kUnsupported:
      Fail(TranslationProblem::kUnsupported);
      return;
  }
}

void CluReadingPage::Collect() {
  round_.clear();
  round_.push_back(
      web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr());
  std::ranges::move(OwnDocuments(web_contents()), std::back_inserter(round_));
  CollectNext();
}

void CluReadingPage::CollectNext() {
  while (!round_.empty() && !round_.front().AsRenderFrameHostIfValid()) {
    round_.pop_front();
  }
  if (round_.empty()) {
    // The page and its frames have no words at all.
    if (status_ == TranslationStatus::kTranslating) {
      Fail(TranslationProblem::kNoText);
    }
    return;
  }
  // The page keeps what it knows per pair; another pair starts from its own words.
  RunIn(round_.front(),
        base::StrCat({"return rio.",
                      InMainDocument() ? "collect(" : "collectFrame(",
                      base::WriteJson(base::StrCat({pair_.first, ">",
                                                    pair_.second}))
                          .value_or("''"),
                      ");"}),
        base::BindOnce(&CluReadingPage::OnBatch, weak_ptr_factory_.GetWeakPtr(),
                       translate_generation_));
}

void CluReadingPage::AddToRound(const content::WeakDocumentPtr& document) {
  if (web_contents()->GetVisibility() == content::Visibility::HIDDEN) {
    collect_when_shown_ = true;
    return;
  }
  if (round_.empty()) {
    // While translating, Collect() is still to come and finds this document itself.
    if (status_ == TranslationStatus::kTranslated) {
      round_.push_back(document);
      CollectNext();
    }
    return;
  }
  // The one being translated may be in there a second time: its words may be newer than the question that is out.
  if (std::none_of(round_.begin() + 1, round_.end(),
                   [&](const content::WeakDocumentPtr& other) {
                     return other.AsRenderFrameHostIfValid() ==
                            document.AsRenderFrameHostIfValid();
                   })) {
    round_.push_back(document);
  }
}

bool CluReadingPage::InMainDocument() const {
  content::RenderFrameHost* frame =
      round_.empty() ? nullptr : round_.front().AsRenderFrameHostIfValid();
  return frame && frame->IsInPrimaryMainFrame();
}

void CluReadingPage::Restore() {
  round_.clear();
  Run("rio.restore()");
  for (const content::WeakDocumentPtr& frame : std::exchange(frames_, {})) {
    RunIn(frame, "rio.restore()");
  }
}

void CluReadingPage::OnBatch(int generation, base::Value value) {
  if (generation != translate_generation_) {
    return;
  }
  std::optional<TextBatch> batch = ParseBatch(value);
  const content::WeakDocumentPtr document =
      round_.empty() ? content::WeakDocumentPtr() : round_.front();
  if (!batch) {
    // A frame that can't be asked is left as it is.
    if (InMainDocument()) {
      Fail(TranslationProblem::kFailed);
      return;
    }
    if (!round_.empty()) {
      round_.pop_front();
    }
    CollectNext();
    return;
  }
  if (!InMainDocument() && document.AsRenderFrameHostIfValid() &&
      std::ranges::none_of(frames_, [&](const content::WeakDocumentPtr& f) {
        return f.AsRenderFrameHostIfValid() ==
               document.AsRenderFrameHostIfValid();
      })) {
    frames_.push_back(document);
  }
  if (batch->texts.empty()) {
    // The page counts as translated with its first words; the frames after them follow by themselves.
    if (batch->written > 0) {
      status_ = TranslationStatus::kTranslated;
      percent_ = 100;
      Publish();
    }
    RunIn(document, "return rio.more();",
          base::BindOnce(&CluReadingPage::OnMoreText,
                         weak_ptr_factory_.GetWeakPtr(), generation, document));
    round_.pop_front();
    CollectNext();
    return;
  }
  batch_size_ = batch->texts.size();
  batch_done_ = 0;
  job_ = std::make_unique<CluTranslation>(
      pair_.first, pair_.second, batch->texts,
      base::BindRepeating(&CluReadingPage::OnTexts,
                          weak_ptr_factory_.GetWeakPtr(), generation),
      base::BindOnce(&CluReadingPage::OnBatchDone,
                     weak_ptr_factory_.GetWeakPtr(), generation));
}

void CluReadingPage::OnTexts(int generation, CluTranslation::Texts texts) {
  if (generation != translate_generation_) {
    return;
  }
  base::DictValue out;
  for (auto& [index, text] : texts) {
    out.Set(base::NumberToString(index), std::move(text));
  }
  batch_done_ += texts.size();
  if (!round_.empty()) {
    RunIn(round_.front(),
          base::StrCat({"rio.apply(", base::WriteJson(out).value_or("{}"), ")"}));
  }
  if (status_ == TranslationStatus::kTranslating && batch_size_ > 0) {
    // A long page takes several batches; the bar never goes back.
    percent_ = std::max(
        percent_,
        static_cast<int>(std::min(batch_done_ * 100 / batch_size_,
                                  static_cast<size_t>(99))));
    Publish();
  }
}

void CluReadingPage::OnBatchDone(int generation, TranslationProblem problem) {
  if (generation != translate_generation_) {
    return;
  }
  job_.reset();
  // Text a translated page adds later stays in its own language when its turn fails; the page keeps the rest.
  if (problem != TranslationProblem::kNone &&
      status_ != TranslationStatus::kTranslated && InMainDocument()) {
    Fail(problem);
    return;
  }
  if (!round_.empty()) {
    RunIn(round_.front(), "rio.settle()");
  }
  CollectNext();
}

void CluReadingPage::OnMoreText(int generation,
                                content::WeakDocumentPtr document,
                                base::Value more) {
  if (generation != translate_generation_ || !more.is_bool() ||
      !more.GetBool()) {
    return;
  }
  AddToRound(document);
}

void CluReadingPage::Fail(TranslationProblem problem) {
  ++translate_generation_;
  job_.reset();
  // A tab shown again never starts a failed translation by itself.
  collect_when_shown_ = false;
  percent_ = 0;
  status_ = TranslationStatus::kNone;
  // What was translated stays known to the page, so another try goes on from there.
  Restore();
  Evaluate();
  problem_ = problem;
  Publish();
}

void CluReadingPage::ShowOriginal() {
  if (status_ != TranslationStatus::kTranslating &&
      status_ != TranslationStatus::kTranslated) {
    return;
  }
  ++translate_generation_;
  job_.reset();
  decided_ = true;
  collect_when_shown_ = false;
  percent_ = 0;
  status_ = TranslationStatus::kNone;
  Restore();
  Evaluate();
}

void CluReadingPage::SetRule(Rule rule, bool on) {
  const std::unique_ptr<translate::TranslatePrefs> rules =
      Rules(web_contents());
  if (rule == Rule::kNeverSite) {
    if (url_.host().empty()) {
      return;
    }
    if (on) {
      rules->AddSiteToNeverPromptList(url_.host());
    } else {
      rules->RemoveSiteFromNeverPromptList(url_.host());
    }
    Evaluate();
    return;
  }
  const std::string source = Source();
  if (source.empty()) {
    return;
  }
  const std::string language = ChromiumLanguage(source);
  if (rule == Rule::kAlwaysLanguage) {
    if (on) {
      // Takes the language off the never list too.
      rules->AddLanguagePairToAlwaysTranslateList(language,
                                                  ChromiumLanguage(Target()));
      // Asking for it always asks for it here too.
      decided_ = false;
    } else {
      rules->RemoveLanguagePairFromAlwaysTranslateList(language);
    }
  } else if (on) {
    rules->BlockLanguage(language);
  } else {
    rules->UnblockLanguage(language);
  }
  Evaluate();
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(CluReadingPage);

}  // namespace clu
