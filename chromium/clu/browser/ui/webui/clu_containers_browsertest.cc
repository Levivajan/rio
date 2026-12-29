// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/agent/clu_agent_tabs.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/multitask/clu_multitask_hooks.h"
#include "clu/browser/site/clu_page_watch_rules.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_group_handlers.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_page_watch.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/common/mojom/groups.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/browsing_data_remover_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/message_center/public/cpp/notification.h"
#include "url/gurl.h"

// Containers: site data never leaks between two of them or the profile's own, by
// any way a page is made, and a tab that changes container loads again in the new one. The relaunch tests are PRE_
// pairs that share a profile directory; their pages come from another port each launch, and cookies ignore ports.
namespace clu {
namespace {

// Everything a page may keep: a cookie, localStorage, IndexedDB and Cache Storage. No "${}": JsReplace() eats it.
constexpr char kWrite[] = R"((async (value) => {
  document.cookie = 'jar=' + value + '; max-age=3600; path=/';
  localStorage.setItem('jar', value);
  await new Promise((resolve, reject) => {
    const open = indexedDB.open('jar', 1);
    open.onupgradeneeded = () => open.result.createObjectStore('s');
    open.onerror = () => reject(open.error);
    open.onsuccess = () => {
      const tx = open.result.transaction('s', 'readwrite');
      tx.objectStore('s').put(value, 'jar');
      tx.oncomplete = () => { open.result.close(); resolve(); };
    };
  });
  const cache = await caches.open('jar');
  await cache.put('/jar', new Response(value));
  return true;
})($1))";

constexpr char kRead[] = R"((async () => {
  const cookie = (document.cookie.match(/jar=([^;]*)/) || [])[1] || '-';
  const local = localStorage.getItem('jar') || '-';
  const db = await new Promise((resolve, reject) => {
    const open = indexedDB.open('jar', 1);
    open.onupgradeneeded = () => open.result.createObjectStore('s');
    open.onerror = () => reject(open.error);
    open.onsuccess = () => {
      const get = open.result.transaction('s').objectStore('s').get('jar');
      get.onsuccess = () => { open.result.close(); resolve(get.result || '-'); };
    };
  });
  const hit = await caches.match('/jar');
  const cached = hit ? await hit.text() : '-';
  return [cookie, local, db, cached].join(' ');
})())";

constexpr char kNothing[] = "- - - -";

std::string All(const std::string& value) {
  return base::JoinString({value, value, value, value}, " ");
}

