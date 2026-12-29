// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_command_bar.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/autocomplete/shortcuts_backend_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "clu/browser/ai/clu_ai_client.h"
#include "clu/browser/ai/clu_ai_skills.h"
#include "clu/browser/command/clu_history_index.h"
#include "clu/browser/command/clu_suggest_rules.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/multitask/clu_peek_rules.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "clu/browser/ui/webui/clu_ask_page.h"
#include "clu/browser/ui/webui/clu_extension_actions.h"
#include "clu/browser/ui/webui/clu_link_space_menu.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_space_history_guard.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/history/core/common/pref_names.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller_config.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/shortcuts_backend.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/search_engines/util.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "url/gurl.h"

namespace clu {

namespace {

// The controller stops itself after its stop timer (1.5 s by default); this answers a request even if it never does.
constexpr base::TimeDelta kSuggestTimeout = base::Seconds(2);
// The longest engine name state carries, and the most engine rows the bar offers.
constexpr size_t kMaxEngineName = 64;
constexpr size_t kMaxEngineRows = 20;
// A provider row's title and its space name part (src/shared/command/actions.ts MAX_ACTION_TITLE).
constexpr size_t kMaxActionTitle = 120;
constexpr size_t kMaxSpaceNameInRow = 80;
// The picks the bar gets with the history rows, most recent first.
constexpr size_t kMaxLearnedPicks = 500;

// `text` on one line, cut at `max` UTF-16 units without splitting a surrogate pair.
std::string RowTitle(std::u16string_view text, size_t max) {
  std::u16string line;
  for (char16_t c : text) {
    line.push_back(base::IsUnicodeControl(c) ? u' ' : c);
  }
  std::u16string_view trimmed = base::TrimWhitespace(line, base::TRIM_ALL);
  if (trimmed.size() > max) {
    size_t cut = max;
    if ((trimmed[cut - 1] & 0xFC00) == 0xD800) {
      --cut;
    }
    trimmed = trimmed.substr(0, cut);
  }
  return base::UTF16ToUTF8(trimmed);
}

base::DictValue ProviderRow(std::string_view provider_id,
                            std::string_view token,
                            const std::string& title,
                            const std::optional<std::string>& subtitle) {
  base::DictValue row = base::DictValue()
                            .Set("id", provider_id)
                            .Set("providerId", provider_id)
                            .Set("token", token)
                            .Set("title", title);
  if (subtitle) {
    row.Set("subtitle", *subtitle);
  }
  return row;
}

const char* EngineId(SearchEngineType type) {
  switch (type) {
    case SEARCH_ENGINE_BING:
      return "bing";
    case SEARCH_ENGINE_DUCKDUCKGO:
      return "duckduckgo";
    case SEARCH_ENGINE_ECOSIA:
      return "ecosia";
    case SEARCH_ENGINE_BRAVE:
      return "brave";
    case SEARCH_ENGINE_GOOGLE:
      return "google";
    default:
      return nullptr;
  }
}

// Where `engine` sends the word "x".
GURL SearchUrl(const TemplateURL& engine, const TemplateURLService& service) {
  return GURL(engine.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"x"), service.search_terms_data()));
}

// An engine the user (or an import) added: none of Chromium's, an extension's or a policy's.
bool IsOwnEngine(const TemplateURL& engine) {
  return engine.type() == TemplateURL::NORMAL && engine.prepopulate_id() == 0 &&
         engine.starter_pack_id() ==
             template_url_starter_pack_data::StarterPackId::kNone &&
         !engine.CreatedByPolicy() && !engine.CreatedByRegulatoryProgram();
}

// The search.engineId value of `engine` (src/shared/settings.ts): one of the five ids above, else the engine's own id
// in Chromium's list, so a custom default never reads as Google. An engine the user added has its own id even at an
// address of the five.
std::string EngineSettingId(const TemplateURL& engine,
                            const TemplateURLService& service) {
  const char* known =
      IsOwnEngine(engine)
          ? nullptr
          : EngineId(engine.GetEngineType(service.search_terms_data()));
  return known ? known : engine.sync_guid();
}

}  // namespace

std::optional<std::u16string> SuggestionText(const AutocompleteMatch& match,
                                             std::u16string_view default_keyword) {
  // Only the engine's own strings: the typed query itself and past
  // searches are rows the bar makes on its own.
  if (match.type != omnibox::AutocompleteMatchType::kSearchSuggest &&
      match.type != omnibox::AutocompleteMatchType::kSearchSuggestEntity &&
      match.type != omnibox::AutocompleteMatchType::kSearchSuggestTail &&
      match.type != omnibox::AutocompleteMatchType::kSearchSuggestPersonalized) {
    return std::nullopt;
  }
  if (default_keyword.empty() || match.keyword != default_keyword) {
    return std::nullopt;
  }
  if (match.search_terms_args && !match.search_terms_args->search_terms.empty()) {
    return match.search_terms_args->search_terms;
  }
  return match.fill_into_edit;
}

