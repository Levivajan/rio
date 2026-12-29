// Copyright 2026 The Rio Authors. All rights reserved.

#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "url/gurl.h"

// A pinned dashboard.stripe.com tab stayed on Stripe's loading spinner. A heavy single page app draws only
// once its page is visible, a frame has run and its data has come back, so a page Rio leaves hidden while it is on
// screen never gets past its loading screen. render/spa.html boots that way; each test shows it on a path a pinned
// tab takes (opened, restored after a relaunch, woken from sleep, loaded while hidden, taken by another window during
// a space switch) and expects the app drawn within a normal time.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

// Far longer than the fixture needs on a busy bot; a page left hidden never draws at all.
constexpr base::TimeDelta kNormalRender = base::Seconds(5);

constexpr char kOrigin[] = "http://render.clu.test/";

class CluPageRenderBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // One fixed origin, so the row a PRE_ test pins still loads after the relaunch.
    origin_ = content::URLLoaderInterceptor::ServeFilesFromDirectoryAtOrigin(
        "clu/test/data", GURL(kOrigin));
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
  }

  void TearDownOnMainThread() override {
    origin_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluModelService& model() { return *window().model(); }
  std::string space() { return window().space_id(); }

  static GURL SpaUrl() { return GURL(base::StrCat({kOrigin, "render/spa.html"})); }

  static content::WebContents* Contents(CluWindowState& w,
                                        const std::string& row) {
    tabs::TabInterface* tab = w.FindTab(row);
    return tab ? tab->GetContents() : nullptr;
  }

  // A row on `url` in the space `w` shows, made a pinned row at the top of the space's pinned rows.
  std::string OpenPinned(CluWindowState& w, const GURL& url, bool activate) {
    base::expected<std::string, std::string> id =
        w.CreateRow(url, std::nullopt, activate);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(
        w.MoveRows({id.value()}, DropTarget::Pinned(w.space_id(), std::string(), 0),
                   /*toast=*/false)
            .has_value());
    EXPECT_EQ(w.model()->tree().Get(id.value())->section, Section::kPinned);
    return id.value();
  }

  static bool Drawn(content::WebContents* contents) {
    return contents && contents->GetTitle() == u"ready";
  }

  // The row's page draws the app within a normal time from `since`, visible, with its loading screen gone.
  void ExpectRenders(CluWindowState& w,
                     const std::string& row,
                     const base::ElapsedTimer& since) {
    ASSERT_TRUE(base::test::RunUntil([&] { return Drawn(Contents(w, row)); }))
        << "the page stayed on its loading screen";
    EXPECT_LT(since.Elapsed(), kNormalRender);
    content::WebContents* contents = Contents(w, row);
    EXPECT_EQ(contents->GetVisibility(), content::Visibility::VISIBLE);
    EXPECT_EQ(content::EvalJs(contents,
                              "document.visibilityState + ' ' + "
                              "!document.getElementById('root-loading') + ' ' + "
                              "document.getElementById('root').textContent"),
              "visible true Product catalogue");
  }

  std::string CreateSpace(CluWindowState& w, const std::string& name) {
    CluSpacesHandler handler(w.GetWeakPtr());
    CallFuture result;
    handler.Create(mojom::SpacesCreateInput::New(name, nullptr, std::nullopt,
                                                 std::nullopt),
                   result.GetCallback());
    const mojom::CallResultPtr& answer = result.Get();
    EXPECT_TRUE(answer && answer->is_value_json());
    if (!answer || !answer->is_value_json()) {
      return std::string();
    }
    std::optional<base::Value> value = base::JSONReader::Read(
        answer->get_value_json(), base::JSON_PARSE_RFC);
    const std::string* id =
        value && value->is_dict() ? value->GetDict().FindString("spaceId")
                                  : nullptr;
    return id ? *id : std::string();
  }

  // Loads the page again; its title marks the old document stale first, so "ready" can only come from the new one.
  static void Reload(content::WebContents* contents) {
    ASSERT_TRUE(content::ExecJs(contents, "document.title = 'stale'"));
    contents->GetController().Reload(content::ReloadType::NORMAL,
                                     /*check_for_repost=*/false);
  }

  void FlushStore() {
    base::RunLoop loop;
    model().FlushForTesting(loop.QuitClosure());
    loop.Run();
  }

 private:
  std::unique_ptr<content::URLLoaderInterceptor> origin_;
};

IN_PROC_BROWSER_TEST_F(CluPageRenderBrowserTest,
                       CluPageRenderAPinnedRowDrawsAHeavySinglePageApp) {
  const std::string row = OpenPinned(window(), SpaUrl(), /*activate=*/true);
  ASSERT_TRUE(base::test::RunUntil([&] { return Drawn(Contents(window(), row)); }));
  // Loaded again as the pinned row it now is.
  base::ElapsedTimer since;
  Reload(Contents(window(), row));
  ExpectRenders(window(), row, since);
}