class CluContainersBrowserTest : public InProcessBrowserTest {
 protected:
  CluContainersBrowserTest() {
    set_open_about_blank_on_browser_launch(false);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    // Secure pages, since Cache Storage needs one.
    net::EmbeddedTestServer& server = embedded_https_test_server();
    server.SetCertHostnames(
        {"one.test", "two.test", "bank.test", "www.bank.test"});
    net::test_server::RegisterDefaultHandlers(&server);
    server.ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(server.Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return window().model() && model().loaded(); }));
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluModelService& model() { return *window().model(); }
  const CluTabTree& tree() { return model().tree(); }
  std::string space() { return window().space_id(); }

  GURL Url(const std::string& host = "one.test",
           const std::string& path = "/tabs/a.html") {
    return embedded_https_test_server().GetURL(host, path);
  }

  content::WebContents* Contents(const std::string& row_id) {
    tabs::TabInterface* tab = window().FindTab(row_id);
    return tab ? tab->GetContents() : nullptr;
  }

  // The row's page is in its container and has loaded `url`. The page may be made again on the way, so it is looked up
  // each time.
  bool WaitForPage(const std::string& row_id, const GURL& url) {
    return base::test::RunUntil([&] {
      const TabNode* row = tree().Get(row_id);
      content::WebContents* page = Contents(row_id);
      return row && page && !page->IsLoading() &&
             page->GetLastCommittedURL() == url &&
             ContainerOfPage(page) == row->container_id;
    });
  }

  std::string Open(const GURL& url) {
    base::expected<std::string, std::string> id =
        window().CreateRow(url, std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(WaitForPage(id.value(), url));
    return id.value();
  }

  std::string OpenIn(const std::string& container, const GURL& url) {
    const std::string id = Open(url);
    EXPECT_TRUE(model().SetRowContainers({id}, container));
    EXPECT_TRUE(WaitForPage(id, url));
    EXPECT_EQ(ContainerOf(id), container);
    return id;
  }

  std::string ContainerOf(const std::string& row_id) {
    const TabNode* row = tree().Get(row_id);
    return row ? row->container_id : "no row";
  }

  void Write(const std::string& row_id, const std::string& value) {
    EXPECT_EQ(true, content::EvalJs(Contents(row_id),
                                    content::JsReplace(kWrite, value)));
  }

  std::string Read(content::WebContents* page) {
    return content::EvalJs(page, kRead).ExtractString();
  }
  std::string Read(const std::string& row_id) { return Read(Contents(row_id)); }

  // The one Today row that is not in `before`, once its page has loaded `url`.
  std::string NewRow(const std::vector<std::string>& before, const GURL& url) {
    std::string made;
    EXPECT_TRUE(base::test::RunUntil([&] {
      for (const std::string& id : tree().Today(space())) {
        if (!std::ranges::contains(before, id)) {
          made = id;
          return true;
        }
      }
      return false;
    }));
    EXPECT_TRUE(WaitForPage(made, url));
    return made;
  }

  void FlushStore() {
    base::RunLoop loop;
    model().FlushForTesting(loop.QuitClosure());
    loop.Run();
  }
};

// The same site in three tabs: two containers and none. Each reads only what was written in its own.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersKeepSiteDataApart) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string home = model().CreateContainer("Home", "green");
  const std::string plain_tab = Open(Url());
  const std::string work_tab = OpenIn(work, Url());
  const std::string home_tab = OpenIn(home, Url());

  Write(work_tab, "work");
  EXPECT_EQ(Read(plain_tab), kNothing);
  EXPECT_EQ(Read(home_tab), kNothing);
  Write(plain_tab, "plain");
  EXPECT_EQ(Read(work_tab), All("work"));
  EXPECT_EQ(Read(home_tab), kNothing);

  // And on the wire: the cookie each tab's requests carry.
  const GURL echo = Url("one.test", "/echoheader?Cookie");
  const auto sent = [&](const std::string& row) {
    EXPECT_TRUE(content::NavigateToURL(Contents(row), echo));
    return content::EvalJs(Contents(row), "document.body.textContent")
        .ExtractString();
  };
  EXPECT_EQ(sent(work_tab), "jar=work");
  EXPECT_EQ(sent(plain_tab), "jar=plain");
  EXPECT_EQ(sent(home_tab), "None");

  // A second tab in the same container shares its data.
  EXPECT_EQ(Read(OpenIn(work, Url())), All("work"));
}

// A moved tab is a new page in the new container, with none of the old one's data, history or live document.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersAMovedTabReloadsInItsNewContainer) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string home = model().CreateContainer("Home", "green");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  const GURL second = Url("one.test", "/tabs/b.html");
  ASSERT_TRUE(content::NavigateToURL(Contents(row), second));
  ASSERT_TRUE(content::ExecJs(Contents(row), "window.stale = true"));

  ASSERT_TRUE(model().SetRowContainers({row}, home));
  ASSERT_TRUE(WaitForPage(row, second));
  EXPECT_EQ(ContainerOfPage(Contents(row)), home);
  EXPECT_EQ(false, content::EvalJs(Contents(row), "'stale' in window"));
  EXPECT_EQ(Read(row), kNothing);
  EXPECT_FALSE(Contents(row)->GetController().CanGoBack());

  // Back in the first container its data is there; out of every container the profile's own is.
  ASSERT_TRUE(model().SetRowContainers({row}, work));
  ASSERT_TRUE(WaitForPage(row, second));
  EXPECT_EQ(Read(row), All("work"));
  ASSERT_TRUE(model().SetRowContainers({row}, std::string()));
  ASSERT_TRUE(WaitForPage(row, second));
  EXPECT_EQ(Read(row), kNothing);
}