namespace {

// The profile's engines the bar and Settings offer: Chromium's prepopulated ones, the ones the user added (a keyword a
// visited site left behind is not active) and the current default. CanMakeDefault() answers false for the engine that
// already is the default, so the current one is listed on its own, past the cap too.
std::vector<TemplateURL*> OfferedEngines(TemplateURLService* service) {
  std::vector<TemplateURL*> out;
  if (!service || !service->loaded()) {
    return out;
  }
  const TemplateURL* current = service->GetDefaultSearchProvider();
  for (TemplateURL* engine : service->GetTemplateURLs()) {
    const bool offered =
        engine->prepopulate_id() > 0 ||
        engine->is_active() == TemplateURLData::ActiveStatus::kTrue;
    if (engine == current) {
      if (out.size() == kMaxEngineRows) {
        out.back() = engine;
      } else {
        out.push_back(engine);
      }
    } else if (out.size() < kMaxEngineRows && offered &&
               engine->type() == TemplateURL::NORMAL &&
               service->CanMakeDefault(engine)) {
      out.push_back(engine);
    }
  }
  return out;
}

mojom::CallResultPtr WindowGone() {
  return ErrorResult(mojom::ErrorCode::kRejected, "the window is closing");
}

// Output<'command.execute'>: { ok: boolean; error?: 'stale' | 'invalid' | 'blocked-url' }.
mojom::CallResultPtr ExecuteOk() {
  return ValueResult(base::Value(base::DictValue().Set("ok", true)));
}

mojom::CallResultPtr ExecuteError(std::string_view error) {
  return ValueResult(
      base::Value(base::DictValue().Set("ok", false).Set("error", error)));
}

// Remembers that `typed` led to `url`: Chromium's shortcuts database, which the address bar fills the same way. Its rows
// go with the history they point at (Clear Browsing Data, a deleted entry), so nothing here outlives that. A private
// window has none.
void LearnPick(Profile* profile,
               const std::string& typed,
               const GURL& url,
               const std::string& title) {
  const std::u16string text = base::UTF8ToUTF16(typed);
  // The texts that never go to the engine (a scheme, credentials, an email address) are not kept either.
  if (profile->IsOffTheRecord() || !IsWebUrl(url) || !ShouldSuggest(text) ||
      profile->GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled)) {
    return;
  }
  scoped_refptr<ShortcutsBackend> backend =
      ShortcutsBackendFactory::GetForProfile(profile);
  if (!backend || !backend->initialized()) {
    return;
  }
  AutocompleteMatch match(nullptr, 0, /*deletable=*/true,
                          omnibox::AutocompleteMatchType::kHistoryUrl);
  match.destination_url = url;
  match.fill_into_edit = base::UTF8ToUTF16(url.spec());
  match.contents = match.fill_into_edit;
  match.contents_class = {{0, ACMatchClassification::URL}};
  match.description = base::UTF8ToUTF16(title);
  if (!match.description.empty()) {
    match.description_class = {{0, ACMatchClassification::NONE}};
  }
  match.transition = ui::PAGE_TRANSITION_TYPED;
  backend->AddOrUpdateShortcut(text, match);
}

// LearnedPick[] (src/shared/command/rank.ts): the pages picked for typed texts.
base::ListValue LearnedPicks(Profile* profile) {
  base::ListValue out;
  if (profile->IsOffTheRecord()) {
    return out;
  }
  scoped_refptr<ShortcutsBackend> backend =
      ShortcutsBackendFactory::GetForProfile(profile);
  if (!backend || !backend->initialized()) {
    return out;
  }
  std::vector<const ShortcutsDatabase::Shortcut*> picks;
  for (const auto& [text, shortcut] : backend->shortcuts_map()) {
    if (IsWebUrl(shortcut.match_core.destination_url)) {
      picks.push_back(&shortcut);
    }
  }
  std::ranges::sort(picks, std::ranges::greater(),
                    &ShortcutsDatabase::Shortcut::last_access_time);
  for (const ShortcutsDatabase::Shortcut* pick : picks) {
    if (out.size() == kMaxLearnedPicks) {
      break;
    }
    out.Append(base::DictValue()
                   .Set("text", RowTitle(pick->text, kMaxActionTitle))
                   .Set("url", pick->match_core.destination_url.spec())
                   .Set("hits", pick->number_of_hits));
  }
  return out;
}

ui::PageTransition TypedTransition() {
  return ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                   ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
}

}  // namespace

CluCommandHandler::CluCommandHandler(base::WeakPtr<CluWindowState> window,
                                     Profile* profile)
    : window_(std::move(window)), profile_(profile) {}

CluCommandHandler::~CluCommandHandler() {
  // A pending request still gets its answer: a dropped mojo callback on a live pipe is an error.
  FinishSuggest(/*with_results=*/false);
}

