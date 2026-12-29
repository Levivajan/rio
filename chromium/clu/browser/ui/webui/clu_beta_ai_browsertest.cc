// Copyright 2026 The Rio Authors. All rights reserved.

// Beta AI features: Skills in the command bar (beta.skills), Ask this page in the find bar (beta.askOnPage) and the
// Tidy Tabs preview (ai.tidyTabs). Test binaries carry no rio-ai, so every model call answers "no model": skills say
// no-model (the page never leaves for the Ask assistant on its own), Ask this page says no-model and the Tidy preview
// leaves the sidebar's rules to group by site. A test whose switch the registry does not know yet skips its
// switched-on half.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/ai/clu_ai_skills.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_ask_page.h"
#include "clu/browser/ui/webui/clu_command_bar.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/find_in_page/find_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "url/gurl.h"

namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

// CluWindowState's hover card slot, which the Ask this page row shares.
constexpr int kHoverSlot = 2;

// A value result's JSON as a dict; empty for an error.
base::DictValue Dict(const mojom::CallResultPtr& result) {
  if (!result || !result->is_value_json()) {
    return base::DictValue();
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(result->get_value_json(), base::JSON_PARSE_RFC);
  return value && value->is_dict() ? std::move(*value).TakeDict()
                                   : base::DictValue();
}

std::string Status(const mojom::CallResultPtr& result) {
  const base::DictValue dict = Dict(result);
  const std::string* status = dict.FindString("status");
  return status ? *status : std::string();
}

class CluBetaAiBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    handler_ = std::make_unique<CluCommandHandler>(window().GetWeakPtr(),
                                                   browser()->GetProfile());
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluCommandHandler& handler() { return *handler_; }

  // The switch, when the settings registry knows it (it refuses unknown keys).
  bool SetSwitch(const char* key, bool on) {
    if (!FindSetting(key) || !CluAppSettings::Get()) {
      return false;
    }
    CluAppSettings::Get()->SetGlobal(key, base::Value(on));
    return true;
  }

  // A shown, loaded Today row on the skill page.
  std::string OpenSkillPage() {
    base::expected<std::string, std::string> id = window().CreateRow(
        embedded_test_server()->GetURL("/ai/skill.html"), std::nullopt,
        /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    tabs::TabInterface* tab = window().FindTab(id.value());
    EXPECT_TRUE(tab && content::WaitForLoadStop(tab->GetContents()));
    return id.value();
  }

  content::WebContents* Page(const std::string& row) {
    tabs::TabInterface* tab = window().FindTab(row);
    return tab ? tab->GetContents() : nullptr;
  }

  mojom::CallResultPtr RunSkill(const std::string& session,
                                mojom::CommandRunSkillInputSkillId skill) {
    CallFuture done;
    handler().RunSkill(mojom::CommandRunSkillInput::New(
                           session, skill, "List the names on this page."),
                       done.GetCallback());
    return done.Take();
  }

  std::unique_ptr<CluCommandHandler> handler_;
};

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluBetaAiBrowserTest,
                       DISABLED_CluBetaSkillsFollowTheirSwitchAndSayNoModel) {
  OpenSkillPage();
  window().OpenCommandBar(CommandBarMode::kNewTab);
  ASSERT_TRUE(window().command_session());
  const std::string session = window().command_session()->session_id;

  // Off by default: nothing reads the page.
  if (!SetSwitch(kBetaSkillsKey, false)) {
    EXPECT_EQ(Status(RunSkill(session,
                              mojom::CommandRunSkillInputSkillId::kSummarize)),
              "off");
    return;
  }
  EXPECT_EQ(
      Status(RunSkill(session, mojom::CommandRunSkillInputSkillId::kSummarize)),
      "off");

  ASSERT_TRUE(SetSwitch(kBetaSkillsKey, true));
  // No rio-ai in this binary: the bar hears no-model, and no page text comes back to hand off.
  mojom::CallResultPtr missing = RunSkill(
      session, mojom::CommandRunSkillInputSkillId::kExtract);
  EXPECT_EQ(Status(missing), "no-model");
  EXPECT_FALSE(Dict(missing).FindString("text"));
  // Translate reads the selection: nothing is selected, so there is nothing to translate.
  EXPECT_EQ(
      Status(RunSkill(session, mojom::CommandRunSkillInputSkillId::kTranslate)),
      "empty");
  // A stale session runs nothing.
  mojom::CallResultPtr stale =
      RunSkill("6d0f3b7e-2a4c-4c1e-9f7a-1b2c3d4e5f60",
               mojom::CommandRunSkillInputSkillId::kSummarize);
  EXPECT_TRUE(stale->is_error());
  SetSwitch(kBetaSkillsKey, false);
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluBetaAiBrowserTest,
                       DISABLED_CluBetaAskThisPageOffersItsRowOnlyWhenSwitchedOn) {
  const std::string row = OpenSkillPage();
  content::WebContents* page = Page(row);
  ASSERT_TRUE(page);
  chrome::ExecuteCommand(browser(), IDC_FIND);
  FindBarController* find = FindBarController::From(browser());
  ASSERT_TRUE(find && find->find_bar()->IsFindBarVisible());
  find_in_page::FindTabHelper* helper =
      find_in_page::FindTabHelper::FromWebContents(page);
  ASSERT_TRUE(helper);
  auto find_text = [&](const std::u16string& text) {
    helper->StartFinding(text, /*forward_direction=*/true,
                         /*case_sensitive=*/false, /*find_match=*/true);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return helper->find_result().final_update() &&
             helper->last_completed_find_text() == text;
    }));
  };

  // Off: a question the page does not hold offers nothing.
  const bool known = SetSwitch(kBetaAskOnPageKey, false);
  find_text(u"can I get a refund on annual");
  base::RunLoop loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, loop.QuitClosure(), base::Seconds(1));
  loop.Run();
  EXPECT_TRUE(window().ask_page().offered_for_testing().empty());
  CallFuture off;
  handler().AskPage(mojom::CommandAskPageInput::New("refund?"),
                    off.GetCallback());
  EXPECT_EQ(Status(off.Get()), "off");
  if (!known) {
    return;
  }

  ASSERT_TRUE(SetSwitch(kBetaAskOnPageKey, true));
  // No rio-ai in this binary, so the probe finds no model; the test stands in for a Mac with one.
  window().ask_page().set_model_available_for_testing(true);
  // Words the page holds are found as before; a question it does not hold offers the row after a pause.
  find_text(u"Annual plans");
  find_text(u"is there a refund for teams");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().ask_page().offered_for_testing() ==
           u"is there a refund for teams";
  }));
  // The row is a passive surface under the find bar: no prompt, no top overlay, so the find bar keeps the keyboard.
  EXPECT_TRUE(window().AskRowOpen());
  EXPECT_FALSE(CluShell::From(browser())->IsOverlayVisible());
  EXPECT_TRUE(CluShell::From(browser())->IsPassiveVisible(kHoverSlot));
  // No rio-ai in this binary: the row says the model is missing.
  CallFuture asked;
  handler().AskPage(mojom::CommandAskPageInput::New("is there a refund?"),
                    asked.GetCallback());
  EXPECT_EQ(Status(asked.Get()), "no-model");
  // Show on page finds the sentence.
  CallFuture shown;
  handler().ShowOnPage(
      mojom::CommandShowOnPageInput::New("refunded pro rata within 30 days"),
      shown.GetCallback());
  EXPECT_TRUE(shown.Get()->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return helper->find_result().final_update() &&
           helper->find_result().number_of_matches() == 1;
  }));
  SetSwitch(kBetaAskOnPageKey, false);
}