// Whatever a page opens stays in its container: window.open() with and without an opener, a link in a new tab, a
// frame of another site, and a duplicate.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersWhatAPageOpensStaysInside) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");

  for (const char* features : {"", "noopener"}) {
    SCOPED_TRACE(features);
    const std::vector<std::string> before = tree().Today(space());
    const GURL url = Url("one.test", base::StrCat({"/tabs/b.html?", features}));
    ASSERT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("window.open($1, '_blank', $2); true", url,
                           features)));
    const std::string opened = NewRow(before, url);
    EXPECT_EQ(ContainerOf(opened), work);
    EXPECT_EQ(Read(opened), All("work"));
  }

  // With a tab of the profile's own data in front.
  {
    Open(Url("two.test"));
    ASSERT_NE(window().ActiveTab()->GetContents(), Contents(row));
    const std::vector<std::string> before = tree().Today(space());
    const GURL url = Url("one.test", "/tabs/b.html?behind");
    ASSERT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("window.open($1, '_blank', 'noopener'); true",
                           url)));
    const std::string opened = NewRow(before, url);
    EXPECT_EQ(ContainerOf(opened), work);
    EXPECT_EQ(Read(opened), All("work"));
  }

  // Cmd+click, as the renderer reports it to the browser.
  {
    const std::vector<std::string> before = tree().Today(space());
    const GURL url = Url("one.test", "/tabs/c.html");
    content::OpenURLParams link(
        url, content::Referrer(), WindowOpenDisposition::kNewBackgroundTab,
        ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
    link.initiator_origin =
        Contents(row)->GetPrimaryMainFrame()->GetLastCommittedOrigin();
    link.source_render_process_id =
        Contents(row)->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID();
    link.source_render_frame_id =
        Contents(row)->GetPrimaryMainFrame()->GetRoutingID();
    // Without it the pop-up blocker keeps the tab.
    link.user_gesture = true;
    Contents(row)->OpenURL(link, /*navigation_handle_callback=*/{});
    const std::string opened = NewRow(before, url);
    EXPECT_EQ(ContainerOf(opened), work);
    EXPECT_EQ(Read(opened), All("work"));
  }

  // A frame of another site.
  {
    const GURL framed = Url("two.test", "/tabs/a.html");
    content::TestNavigationObserver loaded(Contents(row));
    ASSERT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("const f = document.createElement('iframe');"
                           "f.src = $1; document.body.append(f); true",
                           framed)));
    loaded.Wait();
    content::RenderFrameHost* frame =
        content::ChildFrameAt(Contents(row)->GetPrimaryMainFrame(), 0);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->GetLastCommittedURL(), framed);
    EXPECT_EQ(frame->GetStoragePartition()->GetConfig(),
              ContainerPartitionConfig(browser()->GetProfile(), work));
  }

  const std::optional<std::string> copy = window().DuplicateRow(row);
  ASSERT_TRUE(copy);
  ASSERT_TRUE(WaitForPage(*copy, Url()));
  EXPECT_EQ(ContainerOf(*copy), work);
  EXPECT_EQ(Read(*copy), All("work"));
}

// A closed tab that comes back does so in its container, and so does one Chromium made room for.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersReopenAndDiscardStayInside) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  Open(Url("two.test"));
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
  ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(row); }));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_RESTORE_TAB));
  ASSERT_TRUE(base::test::RunUntil([&] { return tree().Get(row) != nullptr; }));
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(WaitForPage(row, Url()));
  EXPECT_EQ(ContainerOf(row), work);
  EXPECT_EQ(Read(row), All("work"));

  Open(Url("two.test"));
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  Contents(row))
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::EXTERNAL));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return Contents(row)->WasDiscarded(); }));
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(WaitForPage(row, Url()));
  EXPECT_EQ(Read(row), All("work"));
}