void CluCommandHandler::Open(mojom::CommandOpenInputPtr input,
                             OpenCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  switch (input->mode) {
    case mojom::CommandOpenInputMode::kNewTab:
      window_->OpenCommandBar(CommandBarMode::kNewTab);
      break;
    case mojom::CommandOpenInputMode::kEditUrl:
      window_->OpenCommandBar(CommandBarMode::kEditUrl);
      break;
    case mojom::CommandOpenInputMode::kMini:
      // Only a Mini window has a page for the bar to load into.
      if (window_->shell().is_mini()) {
        window_->OpenCommandBar(CommandBarMode::kMini);
      }
      break;
    case mojom::CommandOpenInputMode::kAsk:
      window_->OpenCommandBar(CommandBarMode::kAsk);
      break;
    case mojom::CommandOpenInputMode::kSplitAdd:
      // The chosen result opens as a pane beside the page on screen.
      window_->OpenCommandBar(CommandBarMode::kSplitAdd);
      break;
  }
  std::move(callback).Run(NullResult());
}

void CluCommandHandler::Close(mojom::CommandCloseInputPtr input,
                              CloseCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // A stale session id closes nothing.
  const std::optional<CommandSessionSnapshot>& session =
      window_->command_session();
  if (session && session->session_id == input->session_id) {
    window_->CloseCommandBar();
  }
  std::move(callback).Run(NullResult());
}

void CluCommandHandler::Execute(mojom::CommandExecuteInputPtr input,
                                ExecuteCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const std::optional<CommandSessionSnapshot>& current =
      window_->command_session();
  if (!current || current->session_id != input->session_id) {
    std::move(callback).Run(ExecuteError("stale"));
    return;
  }
  // Closing the bar ends the session, so keep a copy.
  const CommandSessionSnapshot session = *current;
  // Option+Enter, or any result of the split-add bar: the page opens beside the
  // one on screen.
  const bool split =
      input->disposition == mojom::CommandExecuteInputDisposition::kSplit ||
      session.mode == "split-add";
  const bool new_tab =
      input->disposition == mojom::CommandExecuteInputDisposition::kNewTab;
  const mojom::CommandResult& result = *input->result;

  // What is typed in a space that keeps no history leaves no trace.
  const bool learns =
      !CluSpaceHistoryGuard::SpaceKeepsNoHistory(window_->space_id());

  // The overlay's classification is never trusted: every URL is checked again here.
  GURL url;
  if (result.is_navigate()) {
    // rio://settings and the other rio:// aliases load their chrome:// page.
    url = ResolveCluUrl(GURL(result.get_navigate()->url));
    if (!IsTypedUrlAllowed(url)) {
      // The bar stays open on its text; the toast says why nothing happened.
      window_->ShowToast("This address can't be opened", std::nullopt,
                         base::Milliseconds(1500));
      std::move(callback).Run(ExecuteError("blocked-url"));
      return;
    }
  } else if (result.is_search()) {
    const std::string query(base::TrimWhitespaceASCII(
        result.get_search()->query, base::TRIM_ALL));
    // The profile's engine, read now: the row's engine_id only labels it.
    url = query.empty() ? GURL() : SearchUrl(query);
    if (!url.is_valid()) {
      std::move(callback).Run(ExecuteError("invalid"));
      return;
    }
  } else if (result.is_history()) {
    url = GURL(result.get_history()->url);
    if (!IsWebUrl(url)) {
      std::move(callback).Run(ExecuteError("blocked-url"));
      return;
    }
    if (learns) {
      LearnPick(profile_, input->input, url, result.get_history()->title);
    }
  } else if (result.is_tab()) {
    const mojom::CommandResultTab& row = *result.get_tab();
    const TabNode* node =
        window_->model() ? window_->model()->tree().Get(row.tab_id) : nullptr;
    // Nor does a page of such a space.
    if (learns && node &&
        !CluSpaceHistoryGuard::SpaceKeepsNoHistory(node->space_id)) {
      LearnPick(profile_, input->input, GURL(row.url), row.title);
    }
    if (split && window_->model() && window_->model()->tree().Get(row.tab_id)) {
      window_->CloseCommandBarForResult();
      const bool ok =
          window_->multitask()
                            .OpenRowInSplit(row.tab_id, session.split_edge)
                            .has_value();
      window_->FocusActivePage();
      std::move(callback).Run(ok ? ExecuteOk() : ExecuteError("invalid"));
      return;
    }
    if (!new_tab) {
      // A row without a page, or one another window shows, switches too: ActivateRow() loads or moves its page.
      if (window_->model() && window_->model()->tree().Get(row.tab_id)) {
        window_->CloseCommandBarForResult();
        if (window_->ActivateRow(row.tab_id)) {
          window_->FocusActivePage();
          std::move(callback).Run(ExecuteOk());
          return;
        }
      } else if (tabs::TabInterface* tab = window_->FindTab(row.tab_id)) {
        window_->CloseCommandBarForResult();
        window_->ActivateTab(tab);
        window_->FocusActivePage();
        std::move(callback).Run(ExecuteOk());
        return;
      }
    }
    // The tab closed since the list rendered: its URL opens in a new tab instead.
    url = ResolveCluUrl(GURL(row.url));
    if (!IsTypedUrlAllowed(url)) {
      std::move(callback).Run(ExecuteError("blocked-url"));
      return;
    }
    window_->CloseCommandBarForResult();
    OpenUrl(session, url, /*new_tab=*/true);
    window_->FocusActivePage();
    std::move(callback).Run(ExecuteOk());
    return;
  } else if (result.is_reload()) {
    tabs::TabInterface* target =
        session.target_tab_id ? window_->FindTab(*session.target_tab_id)
                              : nullptr;
    if (!target || result.get_reload()->tab_id != *session.target_tab_id) {
      std::move(callback).Run(ExecuteError("invalid"));
      return;
    }
    window_->CloseCommandBarForResult();
    window_->Reload(target, /*bypass_cache=*/false);
    window_->FocusActivePage();
    std::move(callback).Run(ExecuteOk());
    return;
  } else if (result.is_command()) {
    // Only palette commands this window can run now: what command.actions listed.
    const std::string id = result.get_command()->id;
    const CommandSpec* spec = FindCommand(id);
    if (!spec || !spec->palette || spec->variant == CommandVariant::kMini ||
        !window_->CanRunCommand(id)) {
      std::move(callback).Run(ExecuteError("invalid"));
      return;
    }
    // Page commands (Reload Page, Find in Page) act on the page under the bar, as they would from the menu.
    window_->CloseCommandBarForResult();
    window_->RunCommand(id);
    std::move(callback).Run(ExecuteOk());
    return;
  } else if (result.is_provided()) {
    // RunProvided() closes the bar once the token checks out; a stale token keeps it open.
    const mojom::CommandResultProvided& row = *result.get_provided();
    std::move(callback).Run(RunProvided(row.provider_id, row.token)
                                ? ExecuteOk()
                                : ExecuteError("invalid"));
    return;
  } else {
    // Any other action kind is invalid: palette commands and providers cover those rows.
    std::move(callback).Run(ExecuteError("invalid"));
    return;
  }

  window_->CloseCommandBarForResult();
  if (split && !window_->shell().is_mini()) {
    std::ignore =
        window_->multitask().OpenUrlInSplit(url, session.split_edge);
  } else {
    OpenUrl(session, url, new_tab);
  }
  // Like an address bar, a page result leaves focus on the page it loads in.
  window_->FocusActivePage();
  std::move(callback).Run(ExecuteOk());
}