// Review fixes: the row closes with its find text, its tab and its find bar, asks only about the tab it was offered
// on, and a crashed page still answers the skill.
// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluBetaAiBrowserTest,
                       DISABLED_CluBetaAskThisPageRowFollowsItsFindBarAndTab) {
  if (!SetSwitch(kBetaAskOnPageKey, true)) {
    return;
  }
  window().ask_page().set_model_available_for_testing(true);
  const std::string other = OpenSkillPage();
  const std::string row = OpenSkillPage();
  content::WebContents* page = Page(row);
  ASSERT_TRUE(page);
  chrome::ExecuteCommand(browser(), IDC_FIND);
  FindBarController* find = FindBarController::From(browser());
  ASSERT_TRUE(find && find->find_bar()->IsFindBarVisible());
  find_in_page::FindTabHelper* helper =
      find_in_page::FindTabHelper::FromWebContents(page);
  ASSERT_TRUE(helper);
  auto find_text = [&](const std::u16string& text) {
    helper->StartFinding(text, /*forward_direction=*/true,
                         /*case_sensitive=*/false, /*find_match=*/true);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return helper->find_result().final_update() &&
             helper->last_completed_find_text() == text;
    }));
  };
  auto offer = [&](const std::u16string& text) {
    find_text(text);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return window().ask_page().offered_for_testing() == text &&
             window().AskRowOpen();
    }));
  };

  // Typing on closes the row.
  offer(u"is there a refund for teams");
  find_text(u"is there a refund for teams of five");
  EXPECT_FALSE(window().AskRowOpen());

  // The find bar closing closes it.
  offer(u"who signs the invoices here");
  find->EndFindSession(find_in_page::SelectionAction::kKeep,
                       find_in_page::ResultAction::kKeep);
  window().ask_page().WatchRowForTesting();
  EXPECT_FALSE(window().AskRowOpen());

  // Another tab closes it, and Ask and Show on page refuse any tab but the one asked about.
  chrome::ExecuteCommand(browser(), IDC_FIND);
  offer(u"what does the team plan cost");
  ASSERT_TRUE(window().ActivateRow(other));
  EXPECT_FALSE(window().AskRowOpen());
  CallFuture asked;
  handler().AskPage(mojom::CommandAskPageInput::New("what does it cost?"),
                    asked.GetCallback());
  EXPECT_EQ(Status(asked.Get()), "empty");
  CallFuture shown;
  handler().ShowOnPage(
      mojom::CommandShowOnPageInput::New("refunded pro rata within 30 days"),
      shown.GetCallback());
  ASSERT_TRUE(shown.Get()->is_error());
  EXPECT_EQ(shown.Get()->get_error()->code, mojom::ErrorCode::kRejected);

  // A crashed page answers the skill instead of dropping its reply (which would close the overlay's pipe).
  ASSERT_TRUE(SetSwitch(kBetaSkillsKey, true));
  content::CrashTab(Page(other));
  window().OpenCommandBar(CommandBarMode::kNewTab);
  ASSERT_TRUE(window().command_session());
  EXPECT_EQ(Status(RunSkill(window().command_session()->session_id,
                            mojom::CommandRunSkillInputSkillId::kSummarize)),
            "empty");
  SetSwitch(kBetaSkillsKey, false);
  SetSwitch(kBetaAskOnPageKey, false);
}

IN_PROC_BROWSER_TEST_F(CluBetaAiBrowserTest,
                       CluBetaTidyPreviewMovesNothing) {
  std::vector<std::string> rows;
  for (int i = 0; i < 3; ++i) {
    rows.push_back(OpenSkillPage());
  }
  const std::string space = window().space_id();
  const std::vector<std::string> before = window().model()->tree().Today(space);
  CluTabsHandler tabs(window().GetWeakPtr());
  CallFuture previewed;
  tabs.TidyToday(mojom::TabsTidyTodayInput::New(space, /*preview=*/true),
                 previewed.GetCallback());
  // Without a model the sidebar's rules make the preview; either way nothing moved.
  const std::string status = Status(previewed.Get());
  EXPECT_TRUE(status == "no-model" || status == "preview") << status;
  EXPECT_EQ(window().model()->tree().Today(space), before);
}

}  // namespace
}  // namespace clu