// Chromium prerenders in the profile's own storage, so a page in a container never shows a prerendered one.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersNeverShowAPrerenderFromOutside) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  const GURL next = Url("one.test", "/tabs/b.html");
  content::test::PrerenderHostRegistryObserver started(*Contents(row));
  ASSERT_TRUE(content::ExecJs(
      Contents(row),
      content::JsReplace(
          "const s = document.createElement('script');"
          "s.type = 'speculationrules';"
          "s.text = JSON.stringify("
          "    {prerender: [{source: 'list', urls: [$1]}]});"
          "document.head.append(s); true",
          next)));
  started.WaitForTrigger(next);
  ASSERT_TRUE(content::NavigateToURLFromRenderer(Contents(row), next));
  EXPECT_EQ(ContainerOfPage(Contents(row)), work);
  EXPECT_EQ(Read(row), All("work"));
}

// A site's rule: from the profile's own data the site opens in a tab of its own next to the first, a fresh tab goes
// there itself, and inside the site a container the user chose holds.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersSiteRule) {
  const std::string bank = model().CreateContainer("Bank", "green");
  const std::string work = model().CreateContainer("Work", "blue");
  ASSERT_TRUE(model().SetContainerSite("bank.test", bank));
  const GURL site = Url("www.bank.test");

  const std::string fresh = Open(site);
  EXPECT_EQ(ContainerOf(fresh), bank);
  Write(fresh, "bank");

  const std::string plain = Open(Url());
  const std::vector<std::string> before = tree().Today(space());
  ASSERT_TRUE(content::ExecJs(
      Contents(plain), content::JsReplace("location.href = $1; true", site)));
  const std::string beside = NewRow(before, site);
  EXPECT_EQ(ContainerOf(beside), bank);
  EXPECT_EQ(Read(beside), All("bank"));
  EXPECT_EQ(Contents(plain)->GetLastCommittedURL(), Url());
  EXPECT_EQ(ContainerOf(plain), std::string());

  // A redirect from another site counts as well.
  const std::string redirected =
      window()
          .CreateRow(Url("one.test", "/server-redirect?" + site.spec()),
                     std::nullopt, /*activate=*/true)
          .value();
  ASSERT_TRUE(WaitForPage(redirected, site));
  EXPECT_EQ(ContainerOf(redirected), bank);

  // The user moved this tab: links inside the site leave it there.
  ASSERT_TRUE(model().SetRowContainers({fresh}, work));
  ASSERT_TRUE(WaitForPage(fresh, site));
  const GURL inside = Url("www.bank.test", "/tabs/b.html");
  ASSERT_TRUE(content::NavigateToURLFromRenderer(Contents(fresh), inside));
  EXPECT_EQ(ContainerOf(fresh), work);
  EXPECT_EQ(Read(fresh), kNothing);
}

// A space's default is where its new tabs open; a site's rule goes before it, and a link's tab stays with its opener.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersSpaceDefault) {
  const std::string home = model().CreateContainer("Home", "green");
  const std::string bank = model().CreateContainer("Bank", "red");
  const std::string plain = Open(Url());
  ASSERT_TRUE(model().SetContainerSite("bank.test", bank));
  ASSERT_TRUE(model().SetSpaceContainer(space(), home));

  EXPECT_EQ(ContainerOf(Open(Url())), home);
  EXPECT_EQ(ContainerOf(Open(Url("bank.test"))), bank);
  EXPECT_EQ(ContainerOf(plain), std::string());

  const std::vector<std::string> before = tree().Today(space());
  const GURL url = Url("one.test", "/tabs/b.html");
  ASSERT_TRUE(content::ExecJs(
      Contents(plain),
      content::JsReplace("window.open($1, '_blank', 'noopener'); true", url)));
  EXPECT_EQ(ContainerOf(NewRow(before, url)), std::string());
}