void CluCommandHandler::Suggest(mojom::CommandSuggestInputPtr input,
                                SuggestCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // Only the newest request gets matches; the bar drops older answers anyway.
  FinishSuggest(/*with_results=*/false);
  pending_request_id_ = input->request_id;
  pending_session_id_ = input->session_id;
  pending_callback_ = std::move(callback);

  const std::optional<CommandSessionSnapshot>& session =
      window_->command_session();
  // Input that must not leave the machine (a scheme, credentials, an email address) asks the engine nothing.
  if (!session || session->session_id != input->session_id ||
      !ShouldSuggest(base::UTF8ToUTF16(input->query))) {
    FinishSuggest(/*with_results=*/false);
    return;
  }
  if (!controller_) {
    controller_ = std::make_unique<AutocompleteController>(
        std::make_unique<ChromeAutocompleteProviderClient>(profile_),
        AutocompleteControllerConfig{
            .provider_types =
                AutocompleteClassifier::DefaultOmniboxProviders()});
    controller_observation_.Observe(controller_.get());
  }
  AutocompleteInput autocomplete_input(
      base::UTF8ToUTF16(input->query), metrics::OmniboxEventProto::OTHER,
      ChromeAutocompleteSchemeClassifier(profile_));
  autocomplete_input.set_prevent_inline_autocomplete(true);
  // "bing.com harbor" is a search for those words on the default engine, never keyword mode on another engine.
  autocomplete_input.set_allow_exact_keyword_match(false);
  controller_->Start(autocomplete_input);
  if (controller_->done()) {
    FinishSuggest(/*with_results=*/true);
    return;
  }
  if (pending_callback_) {
    suggest_timeout_.Start(
        FROM_HERE, kSuggestTimeout,
        base::BindOnce(&CluCommandHandler::FinishSuggest,
                       base::Unretained(this), /*with_results=*/true));
  }
}

void CluCommandHandler::OnResultChanged(AutocompleteController* controller,
                                        bool default_match_changed) {
  if (pending_callback_ && controller->done()) {
    FinishSuggest(/*with_results=*/true);
  }
}

void CluCommandHandler::FinishSuggest(bool with_results) {
  if (!pending_callback_) {
    return;
  }
  suggest_timeout_.Stop();
  base::ListValue items;
  const bool session_live =
      window_ && window_->command_session() &&
      window_->command_session()->session_id == pending_session_id_;
  if (with_results && controller_ && session_live) {
    std::vector<std::u16string> raw;
    TemplateURLService* service =
        TemplateURLServiceFactory::GetForProfile(profile_);
    const TemplateURL* engine =
        service ? service->GetDefaultSearchProvider() : nullptr;
    const std::u16string keyword = engine ? engine->keyword() : u"";
    for (const AutocompleteMatch& match : controller_->result()) {
      if (std::optional<std::u16string> text = SuggestionText(match, keyword)) {
        raw.push_back(std::move(*text));
      }
    }
    for (std::u16string& text : CleanSuggestions(raw)) {
      items.Append(std::move(text));
    }
  }
  const double request_id = pending_request_id_.value_or(0);
  pending_request_id_.reset();
  pending_session_id_.clear();
  std::move(pending_callback_)
      .Run(ValueResult(base::Value(base::DictValue()
                                       .Set("requestId", request_id)
                                       .Set("items", std::move(items)))));
}

