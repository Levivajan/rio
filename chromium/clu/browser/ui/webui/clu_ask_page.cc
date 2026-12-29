// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_ask_page.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "clu/browser/ai/clu_ai_client.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/find_in_page/find_types.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

namespace clu {

namespace {

// The pause in typing before the row shows.
constexpr base::TimeDelta kOfferDelay = base::Milliseconds(600);
// The row's width (the find bar's own width) and the find bar's height, in DIPs.
constexpr int kRowWidth = 330;
constexpr int kFindBarHeight = 40;
// The row's height: the offer, or an answer of up to six lines with its "Show on page" (askpage.css scrolls the rest).
constexpr int kRowHeight = 150;
// How often an open row checks that the find bar still shows its question on its tab.
constexpr base::TimeDelta kWatchEvery = base::Milliseconds(250);

content::WebContents* ActivePage(CluWindowState& window) {
  TabStripModel* tabs = window.browser()->GetTabStripModel();
  return tabs ? tabs->GetActiveWebContents() : nullptr;
}

}  // namespace

bool BetaSwitchOn(const char* key) {
  CluAppSettings* settings = CluAppSettings::Get();
  return settings && settings->GetBool(key);
}

void ReadPageText(content::WebContents* contents,
                  bool selection,
                  base::OnceCallback<void(std::string)> done) {
  // A sad tab or a renderer that is not live never answers the script.
  if (!contents || !contents->GetPrimaryMainFrame() ||
      !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    std::move(done).Run(std::string());
    return;
  }
  const std::u16string script =
      selection ? u"String(getSelection() || '').slice(0, 20000)"
                : u"(document.body ? document.body.innerText : '')"
                  u".slice(0, 20000)";
  // Chromium drops the callback unrun when the frame goes away during the read (a crash, the document replaced); the
  // wrapper answers "" then, so every skill and question still gets its reply.
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      script,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(base::BindOnce(
          [](base::OnceCallback<void(std::string)> done, base::Value text) {
            std::string out = text.is_string() ? text.GetString() : "";
            base::TruncateUTF8ToByteSize(out, kMaxPageText * 3, &out);
            std::move(done).Run(std::string(
                base::TrimWhitespaceASCII(out, base::TRIM_ALL)));
          },
          std::move(done)), base::Value()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

CluAskPage::CluAskPage(CluWindowState& window) : window_(window) {
  if (CluAppSettings* settings = CluAppSettings::Get()) {
    settings_.Observe(settings);
  }
  Sync();
}

CluAskPage::~CluAskPage() = default;

void CluAskPage::OnAppSettingsChanged() {
  Sync();
}

void CluAskPage::Sync() {
  const bool on = BetaSwitchOn(kBetaAskOnPageKey) && !window_->is_private();
  if (!on) {
    // Switched off: nothing observed, no row waiting or showing.
    offer_timer_.Stop();
    CloseRow();
    find_.Reset();
    TabStripModelObserver::StopObservingAll(this);
    offered_.clear();
    return;
  }
  // The row is offered only on a Mac whose model is available, asked once (rio-ai probe) without running the model.
  if (model_ == Model::kUnknown) {
    model_ = Model::kProbing;
    ProbeOnDeviceModel(base::BindOnce(
        [](base::WeakPtr<CluAskPage> self, bool available) {
          if (self && self->model_ == Model::kProbing) {
            self->model_ = available ? Model::kAvailable : Model::kMissing;
          }
        },
        weak_factory_.GetWeakPtr()));
  }
  TabStripModel* tabs = window_->browser()->GetTabStripModel();
  if (tabs && !TabStripModelObserver::IsObservingAny(this)) {
    tabs->AddObserver(this);
  }
  ObserveActivePage();
}

void CluAskPage::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (selection.active_tab_changed()) {
    // The row asks about the tab it was offered on; another tab closes it.
    CloseRow();
    ObserveActivePage();
  }
}

void CluAskPage::OnTabStripModelDestroyed(TabStripModel* tab_strip_model) {
  offer_timer_.Stop();
  CloseRow();
  find_.Reset();
  tab_strip_model->RemoveObserver(this);
}

void CluAskPage::ObserveActivePage() {
  offer_timer_.Stop();
  find_.Reset();
  content::WebContents* page = ActivePage(*window_);
  find_in_page::FindTabHelper* helper =
      page ? find_in_page::FindTabHelper::FromWebContents(page) : nullptr;
  if (helper) {
    find_.Observe(helper);
  }
}

void CluAskPage::OnFindTabHelperDestroyed(find_in_page::FindTabHelper* helper) {
  offer_timer_.Stop();
  CloseRow();
  find_.Reset();
}

void CluAskPage::OnFindResultAvailable(content::WebContents* web_contents) {
  find_in_page::FindTabHelper* helper =
      find_in_page::FindTabHelper::FromWebContents(web_contents);
  if (!helper || !helper->find_result().final_update()) {
    return;
  }
  const std::u16string question = helper->find_text();
  if (row_open()) {
    // Return (or Cmd+G) in the find bar finds the same text again: that asks. Other text closes the row.
    if (question == offered_ && web_contents == asked_page_.get()) {
      window_->AskRowGo();
      return;
    }
    CloseRow();
  }
  // Words the page holds are found as before; only a question it does not hold offers the row.
  if (model_ != Model::kAvailable ||
      helper->find_result().number_of_matches() != 0 ||
      !IsPageQuestion(question) || question == offered_) {
    offer_timer_.Stop();
    return;
  }
  offer_timer_.Start(FROM_HERE, kOfferDelay,
                     base::BindOnce(&CluAskPage::MaybeOffer,
                                    weak_factory_.GetWeakPtr(), question));
}

void CluAskPage::MaybeOffer(std::u16string question) {
  FindBarController* find = FindBarController::From(window_->browser());
  content::WebContents* page = ActivePage(*window_);
  if (!find || !find->HasFindBar() || !find->find_bar()->IsFindBarVisible() ||
      !page || find->web_contents() != page) {
    return;
  }
  find_in_page::FindTabHelper* helper =
      find_in_page::FindTabHelper::FromWebContents(page);
  if (!helper || helper->find_text() != question) {
    return;
  }
  // The row sits under the find bar, its right edge on the find bar's (window coordinates; the frame WebUI fills the
  // window).
  views::Widget* host = find->find_bar()->GetHostWidget();
  views::Widget* top = host ? host->GetTopLevelWidget() : nullptr;
  if (!host || !top || top == host) {
    return;
  }
  gfx::Rect bar = host->GetWindowBoundsInScreen();
  bar.Offset(-top->GetClientAreaBoundsInScreen().OffsetFromOrigin());
  if (bar.IsEmpty()) {
    return;
  }
  const gfx::Rect row(bar.right() - kRowWidth,
                      bar.y() + std::min(bar.height(), kFindBarHeight) + 4,
                      kRowWidth, kRowHeight);
  offered_ = question;
  asked_page_ = page->GetWeakPtr();
  window_->ShowAskRow(
      row, base::DictValue().Set("question", base::UTF16ToUTF8(question)));
  if (row_open()) {
    watch_timer_.Start(FROM_HERE, kWatchEvery,
                       base::BindRepeating(&CluAskPage::WatchRow,
                                           base::Unretained(this)));
  }
}

bool CluAskPage::row_open() const {
  return window_->AskRowOpen();
}

void CluAskPage::WatchRow() {
  if (!row_open()) {
    // Closed from the overlay (Esc, Show on page) or replaced by a hover card.
    watch_timer_.Stop();
    return;
  }
  // The find bar closing, its text changing or the page going away close the row.
  FindBarController* find = FindBarController::From(window_->browser());
  content::WebContents* page = ActivePage(*window_);
  find_in_page::FindTabHelper* helper =
      page ? find_in_page::FindTabHelper::FromWebContents(page) : nullptr;
  if (!find || !find->HasFindBar() || !find->find_bar()->IsFindBarVisible() ||
      !page || page != asked_page_.get() || !helper ||
      helper->find_text() != offered_) {
    CloseRow();
  }
}

void CluAskPage::CloseRow() {
  watch_timer_.Stop();
  window_->HideAskRow();
}

bool CluAskPage::IsAskedPage(content::WebContents* page) const {
  return page && page == asked_page_.get() && row_open();
}

void CluAskPage::Ask(const std::string& question, AnswerCallback done) {
  content::WebContents* page = ActivePage(*window_);
  if (!BetaSwitchOn(kBetaAskOnPageKey)) {
    std::move(done).Run("off", std::nullopt);
    return;
  }
  // Only the tab the row was offered on, while its row shows.
  if (!IsAskedPage(page)) {
    std::move(done).Run("empty", std::nullopt);
    return;
  }
  ReadPageText(page, /*selection=*/false,
               base::BindOnce(&CluAskPage::OnPageText,
                              weak_factory_.GetWeakPtr(), question,
                              asked_page_, std::move(done)));
}

void CluAskPage::OnPageText(std::string question,
                            base::WeakPtr<content::WebContents> asked,
                            AnswerCallback done,
                            std::string text) {
  content::WebContents* page = asked.get();
  if (text.empty() || !page || page != ActivePage(*window_)) {
    std::move(done).Run("empty", std::nullopt);
    return;
  }
  std::string model_text = text;
  base::TruncateUTF8ToByteSize(model_text, kMaxModelText * 3, &model_text);
  AskOnDeviceModelWithStatus(
      {"ask", question, base::UTF16ToUTF8(page->GetTitle()), model_text},
      base::BindOnce(
          [](base::WeakPtr<CluAskPage> self, std::string text,
             AnswerCallback done, AiAnswer answer) {
            // Only "no model on this Mac" (exit 2) stops the row; a timeout or a bad answer fails this one question.
            if (answer.status == AiStatus::kNoModel) {
              if (self) {
                self->model_ = Model::kMissing;
              }
              std::move(done).Run("no-model", std::nullopt);
              return;
            }
            std::optional<PageAnswer> parsed =
                answer.status == AiStatus::kAnswer
                    ? ParsePageAnswer(answer.text, text)
                    : std::nullopt;
            const char* status = parsed ? "answer" : "failed";
            std::move(done).Run(status, std::move(parsed));
          },
          weak_factory_.GetWeakPtr(), std::move(text), std::move(done)));
}

bool CluAskPage::ShowOnPage(const std::string& quote) {
  content::WebContents* page = ActivePage(*window_);
  // The sentence is on the tab the question was asked on, not one switched to since.
  if (!page || page != asked_page_.get()) {
    return false;
  }
  find_in_page::FindTabHelper* helper =
      find_in_page::FindTabHelper::FromWebContents(page);
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(quote, base::TRIM_ALL);
  if (!BetaSwitchOn(kBetaAskOnPageKey) || !helper || trimmed.empty() ||
      !base::IsStringUTF8(trimmed)) {
    return false;
  }
  // The find bar's question stays as typed; the page highlights and scrolls to the sentence.
  helper->StartFinding(base::UTF8ToUTF16(trimmed), /*forward_direction=*/true,
                       /*case_sensitive=*/false, /*find_match=*/true);
  return true;
}

}  // namespace clu