// Rio's own pages use the profile's data in every tab, and the tab is back in its container on the next site.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersOwnPagesUseTheProfile) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  Contents(row)->GetController().LoadURL(
      GURL("chrome://version/"), content::Referrer(), ui::PAGE_TRANSITION_TYPED,
      std::string());
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::WebContents* page = Contents(row);
    return page && !page->IsLoading() &&
           page->GetLastCommittedURL() == GURL("chrome://version/");
  })) << "at " << Contents(row)->GetLastCommittedURL() << ", visible "
      << Contents(row)->GetVisibleURL() << ", loading "
      << Contents(row)->IsLoading() << ", in \""
      << ContainerOfPage(Contents(row)) << "\"";
  EXPECT_EQ(ContainerOfPage(Contents(row)), std::string());
  EXPECT_EQ(ContainerOf(row), work);

  Contents(row)->GetController().LoadURL(Url(), content::Referrer(),
                                         ui::PAGE_TRANSITION_TYPED,
                                         std::string());
  ASSERT_TRUE(WaitForPage(row, Url()));
  EXPECT_EQ(Read(row), All("work"));
}

// Clearing one container leaves the others and the profile's own; clearing every site's data takes them all.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersClearData) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string home = model().CreateContainer("Home", "green");
  const std::string plain_tab = Open(Url());
  const std::string work_tab = OpenIn(work, Url());
  const std::string home_tab = OpenIn(home, Url());
  Write(plain_tab, "plain");
  Write(work_tab, "work");
  Write(home_tab, "home");

  CluContainersHandler handler(window().GetWeakPtr());
  base::test::TestFuture<mojom::CallResultPtr> cleared;
  handler.ClearData(mojom::ContainersClearDataInput::New(std::nullopt, work),
                    cleared.GetCallback());
  EXPECT_FALSE(cleared.Take()->is_error());
  ASSERT_TRUE(WaitForPage(work_tab, Url()));
  EXPECT_EQ(Read(work_tab), kNothing);
  EXPECT_EQ(Read(home_tab), All("home"));
  EXPECT_EQ(Read(plain_tab), All("plain"));

  Write(work_tab, "again");
  content::BrowsingDataRemover* remover =
      browser()->GetProfile()->GetBrowsingDataRemover();
  content::BrowsingDataRemoverCompletionObserver done(remover);
  remover->RemoveAndReply(
      base::Time(), base::Time::Max(),
      content::BrowsingDataRemover::DATA_TYPE_COOKIES |
          content::BrowsingDataRemover::DATA_TYPE_DOM_STORAGE |
          content::BrowsingDataRemover::DATA_TYPE_CACHE,
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB, &done);
  done.BlockUntilCompletion();
  EXPECT_EQ(Read(plain_tab), kNothing);
  EXPECT_EQ(Read(work_tab), kNothing);
  EXPECT_EQ(Read(home_tab), kNothing);
}

// A link sent to a Mini window opens in the container of the page it was on; one from nowhere opens in none.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersMiniWindow) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  mini_windows::SetShowInactiveForTesting(true);
  content::WebContents* linked =
      mini_windows::Open(browser()->GetProfile(), Url(), /*command_bar=*/false,
                         Contents(row));
  content::WebContents* plain = mini_windows::Open(
      browser()->GetProfile(), Url(), /*command_bar=*/false);
  mini_windows::SetShowInactiveForTesting(false);
  ASSERT_TRUE(linked);
  ASSERT_TRUE(plain);
  ASSERT_TRUE(content::WaitForLoadStop(linked));
  ASSERT_TRUE(content::WaitForLoadStop(plain));
  EXPECT_EQ(ContainerOfPage(linked), work);
  EXPECT_EQ(Read(linked), All("work"));
  EXPECT_EQ(ContainerOfPage(plain), "");
  EXPECT_EQ(Read(plain), kNothing);
}