GURL CluCommandHandler::SearchUrl(const std::string& query) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile_);
  const TemplateURL* engine =
      service ? service->GetDefaultSearchProvider() : nullptr;
  if (!engine) {
    return GURL();
  }
  return GURL(engine->url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(base::UTF8ToUTF16(query)),
      service->search_terms_data()));
}

void CluCommandHandler::OpenUrl(const CommandSessionSnapshot& session,
                                const GURL& url,
                                bool new_tab) {
  tabs::TabInterface* target =
      session.mode == "edit-url" && session.target_tab_id
          ? window_->FindTab(*session.target_tab_id)
          : nullptr;
  // A Mini window's bar loads its one page (Cmd+Option+N).
  if (session.mode == "mini" && window_->shell().is_mini()) {
    target = window_->ActiveTab();
    new_tab = false;
  }
  // The bar edited a Peek's URL: the page opens in a Peek over the same row. A page a Peek cannot show, or a row that
  // went meanwhile, opens as a tab.
  if (!new_tab && session.mode == "edit-url" && session.peek_row_id &&
      IsPeekableUrl(url) && window_->FindTab(*session.peek_row_id)) {
    window_->multitask().peek().Open(*session.peek_row_id, url,
                                     content::Referrer());
    return;
  }
  if (!new_tab && target) {
    content::WebContents* contents = target->GetContents();
    // Enter on the unchanged URL reloads.
    if (contents->GetVisibleURL() == url) {
      window_->Reload(target, /*bypass_cache=*/false);
      return;
    }
    NavigateParams params(window_->browser(), url, TypedTransition());
    params.disposition = WindowOpenDisposition::kCurrentTab;
    params.source_contents = contents;
    Navigate(&params);
    return;
  }
  NavigateParams params(window_->browser(), url, TypedTransition());
  params.disposition = WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  CluModelService* model = window_->model();
  if (session.group_id.empty() || !model ||
      !params.navigated_or_inserted_contents) {
    return;
  }
  // The group may be gone, or the page may have come to the front in a row of its own: then it stays where it is.
  if (model->mutable_tree()
          .AddToGroup(session.group_id,
                      {CluTabId::Get(params.navigated_or_inserted_contents)},
                      model->NowMs())
          .has_value()) {
    model->Commit();
  }
}

bool SetDefaultSearchEngine(Profile* profile, std::string_view engine_id) {
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  for (TemplateURL* engine : OfferedEngines(service)) {
    if (engine_id == EngineSettingId(*engine, *service)) {
      if (engine != service->GetDefaultSearchProvider()) {
        service->SetUserSelectedDefaultSearchProvider(engine);
      }
      return true;
    }
  }
  return false;
}

std::vector<SearchEngineInfo> SearchEngineChoices(Profile* profile) {
  std::vector<SearchEngineInfo> out;
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  for (TemplateURL* engine : OfferedEngines(service)) {
    out.push_back({.id = EngineSettingId(*engine, *service),
                   .name = RowTitle(engine->short_name(), kMaxEngineName),
                   .site = SearchUrl(*engine, *service).GetHost(),
                   .own = IsOwnEngine(*engine)});
  }
  return out;
}

base::expected<std::string, std::string> AddSearchEngine(
    Profile* profile,
    std::string_view name,
    std::string_view url) {
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  if (!service || !service->loaded()) {
    return base::unexpected("engine-url");
  }
  // Rio's rule on top of Chromium's: a web address, never javascript: or a file, and the words must go somewhere.
  const std::string typed(url);
  const std::string fixed =
      GetFixedUpSearchEngineUrl(typed, service->search_terms_data());
  if (fixed.empty() || !IsSearchEngineURLValidToUse(typed, service, nullptr)) {
    return base::unexpected("engine-url");
  }
  TemplateURLData data;
  data.SetURL(fixed);
  const GURL address = SearchUrl(TemplateURL(data), *service);
  if (!TemplateURL(data).SupportsReplacement(service->search_terms_data()) ||
      !address.SchemeIsHTTPOrHTTPS() || !address.has_host()) {
    return base::unexpected("engine-url");
  }
  // One more than the picker shows would be added and never seen.
  if (OfferedEngines(service).size() >= kMaxEngineRows) {
    return base::unexpected("engine-cap");
  }
  // Chromium wants a keyword no other engine has. Rio's bar never asks for one, so it is the host, numbered when taken.
  const std::u16string host = base::UTF8ToUTF16(address.GetHost());
  std::u16string keyword = host;
  for (int n = 2; !IsSearchEngineKeywordValidToUse(keyword, service, nullptr);
       ++n) {
    keyword = base::StrCat({host, u"-", base::NumberToString16(n)});
  }
  const std::u16string title =
      base::CollapseWhitespace(base::UTF8ToUTF16(name), true);
  data.SetShortName(title.empty() ? host : title);
  data.SetKeyword(keyword);
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  const TemplateURL* added = service->Add(std::make_unique<TemplateURL>(data));
  if (!added) {
    return base::unexpected("engine-url");
  }
  return base::ok(EngineSettingId(*added, *service));
}