IN_PROC_BROWSER_TEST_F(CluPageRenderBrowserTest,
                       PRE_CluPageRenderAPinnedRowDrawsAfterARelaunch) {
  const std::string row = OpenPinned(window(), SpaUrl(), /*activate=*/true);
  ExpectRenders(window(), row, base::ElapsedTimer());
  // Another row shows at quit, so the pinned row comes back as a row the user picks.
  ASSERT_TRUE(
      window().CreateRow(GURL(base::StrCat({kOrigin, "tabs/a.html"})),
                         std::nullopt, /*activate=*/true)
          .has_value());
  FlushStore();
}

IN_PROC_BROWSER_TEST_F(CluPageRenderBrowserTest,
                       CluPageRenderAPinnedRowDrawsAfterARelaunch) {
  std::string row;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (const std::string& id : model().tree().Pinned(space())) {
      const TabNode* node = model().tree().Get(id);
      if (node && node->is_tab() && GURL(node->url) == SpaUrl()) {
        row = id;
      }
    }
    return !row.empty();
  }));
  base::ElapsedTimer since;
  ASSERT_TRUE(window().ActivateRow(row));
  ExpectRenders(window(), row, since);
}

IN_PROC_BROWSER_TEST_F(CluPageRenderBrowserTest,
                       CluPageRenderAPinnedRowDrawsWhenWokenFromSleep) {
  const std::string row = OpenPinned(window(), SpaUrl(), /*activate=*/true);
  ASSERT_TRUE(base::test::RunUntil([&] { return Drawn(Contents(window(), row)); }));
  ASSERT_TRUE(window()
                  .CreateRow(GURL(base::StrCat({kOrigin, "tabs/a.html"})),
                             std::nullopt, /*activate=*/true)
                  .has_value());
  ASSERT_NE(window().ActiveRowId(), row);
  // A discard keeps the navigation entry and its title, so the old document's "ready" goes first: only the woken
  // document can set it again.
  content::WebContents* awake = Contents(window(), row);
  ASSERT_TRUE(content::ExecJs(awake, "document.title = 'stale'"));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return awake->GetTitle() == u"stale"; }));
  // Asleep: Memory Saver's discard, as an external discard runs it.
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  Contents(window(), row))
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::EXTERNAL));
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::WebContents* contents = Contents(window(), row);
    return contents && contents->WasDiscarded();
  }));

  base::ElapsedTimer since;
  ASSERT_TRUE(window().ActivateRow(row));
  ExpectRenders(window(), row, since);
}

IN_PROC_BROWSER_TEST_F(CluPageRenderBrowserTest,
                       CluPageRenderAPinnedRowLoadedHiddenDrawsWhenShown) {
  // A row made without showing it has no page until it is clicked, so the pinned row's page loads shown once, then
  // loads again while another row shows.
  const std::string row = OpenPinned(window(), SpaUrl(), /*activate=*/true);
  ASSERT_TRUE(window()
                  .CreateRow(GURL(base::StrCat({kOrigin, "tabs/a.html"})),
                             std::nullopt, /*activate=*/true)
                  .has_value());
  ASSERT_NE(window().ActiveRowId(), row);
  content::WebContents* contents = Contents(window(), row);
  ASSERT_TRUE(contents);
  Reload(contents);
  ASSERT_TRUE(content::WaitForLoadStop(contents));

  base::ElapsedTimer since;
  ASSERT_TRUE(window().ActivateRow(row));
  ExpectRenders(window(), row, since);
}

// A space switch shows its incoming page a frame before the swap and hides it again if the window did not take it.
// Meanwhile another window may take that page onto its own screen (a pinned row picked there): the swap must leave
// it to the window that shows it. Hidden on screen it froze on its last frame, a pinned app's loading spinner.
IN_PROC_BROWSER_TEST_F(CluPageRenderBrowserTest,
                       CluPageRenderAPageAnotherWindowTookDuringASwitchDraws) {
  const std::string one = space();
  ASSERT_TRUE(window()
                  .CreateRow(GURL(base::StrCat({kOrigin, "tabs/a.html"})),
                             std::nullopt, /*activate=*/true)
                  .has_value());
  const std::string two = CreateSpace(window(), "Two");
  ASSERT_EQ(space(), two);
  const std::string row = OpenPinned(window(), SpaUrl(), /*activate=*/true);
  ASSERT_TRUE(base::test::RunUntil([&] { return Drawn(Contents(window(), row)); }));
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* page = Contents(window(), row);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return page->GetVisibility() == content::Visibility::HIDDEN; }));

  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second);
  CluWindowState* other = CluWindowState::GetOrCreate(second);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->model(); }));

  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = two});
  // Queued behind the first half of the switch (the page shown ahead), before the swap.
  bool taken = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        taken = window().pre_shown_page_for_testing() == page &&
                other->ActivateRow(row);
      }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return taken && window().pre_shown_page_for_testing() == nullptr;
  }));
  content::RunAllTasksUntilIdle();
  ASSERT_EQ(other->ActiveRowId(), row);
  ASSERT_EQ(Contents(*other, row), page);
  EXPECT_EQ(page->GetVisibility(), content::Visibility::VISIBLE);

  base::ElapsedTimer since;
  Reload(page);
  ExpectRenders(*other, row, since);
}

}  // namespace
}  // namespace clu