// The page menu's Open Page and Open Link in Mini Window go where the clicked page is, also when the cap makes a tab of it.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersPageMenuOpensMiniInThePagesContainer) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  mini_windows::SetShowInactiveForTesting(true);
  content::ContextMenuParams params;
  params.link_url = Url();
  size_t open = 0;
  for (const int command :
       {kOpenPageInMiniWindowCommandId, kOpenLinkInMiniWindowCommandId}) {
    ASSERT_TRUE(RunPageMenuCommand(command, Contents(row), params));
    ++open;
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return mini_windows::All().size() == open; }));
    content::WebContents* page = mini_windows::All()[open - 1]
                                     ->browser()
                                     ->GetTabStripModel()
                                     ->GetActiveWebContents();
    ASSERT_TRUE(content::WaitForLoadStop(page));
    EXPECT_EQ(page->GetPrimaryMainFrame()->GetStoragePartition(),
              Contents(row)->GetPrimaryMainFrame()->GetStoragePartition());
    EXPECT_EQ(Read(page), All("work"));
  }
  while (mini_windows::All().size() < 6u) {
    ASSERT_TRUE(mini_windows::Open(browser()->GetProfile(), Url(),
                                   /*command_bar=*/false));
  }
  content::WebContents* tab = mini_windows::Open(
      browser()->GetProfile(), Url(), /*command_bar=*/false, Contents(row));
  mini_windows::SetShowInactiveForTesting(false);
  ASSERT_TRUE(tab);
  EXPECT_EQ(mini_windows::All().size(), 6u);
  EXPECT_EQ(ContainerOfPage(tab), work);
}

// A site rule acts in a Mini window as in a tab: a blank one takes the site's container, and one that shows a page opens
// the site in a Mini window of its own.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersSiteRuleInMini) {
  const std::string bank = model().CreateContainer("Bank", "green");
  ASSERT_TRUE(model().SetContainerSite("bank.test", bank));
  const GURL site = Url("www.bank.test");
  mini_windows::SetShowInactiveForTesting(true);
  ASSERT_TRUE(mini_windows::Open(browser()->GetProfile(), GURL("about:blank"),
                                 /*command_bar=*/false));
  ASSERT_EQ(mini_windows::All().size(), 1u);
  CluWindowState* mini = mini_windows::All()[0];
  const auto page = [](CluWindowState* window) {
    return window->browser()->GetTabStripModel()->GetActiveWebContents();
  };
  page(mini)->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(site));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return page(mini)->GetLastCommittedURL() == site &&
           ContainerOfPage(page(mini)) == bank;
  })) << "at " << page(mini)->GetLastCommittedURL() << ", in \""
      << ContainerOfPage(page(mini)) << "\", " << mini_windows::All().size()
      << " Mini windows";

  ASSERT_TRUE(mini_windows::Open(browser()->GetProfile(), Url(),
                                 /*command_bar=*/false));
  ASSERT_EQ(mini_windows::All().size(), 2u);
  CluWindowState* second = mini_windows::All()[1];
  ASSERT_TRUE(content::WaitForLoadStop(page(second)));
  ASSERT_TRUE(content::ExecJs(
      page(second), content::JsReplace("location.href = $1; true", site)));
  ASSERT_TRUE(
      base::test::RunUntil([] { return mini_windows::All().size() == 3u; }));
  mini_windows::SetShowInactiveForTesting(false);
  EXPECT_EQ(ContainerOfPage(page(mini_windows::All()[2])), bank);
  EXPECT_EQ(page(second)->GetLastCommittedURL(), Url());
}

// And in an open Peek: the card keeps its place and shows the site in its own container.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersSiteRuleInPeek) {
  const std::string bank = model().CreateContainer("Bank", "green");
  ASSERT_TRUE(model().SetContainerSite("bank.test", bank));
  const GURL site = Url("www.bank.test");
  const std::string row = Open(Url());
  CluPeek& peek = window().multitask().peek();
  peek.Open(row, Url("two.test"), content::Referrer());
  ASSERT_TRUE(content::WaitForLoadStop(peek.page()));
  EXPECT_EQ(ContainerOfPage(peek.page()), "");
  ASSERT_TRUE(content::ExecJs(
      peek.page(), content::JsReplace("location.href = $1; true", site)));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return peek.page() && peek.page()->GetLastCommittedURL() == site;
  }));
  EXPECT_EQ(ContainerOfPage(peek.page()), bank);
  EXPECT_EQ(Contents(row)->GetLastCommittedURL(), Url());
}