std::optional<std::string> RemoveSearchEngine(Profile* profile,
                                              std::string_view engine_id) {
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  for (TemplateURL* engine : OfferedEngines(service)) {
    if (!IsOwnEngine(*engine) ||
        engine_id != EngineSettingId(*engine, *service)) {
      continue;
    }
    if (engine == service->GetDefaultSearchProvider()) {
      return "engine-in-use";
    }
    service->Remove(engine);
    return std::nullopt;
  }
  return "no-engine";
}

void WhenSearchEnginesLoaded(Profile* profile, base::OnceClosure done) {
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  if (!service || service->loaded()) {
    std::move(done).Run();
    return;
  }
  // The callback owns its own subscription, so it goes with the service or once it ran.
  auto owned = std::make_unique<base::CallbackListSubscription>();
  base::CallbackListSubscription* subscription = owned.get();
  *subscription = service->RegisterOnLoadedCallback(base::BindOnce(
      [](std::unique_ptr<base::CallbackListSubscription>,
         base::OnceClosure done) { std::move(done).Run(); },
      std::move(owned), std::move(done)));
  service->Load();
}

SearchEngineInfo DefaultSearchEngine(Profile* profile) {
  SearchEngineInfo info;
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  const TemplateURL* engine =
      service ? service->GetDefaultSearchProvider() : nullptr;
  if (!engine) {
    return info;
  }
  info.id = EngineSettingId(*engine, *service);
  info.name = RowTitle(engine->short_name(), kMaxEngineName);
  return info;
}

void CluCommandHandler::SyncIndex(mojom::CommandSyncIndexInputPtr input,
                                  SyncIndexCallback callback) {
  auto answer = base::BindOnce(
      [](SyncIndexCallback callback, base::ListValue learned,
         IndexDelta delta) {
        base::Value value(delta.ToValue());
        value.GetDict().Set("learned", std::move(learned));
        std::move(callback).Run(ValueResult(std::move(value)));
      },
      std::move(callback), LearnedPicks(profile_));
  CluHistoryIndex* index = CluHistoryIndex::GetForProfile(profile_);
  if (!window_ || !index) {
    // A private window keeps no history rows: an empty, full index.
    IndexDelta none;
    none.full = true;
    std::move(answer).Run(std::move(none));
    return;
  }
  // The guard checked it is an integer in [0, 2^53 - 1].
  index->Sync(static_cast<int64_t>(input->since_rev), std::move(answer));
}

void CluCommandHandler::Actions(mojom::CommandActionsInputPtr input,
                                ActionsCallback callback) {
  // Only the live session gets rows.
  if (!window_ || !window_->command_session() ||
      window_->command_session()->session_id != input->session_id) {
    std::move(callback).Run(ValueResult(base::Value(base::ListValue())));
    return;
  }
  std::move(callback).Run(ValueResult(base::Value(ActionRows())));
}

void CluCommandHandler::DeleteEntry(mojom::CommandDeleteEntryInputPtr input,
                                    DeleteEntryCallback callback) {
  // History only holds web pages; the exact stored URL is the key.
  const GURL url(input->url);
  if (!IsWebUrl(url) || url.IsAboutBlank()) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kBadPayload, "not a history URL"));
    return;
  }
  // The AllowDeletingBrowserHistory policy holds here as in every Chromium deletion path.
  if (!profile_->GetPrefs()->GetBoolean(prefs::kAllowDeletingBrowserHistory)) {
    std::move(callback).Run(ErrorResult(mojom::ErrorCode::kNotAllowed,
                                        "history deletion is off"));
    return;
  }
  if (CluHistoryIndex* index = CluHistoryIndex::GetForProfile(profile_)) {
    index->Delete(url);
  }
  std::move(callback).Run(NullResult());
}

void CluCommandHandler::CopyUrl(mojom::CommandCopyUrlInputPtr input,
                                CopyUrlCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const bool markdown =
      input->format == mojom::CommandCopyUrlInputFormat::kMarkdown;
  const std::optional<std::string> copied =
      window_->CopyUrl(input->tab_id, markdown);
  std::move(callback).Run(ValueResult(base::Value(base::DictValue().Set(
      "copied", copied ? base::Value(*copied) : base::Value()))));
}

