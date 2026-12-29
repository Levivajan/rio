// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_ASK_PAGE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_ASK_PAGE_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "clu/browser/ai/clu_ai_skills.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "components/find_in_page/find_result_observer.h"
#include "components/find_in_page/find_tab_helper.h"

class TabStripModel;

namespace content {
class WebContents;
}

namespace clu {

class CluWindowState;

// A beta switch of the app settings New features (beta) tab: on only when stored as true.
bool BetaSwitchOn(const char* key);

// The page's text (or its selection with `selection`) read in an isolated world so the page's scripts cannot see or
// change the call, cut to kMaxPageText; "" for a page without text or one that went away.
void ReadPageText(content::WebContents* contents,
                  bool selection,
                  base::OnceCallback<void(std::string)> done);

// Ask this page (beta.askOnPage): while the find bar (Cmd+F) holds a question the page does not
// contain, one "Ask this page" row shows under it (the overlay's "ask-page" surface); the row asks Apple's on-device
// model about the page's text (command.askPage) and its "Show on page" finds the sentence the answer came from
// (command.showOnPage). With the switch off it observes nothing. One per window.
class CluAskPage : public CluAppSettings::Observer,
                   public TabStripModelObserver,
                   public find_in_page::FindResultObserver {
 public:
  // `status` is command.askPage's: "answer" (with the answer), "no-model" (none on this Mac), "failed" (this question
  // failed or timed out), "empty" (no page text, or not the tab the row was offered on) or "off".
  using AnswerCallback =
      base::OnceCallback<void(std::string status, std::optional<PageAnswer>)>;

  explicit CluAskPage(CluWindowState& window);
  CluAskPage(const CluAskPage&) = delete;
  CluAskPage& operator=(const CluAskPage&) = delete;
  ~CluAskPage() override;

  // Starts or stops watching the find bar as beta.askOnPage says.
  void Sync();

  // command.askPage: the model's answer about the page the row was offered on, while it is the active page.
  void Ask(const std::string& question, AnswerCallback done);
  // command.showOnPage: finds `quote` on the asked page, while it is the active page, and scrolls to it.
  bool ShowOnPage(const std::string& quote);

  // The question the row was last offered for (tests).
  const std::u16string& offered_for_testing() const { return offered_; }
  // Tests: as if rio-ai probe answered.
  void set_model_available_for_testing(bool available) {
    model_ = available ? Model::kAvailable : Model::kMissing;
  }
  // Tests: the find bar check an open row runs every kWatchEvery.
  void WatchRowForTesting() { WatchRow(); }

 private:
  // CluAppSettings::Observer:
  void OnAppSettingsChanged() override;
  // TabStripModelObserver:
  void OnTabStripModelChanged(TabStripModel* tab_strip_model,
                              const TabStripModelChange& change,
                              const TabStripSelectionChange& selection) override;
  void OnTabStripModelDestroyed(TabStripModel* tab_strip_model) override;
  // find_in_page::FindResultObserver:
  void OnFindResultAvailable(content::WebContents* web_contents) override;
  void OnFindTabHelperDestroyed(find_in_page::FindTabHelper* helper) override;

  void ObserveActivePage();
  // Opens the row when the find bar still shows the question it waited on.
  void MaybeOffer(std::u16string question);
  void OnPageText(std::string question,
                  base::WeakPtr<content::WebContents> asked,
                  AnswerCallback done,
                  std::string text);
  bool row_open() const;
  // Closes the row once the find bar hides, its text changes or the page is no longer the one asked about.
  void WatchRow();
  void CloseRow();
  bool IsAskedPage(content::WebContents* page) const;

  const raw_ref<CluWindowState> window_;
  base::ScopedObservation<CluAppSettings, CluAppSettings::Observer> settings_{
      this};
  base::ScopedObservation<find_in_page::FindTabHelper,
                          find_in_page::FindResultObserver>
      find_{this};
  // The row waits for a pause in typing, so it never flickers per key.
  base::OneShotTimer offer_timer_;
  base::RepeatingTimer watch_timer_;
  std::u16string offered_;
  // The tab the row was offered on: Ask and Show on page refuse any other.
  base::WeakPtr<content::WebContents> asked_page_;
  // AI rows hide without the model: probed once, and set missing only by rio-ai's exit 2.
  enum class Model { kUnknown, kProbing, kAvailable, kMissing };
  Model model_ = Model::kUnknown;
  base::WeakPtrFactory<CluAskPage> weak_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_ASK_PAGE_H_