// Notify Me reads a page where it was watched, tells the same page in two containers apart, and lets go of the watch
// when the container goes, so no look brings its storage back.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersNotifyMe) {
  const std::string work = model().CreateContainer("Work", "blue");
  const GURL url = Url();
  Open(url);
  CluPageWatch* watch = CluPageWatch::Get(browser()->GetProfile());
  ASSERT_TRUE(watch);
  base::test::TestFuture<void> plain;
  watch->SetOnLookedForTesting(plain.GetRepeatingCallback());
  ASSERT_TRUE(window().RunCommand("page.watch"));
  EXPECT_TRUE(watch->Watches(url, std::string()));
  EXPECT_FALSE(watch->Watches(url, work));
  ASSERT_TRUE(plain.Wait());
  const content::StoragePartitionConfig config =
      ContainerPartitionConfig(browser()->GetProfile(), work);
  EXPECT_FALSE(browser()->GetProfile()->GetStoragePartition(
      config, /*can_create=*/false));

  base::test::TestFuture<void> looked;
  watch->SetOnLookedForTesting(looked.GetRepeatingCallback());
  ASSERT_TRUE(watch->Add(url, work, u"Work"));
  ASSERT_TRUE(looked.Wait());
  EXPECT_TRUE(browser()->GetProfile()->GetStoragePartition(
      config, /*can_create=*/false));
  watch->SetOnLookedForTesting(base::RepeatingClosure());

  ASSERT_TRUE(model().RemoveContainer(work));
  watch->Tick();
  EXPECT_FALSE(watch->Watches(url, work));
  EXPECT_TRUE(watch->Watches(url, std::string()));
}

// A click on what Notify Me found opens the page that was watched, also when no main window of its profile is left to
// open it in and a Mini window does.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersNotifyMeOpensInItsContainer) {
  const std::string work = model().CreateContainer("Work", "blue");
  Profile* profile = browser()->GetProfile();
  CluPageWatch* watch = CluPageWatch::Get(profile);
  ASSERT_TRUE(watch);
  NotificationDisplayServiceTester notifications(profile);
  base::test::TestFuture<void> looked;
  watch->SetOnLookedForTesting(looked.GetRepeatingCallback());
  ASSERT_TRUE(watch->Add(Url(), work, u"Work"));
  ASSERT_TRUE(looked.WaitAndClear());
  // As if the page said something else an hour ago.
  std::vector<PageWatch> watches =
      PageWatchesFrom(profile->GetPrefs()->GetList(kPageWatchesPref));
  ASSERT_EQ(watches.size(), 1u);
  watches[0].lines = {1};
  watches[0].checked = base::Time::Now() - base::Hours(2);
  profile->GetPrefs()->SetList(kPageWatchesPref, PageWatchesValue(watches));
  watch->Tick();
  ASSERT_TRUE(looked.Wait());
  watch->SetOnLookedForTesting(base::RepeatingClosure());
  const std::vector<message_center::Notification> shown =
      notifications.GetDisplayedNotificationsForType(
          NotificationHandler::Type::TRANSIENT);
  ASSERT_EQ(shown.size(), 1u);

  // The last main window is another profile's.
  CluSpacesService* spaces = CluSpacesService::Get();
  base::test::TestFuture<base::expected<std::string, SpacesError>> client;
  spaces->CreateProfile("Client", client.GetCallback());
  ASSERT_TRUE(client.Get().has_value());
  // A window shows a space of its profile, so the profile needs one.
  ASSERT_TRUE(spaces->CreateSpace("Elsewhere", std::nullopt, "violet",
                                  *client.Get())
                  .has_value());
  base::test::TestFuture<Profile*> loaded;
  spaces->LoadProfile(*client.Get(), loaded.GetCallback());
  ASSERT_TRUE(loaded.Get());
  BrowserWindowInterface* second = CreateBrowser(loaded.Get());
  ASSERT_TRUE(base::test::RunUntil([&] {
    second->GetWindow()->Activate();
    return mini_windows::LastMainWindow() &&
           mini_windows::LastMainWindow()->profile() == loaded.Get();
  }));
  mini_windows::SetShowInactiveForTesting(true);
  shown[0].delegate()->Click(std::nullopt, std::nullopt);
  ASSERT_TRUE(base::test::RunUntil(
      [] { return mini_windows::All().size() == 1u; }));
  mini_windows::SetShowInactiveForTesting(false);
  content::WebContents* page = mini_windows::All()[0]
                                   ->browser()
                                   ->GetTabStripModel()
                                   ->GetActiveWebContents();
  EXPECT_EQ(ContainerOfPage(page), work);
}