// Skills (beta.skills): the skill reads the target tab's text (or selection). Short text goes to the on-device model;
// longer text comes back as `handoff`, which the bar sends to the Ask assistant only when the user confirms. A Mac
// without the model answers `no-model`, a failed or slow run `failed`.
void CluCommandHandler::RunSkill(mojom::CommandRunSkillInputPtr input,
                                 RunSkillCallback callback) {
  auto status = [](const char* value) {
    return ValueResult(base::Value(base::DictValue().Set("status", value)));
  };
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (!BetaSwitchOn(kBetaSkillsKey)) {
    std::move(callback).Run(status("off"));
    return;
  }
  const std::optional<CommandSessionSnapshot>& session =
      window_->command_session();
  if (!session || session->session_id != input->session_id) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "stale session"));
    return;
  }
  const std::string prompt(
      base::TrimWhitespaceASCII(input->prompt, base::TRIM_ALL));
  if (prompt.empty()) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kBadPayload, "empty prompt"));
    return;
  }
  tabs::TabInterface* tab =
      session->target_tab_id ? window_->FindTab(*session->target_tab_id)
                             : window_->browser()->GetActiveTabInterface();
  content::WebContents* page = tab ? tab->GetContents() : nullptr;
  if (!page || !IsWebUrl(page->GetLastCommittedURL())) {
    std::move(callback).Run(status("empty"));
    return;
  }
  const bool selection =
      input->skill_id == mojom::CommandRunSkillInputSkillId::kTranslate;
  ReadPageText(
      page, selection,
      base::BindOnce(
          [](std::string prompt, std::string title, RunSkillCallback callback,
             std::string text) {
            auto reply = [](const char* value, std::string text) {
              return ValueResult(base::Value(base::DictValue()
                                                 .Set("status", value)
                                                 .Set("text", std::move(text))));
            };
            if (text.empty()) {
              std::move(callback).Run(ValueResult(
                  base::Value(base::DictValue().Set("status", "empty"))));
              return;
            }
            if (!SkillFitsModel(text)) {
              std::move(callback).Run(reply("handoff", std::move(text)));
              return;
            }
            AskOnDeviceModelWithStatus(
                {"skill", prompt, title, text},
                base::BindOnce(
                    [](RunSkillCallback callback, AiAnswer answer) {
                      // Without the model (or when it failed) the bar says so; the page never leaves the Mac
                      // unless the user picks the assistant.
                      if (answer.status != AiStatus::kAnswer) {
                        std::move(callback).Run(ValueResult(base::Value(
                            base::DictValue().Set(
                                "status", answer.status == AiStatus::kNoModel
                                              ? "no-model"
                                              : "failed"))));
                        return;
                      }
                      std::string lines = SkillAnswerLines(answer.text);
                      std::move(callback).Run(ValueResult(base::Value(
                          lines.empty()
                              ? base::DictValue().Set("status", "failed")
                              : base::DictValue()
                                    .Set("status", "answer")
                                    .Set("text", std::move(lines)))));
                    },
                    std::move(callback)));
          },
          prompt, base::UTF16ToUTF8(page->GetTitle()), std::move(callback)));
}

// Ask this page (beta.askOnPage): the find bar's row asks the on-device model about the active page.
void CluCommandHandler::AskPage(mojom::CommandAskPageInputPtr input,
                                AskPageCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (!BetaSwitchOn(kBetaAskOnPageKey)) {
    std::move(callback).Run(ValueResult(
        base::Value(base::DictValue().Set("status", "off"))));
    return;
  }
  const std::string question(
      base::TrimWhitespaceASCII(input->question, base::TRIM_ALL));
  if (question.empty()) {
    std::move(callback).Run(ValueResult(
        base::Value(base::DictValue().Set("status", "empty"))));
    return;
  }
  window_->ask_page().Ask(
      question, base::BindOnce(
                    [](AskPageCallback callback, std::string status,
                       std::optional<PageAnswer> answer) {
                      if (!answer) {
                        std::move(callback).Run(ValueResult(base::Value(
                            base::DictValue().Set("status", status))));
                        return;
                      }
                      std::move(callback).Run(ValueResult(base::Value(
                          base::DictValue()
                              .Set("status", "answer")
                              .Set("text", std::move(answer->text))
                              .Set("quote", std::move(answer->quote)))));
                    },
                    std::move(callback)));
}

void CluCommandHandler::ShowOnPage(mojom::CommandShowOnPageInputPtr input,
                                   ShowOnPageCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(window_->ask_page().ShowOnPage(input->quote)
                              ? NullResult()
                              : RejectedResult("not-shown"));
}

base::ListValue CluCommandHandler::ActionRows() {
  base::ListValue rows;
  if (!window_) {
    return rows;
  }
  for (const CommandSpec& spec : CommandTable()) {
    if (!spec.palette || spec.variant == CommandVariant::kMini ||
        !window_->CanRunCommand(spec.id)) {
      continue;
    }
    // Aliases and the chord come from the overlay's own copy of the table.
    rows.Append(base::DictValue().Set("id", spec.id).Set("title", spec.title));
  }
  AppendProviderRows(rows);
  return rows;
}

void CluCommandHandler::AppendProviderRows(base::ListValue& rows) {
  // A private window has one space and keeps the profile's engine as it is.
  if (window_->is_private() || !window_->model()) {
    return;
  }
  const std::vector<SpaceEntry>& spaces =
      CluSpacesService::Get()->list().spaces();

  const auto row_name = [](const SpaceEntry& space) {
    return space.name.empty() ? std::u16string(u"Untitled")
                              : base::UTF8ToUTF16(space.name).substr(
                                    0, kMaxSpaceNameInRow);
  };

  // "Switch to <space>" for every space but the one the window shows.
  for (const SpaceEntry& space : spaces) {
    if (space.id == window_->space_id()) {
      continue;
    }
    rows.Append(ProviderRow(
        kSpacesProvider, space.id,
        RowTitle(base::UTF8ToUTF16("Switch to " + space.name),
                 kMaxActionTitle),
        std::nullopt));
  }

  // "Move tab to <space>" for every space but the active row's.
  const std::string active = window_->ActiveRowId();
  const TabNode* row = active.empty() ? nullptr
                                      : window_->model()->tree().Get(active);
  if (row) {
    const std::string from =
        row->space_id.empty() ? window_->space_id() : row->space_id;
    for (const SpaceEntry& space : spaces) {
      if (space.id == from) {
        continue;
      }
      rows.Append(ProviderRow(
          kMoveTabProvider, space.id,
          RowTitle(u"Move tab to " + row_name(space), kMaxActionTitle),
          std::nullopt));
    }
  }

  // "Open in <space>": the page as a new tab there, for every space but the one the window shows.
  const tabs::TabInterface* tab = window_->ActiveTab();
  if (tab && IsWebUrl(tab->GetContents()->GetLastCommittedURL())) {
    for (const SpaceEntry& space :
         LinkSpaceDestinations(spaces, window_->space_id())) {
      rows.Append(ProviderRow(
          kOpenInSpaceProvider, space.id,
          RowTitle(u"Open in " + row_name(space), kMaxActionTitle),
          std::nullopt));
    }
  }

  // "Run <extension>": what a click on its toolbar button does, for the extensions that work on this page.
  for (const auto& [id, name] : RunnableExtensions(
           window_->browser(), profile_, tab ? tab->GetContents() : nullptr)) {
    rows.Append(ProviderRow(kExtensionProvider, id,
                            RowTitle(u"Run " + name, kMaxActionTitle),
                            "Extension"));
  }

  // "Set search engine: <name>" for the profile's engines (Chromium's own, per profile).
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile_);
  const TemplateURL* current =
      service ? service->GetDefaultSearchProvider() : nullptr;
  for (TemplateURL* engine : OfferedEngines(service)) {
    rows.Append(ProviderRow(
        kEngineProvider, base::NumberToString(engine->id().value()),
        RowTitle(u"Set search engine: " + engine->short_name(),
                 kMaxActionTitle),
        engine == current ? std::optional<std::string>("Current")
                          : std::nullopt));
  }
}

bool CluCommandHandler::RunProvided(std::string_view provider_id,
                                    std::string_view token) {
  if (!window_ || window_->is_private() || !window_->model() ||
      token.empty()) {
    return false;
  }
  const CluSpaceList& list = CluSpacesService::Get()->list();
  if (provider_id == kSpacesProvider) {
    const SpaceEntry* space = list.FindSpace(token);
    if (!space || space->id == window_->space_id()) {
      return false;
    }
    window_->CloseCommandBarForResult();
    space_actions::SwitchWindow(window_.get(),
                                SwitchTarget{.space_id = space->id});
    return true;
  }
  if (provider_id == kMoveTabProvider) {
    if (!space_actions::CanMoveActiveRowTo(window_.get(), token)) {
      return false;
    }
    window_->CloseCommandBarForResult();
    space_actions::MoveActiveRowTo(window_.get(), std::string(token));
    return true;
  }
  if (provider_id == kOpenInSpaceProvider) {
    const tabs::TabInterface* tab = window_->ActiveTab();
    const SpaceEntry* space = list.FindSpace(token);
    const GURL url = tab ? tab->GetContents()->GetLastCommittedURL() : GURL();
    if (!space || space->id == window_->space_id() || !IsWebUrl(url)) {
      return false;
    }
    window_->CloseCommandBarForResult();
    OpenLinkInSpace(window_, space->id, url);
    return true;
  }
  if (provider_id == kExtensionProvider) {
    const std::string id(token);
    if (!IsListedExtension(profile_, id)) {
      return false;
    }
    window_->CloseCommandBarForResult();
    return RunExtensionAction(window_->browser(), id);
  }
  if (provider_id == kEngineProvider) {
    int64_t id = 0;
    if (!base::StringToInt64(token, &id)) {
      return false;
    }
    TemplateURLService* service =
        TemplateURLServiceFactory::GetForProfile(profile_);
    for (TemplateURL* engine : OfferedEngines(service)) {
      if (engine->id() == TemplateURLID(id)) {
        window_->CloseCommandBarForResult();
        if (engine == service->GetDefaultSearchProvider()) {
          return true;
        }
        service->SetUserSelectedDefaultSearchProvider(engine);
        window_->MarkDirty();
        return true;
      }
    }
    return false;
  }
  return false;
}

}  // namespace clu