// An agent's page without a window is made where a new tab of its space would be, and stays there as a tab.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersAgentPageWithoutAWindow) {
  const std::string home = model().CreateContainer("Home", "green");
  ASSERT_TRUE(model().SetSpaceContainer(space(), home));
  const std::optional<AgentSpaceRef> agent_space =
      AgentSpaceOfWindow(&window());
  ASSERT_TRUE(agent_space);
  const std::string page = OpenWindowlessAgentPage(*agent_space, Url());
  const std::optional<std::string> row = ShowWindowlessAgentPage(page);
  ASSERT_TRUE(row);
  EXPECT_EQ(ContainerOf(*row), home);
  EXPECT_EQ(ContainerOfPage(Contents(*row)), home);
}

// A removed container frees its tabs, which load again without its data.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest, CluContainersRemove) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  Write(row, "work");
  ASSERT_TRUE(model().RemoveContainer(work));
  ASSERT_TRUE(WaitForPage(row, Url()));
  EXPECT_EQ(ContainerOf(row), std::string());
  EXPECT_EQ(ContainerOfPage(Contents(row)), std::string());
  EXPECT_EQ(Read(row), kNothing);
  EXPECT_FALSE(model().containers().Find(work));
}

// After a relaunch the container, its data and its tab are there, and the tab's first load is already in it.
IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       PRE_CluContainersSurviveARelaunch) {
  const std::string work = model().CreateContainer("Work", "blue");
  const std::string row = OpenIn(work, Url());
  // A cookie only: other storage is per port, and the next launch's server has another one.
  ASSERT_TRUE(content::ExecJs(
      Contents(row), "document.cookie = 'jar=work; max-age=3600; path=/'"));
  base::RunLoop flushed;
  browser()
      ->GetProfile()
      ->GetStoragePartition(
          ContainerPartitionConfig(browser()->GetProfile(), work))
      ->GetCookieManagerForBrowserProcess()
      ->FlushCookieStore(flushed.QuitClosure());
  flushed.Run();
  FlushStore();
  // What removing an extension with its own storage leaves behind: Chromium would delete every container's data at the
  // next launch.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kShouldGarbageCollectStoragePartitions, true);
}

IN_PROC_BROWSER_TEST_F(CluContainersBrowserTest,
                       CluContainersSurviveARelaunch) {
  EXPECT_FALSE(browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kShouldGarbageCollectStoragePartitions));
  ASSERT_EQ(model().containers().list().size(), 1u);
  const Container work = model().containers().list().front();
  EXPECT_EQ(work.name, "Work");
  EXPECT_EQ(work.color, "blue");
  ASSERT_EQ(tree().Today(space()).size(), 1u);
  EXPECT_EQ(ContainerOf(tree().Today(space()).front()), work.id);

  const std::string row = OpenIn(work.id, Url());
  EXPECT_EQ("jar=work", content::EvalJs(Contents(row), "document.cookie"));
  const std::string plain = Open(Url());
  EXPECT_EQ("", content::EvalJs(Contents(plain), "document.cookie"));
}

}  // namespace
}  // namespace clu
