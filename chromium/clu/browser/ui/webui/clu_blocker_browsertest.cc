// Copyright 2026 The Rio Authors. All rights reserved.

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/site/clu_blocker.h"
#include "clu/browser/site/clu_filter_lists.h"
#include "clu/browser/site/clu_site_extension.h"
#include "clu/browser/site/clu_site_profile.h"
#include "clu/browser/site/clu_site_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_site_handlers.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/ui_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

// The blocker on Chromium: the fixture lists compiled to declarativeNetRequest rules on Clu's component extension,
// per-tab
// counts from Chromium's action tracker, hiding CSS per page, the per-site switch, and the first page after launch.
// The fixture server records every request it gets, so "blocked" means "never reached the server".
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kAds[] = "/blocker/ads.html";
constexpr char kBanner[] = "/blocker/ads/banner.js";
constexpr char kPixel[] = "/blocker/pixel.gif";
constexpr char kOk[] = "/blocker/ok.js";

std::string ReadFixture(const char* name) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath root;
  CHECK(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &root));
  std::string text;
  CHECK(base::ReadFileToString(root.AppendASCII("clu")
                                   .AppendASCII("test")
                                   .AppendASCII("data")
                                   .AppendASCII("blocker")
                                   .AppendASCII(name),
                               &text));
  return text;
}

class CluBlockerBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUp() override {
    // Everything the server serves is registered before it listens; it listens before the browser starts, so a
    // test may open a fixture page at launch.
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &CluBlockerBrowserTest::OnRequest, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    // A page on the command line loads before SetUpOnMainThread(), and the browser waits for it to stop loading.
    if (accept_before_launch_) {
      embedded_test_server()->StartAcceptingConnections();
    }
    InProcessBrowserTest::SetUp();
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    CluBlocker::SetResourcesForTesting(ReadFixture("rules.json"),
                                       ReadFixture("cosmetic.json"));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    if (!accept_before_launch_) {
      embedded_test_server()->StartAcceptingConnections();
    }
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(base::test::RunUntil([&] { return blocker().ready(); }));
    handler_ = std::make_unique<CluBlockingHandler>(window().GetWeakPtr());
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void OnRequest(const net::test_server::HttpRequest& request) {
    const auto host = request.headers.find("Host");
    std::string name = host == request.headers.end() ? "" : host->second;
    name = name.substr(0, name.find(':'));
    base::AutoLock lock(lock_);
    requests_.push_back(base::StrCat({name, request.GetURL().path()}));
  }

  // Requests of `path` from any host (`host` set: that host only) the server has seen.
  int Seen(const std::string& path, const std::string& host = "") {
    base::AutoLock lock(lock_);
    int count = 0;
    for (const std::string& r : requests_) {
      if (r.ends_with(path) && (host.empty() || r == host + path)) {
        ++count;
      }
    }
    return count;
  }

  void ForgetRequests() {
    base::AutoLock lock(lock_);
    requests_.clear();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluBlocker& blocker() { return *GetCluBlocker(browser()->GetProfile()); }
  CluSiteService& site() { return *GetCluSiteService(browser()->GetProfile()); }

  std::string Open(const std::string& path, const std::string& host = "") {
    base::expected<std::string, std::string> id = window().CreateRow(
        host.empty() ? embedded_test_server()->GetURL(path)
                     : embedded_test_server()->GetURL(host, path),
        std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(content::WaitForLoadStop(Contents(id.value())));
    return id.value();
  }

  content::WebContents* Contents(const std::string& row_id) {
    tabs::TabInterface* tab = window().FindTab(row_id);
    return tab ? tab->GetContents() : nullptr;
  }

  // TabState field `key` of row `row_id` as published.
  base::Value TabField(const std::string& row_id, const char* key) {
    const base::DictValue state = window().CurrentState();
    const base::DictValue* tab = state.FindDict("tabs")->FindDict(row_id);
    const base::Value* value = tab ? tab->Find(key) : nullptr;
    return value ? value->Clone() : base::Value();
  }

  std::string Display(content::WebContents* contents, const char* selector) {
    return content::EvalJs(
               contents,
               content::JsReplace(
                   "getComputedStyle(document.querySelector($1)).display",
                   selector))
        .ExtractString();
  }

  // Waits for the page's subresources: the image and both scripts have answered or failed.
  void WaitForSubresources(content::WebContents* contents) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return content::EvalJs(
                 contents,
                 "performance.getEntriesByType('resource').length >= 1 && "
                 "document.readyState === 'complete'")
          .ExtractBool();
    }));
  }

  mojom::CallResultPtr SetSiteEnabled(const std::string& row_id, bool enabled) {
    CallFuture done;
    handler_->SetSiteEnabled(
        mojom::BlockingSetSiteEnabledInput::New(row_id, enabled),
        done.GetCallback());
    return done.Take();
  }

  // The server accepts before the browser starts (CluBlockerLaunchBrowserTest).
  bool accept_before_launch_ = false;
  base::Lock lock_;
  std::vector<std::string> requests_ GUARDED_BY(lock_);
  std::unique_ptr<CluBlockingHandler> handler_;
};

// A page's pop-up without a gesture is held back and reaches its row; opening it, and Always Allow for the site, let it
// through. The menu's Always Allow is off once the site is allowed.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockedPopupsReachTheRowAndOpenOrAreAllowed) {
  const std::string row = Open("/tabs/a.html");
  content::WebContents* page = Contents(row);
  ASSERT_TRUE(page);
  const GURL target = embedded_test_server()->GetURL("/tabs/b.html");
  auto pop = [&] {
    // EvalJs would count as a gesture.
    page->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
        base::ASCIIToUTF16(content::JsReplace("window.open($1)", target)),
        base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
  };
  auto blocked = [&] {
    const base::Value list = TabField(row, "blockedPopups");
    return list.is_list() ? list.GetList().size() : 0u;
  };
  EXPECT_EQ(blocked(), 0u);
  pop();
  ASSERT_TRUE(base::test::RunUntil([&] { return blocked() == 1u; }));
  const base::Value list = TabField(row, "blockedPopups");
  EXPECT_EQ(*list.GetList()[0].GetDict().FindString("url"), target.spec());

  EXPECT_FALSE(window().site().ShowBlockedPopups(row, 9999));
  const int tabs = browser()->tab_strip_model()->count();
  EXPECT_TRUE(window().site().ShowBlockedPopups(
      row, list.GetList()[0].GetDict().FindInt("id")));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return blocked() == 0u && browser()->tab_strip_model()->count() > tabs;
  }));

  ASSERT_TRUE(window().ActivateRow(row));
  EXPECT_EQ(window().site().DispatchCommand("popups.alwaysAllow", false), true);
  EXPECT_TRUE(window().site().AllowPopups(row).has_value());
  EXPECT_EQ(window().site().DispatchCommand("popups.alwaysAllow", false),
            false);
  const int allowed = browser()->tab_strip_model()->count();
  pop();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return browser()->tab_strip_model()->count() > allowed;
  }));
  EXPECT_EQ(blocked(), 0u);
}

// A Mini window's page is no tab row: the pop-ups it did not get ride on windows[id].miniPage.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockedPopupsReachAMiniWindowsPage) {
  mini_windows::SetShowInactiveForTesting(true);
  content::WebContents* page = mini_windows::Open(
      browser()->GetProfile(), embedded_test_server()->GetURL("/tabs/a.html"),
      /*command_bar=*/false);
  mini_windows::SetShowInactiveForTesting(false);
  ASSERT_TRUE(page);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  ASSERT_EQ(mini_windows::All().size(), 1u);
  CluWindowState& mini = *mini_windows::All()[0];
  const GURL target = embedded_test_server()->GetURL("/tabs/b.html");
  page->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
      base::ASCIIToUTF16(content::JsReplace("window.open($1)", target)),
      base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
  auto blocked = [&] {
    const base::DictValue state = mini.CurrentState();
    size_t count = 0;
    for (const auto [id, value] : *state.FindDict("windows")) {
      if (const base::DictValue* fields =
              value.GetDict().FindDict("miniPage")) {
        count += fields->FindList("blockedPopups")->size();
      }
    }
    return count;
  };
  ASSERT_TRUE(base::test::RunUntil([&] { return blocked() == 1u; }));
  EXPECT_TRUE(
      mini.site().OpenBlockedPopups(mini.ActiveRowId(), gfx::Rect(9, 9, 9, 9)));
  EXPECT_TRUE(mini.site().ShowBlockedPopups(mini.ActiveRowId(), std::nullopt));
  EXPECT_TRUE(base::test::RunUntil([&] { return blocked() == 0u; }));
}

// 12.14: "Blocker blocks fixture trackers per tab with counts ... cosmetic hiding".
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerBlocksFixtureTrackersAndCountsThemPerTab) {
  const std::string row = Open(kAds);
  content::WebContents* page = Contents(row);
  WaitForSubresources(page);
  EXPECT_EQ(Seen(kOk), 1);
  EXPECT_EQ(Seen(kBanner), 0);
  EXPECT_EQ(Seen(kPixel, "tracker.localhost"), 0);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return TabField(row, "blockedCount") == base::Value(2); }));
  EXPECT_EQ(TabField(row, "blockingEnabled"), base::Value(true));
  EXPECT_EQ(TabField(row, "site"), base::Value("127.0.0.1"));
  // The generic rule and the rule for this host both hide their slot.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Display(page, ".ad-slot") == "none"; }));
  EXPECT_EQ(Display(page, ".host-slot"), "none");
  EXPECT_EQ(content::EvalJs(page, "!!window.okLoaded").ExtractBool(), true);
  EXPECT_EQ(content::EvalJs(page, "!!window.bannerLoaded").ExtractBool(),
            false);

  // Counts are per tab and per page: a second tab counts its own, a plain page counts none.
  const std::string other = Open("/tabs/a.html");
  EXPECT_EQ(TabField(other, "blockedCount"), base::Value(0));
  EXPECT_EQ(TabField(row, "blockedCount"), base::Value(2));
}

// Turning blocking off on a site excepts that site only: a subdomain is still blocked, as its state says.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerTheSiteSwitchLeavesSubdomainsBlocked) {
  const std::string row = Open(kAds, "site.localhost");
  WaitForSubresources(Contents(row));
  content::TestNavigationObserver reload(Contents(row));
  ASSERT_TRUE(SetSiteEnabled(row, false)->is_value_json());
  reload.Wait();
  WaitForSubresources(Contents(row));
  EXPECT_EQ(Seen(kBanner, "site.localhost"), 1);

  const std::string sub = Open(kAds, "mail.site.localhost");
  WaitForSubresources(Contents(sub));
  EXPECT_EQ(Seen(kBanner, "mail.site.localhost"), 0);
  EXPECT_EQ(TabField(sub, "blockingEnabled"), base::Value(true));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return TabField(sub, "blockedCount") == base::Value(2); }));
}

// 12.14: "per-site toggle reloads and persists". The exception survives a restart.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       PRE_CluBlockerTheSiteSwitchReloadsAndPersists) {
  const std::string row = Open(kAds);
  WaitForSubresources(Contents(row));
  ASSERT_EQ(Seen(kBanner), 0);
  ForgetRequests();
  content::TestNavigationObserver reload(Contents(row));
  ASSERT_TRUE(SetSiteEnabled(row, false)->is_value_json());
  // The tab reloads by itself once the exception is in place.
  reload.Wait();
  WaitForSubresources(Contents(row));
  EXPECT_EQ(Seen(kBanner), 1);
  EXPECT_EQ(Seen(kPixel, "tracker.localhost"), 1);
  EXPECT_EQ(TabField(row, "blockingEnabled"), base::Value(false));
  EXPECT_EQ(TabField(row, "blockedCount"), base::Value(0));
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "block");
  EXPECT_FALSE(site().IsBlockingEnabled("127.0.0.1"));
}

IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerTheSiteSwitchReloadsAndPersists) {
  EXPECT_FALSE(site().IsBlockingEnabled("127.0.0.1"));
  const std::string row = Open(kAds);
  WaitForSubresources(Contents(row));
  EXPECT_EQ(Seen(kBanner), 1);
  // Back on: the next page is blocked again.
  ForgetRequests();
  content::TestNavigationObserver reload(Contents(row));
  ASSERT_TRUE(SetSiteEnabled(row, true)->is_value_json());
  reload.Wait();
  WaitForSubresources(Contents(row));
  EXPECT_EQ(Seen(kBanner), 0);
  EXPECT_TRUE(site().IsBlockingEnabled("127.0.0.1"));
}

// Settings' switches. Off stops blocking everywhere at once and says so
// in every tab; each list goes and comes back on its own; the cookie banners hide only while asked.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerTheGlobalSwitchesTurnItAndItsListsOff) {
  CluAppSettings* settings = CluAppSettings::Get();
  const std::string version = blocker().rules_version();
  const std::string row = Open(kAds);
  WaitForSubresources(Contents(row));
  ASSERT_EQ(Seen(kBanner), 0);
  EXPECT_TRUE(window().CanRunCommand("blocking.turnOff"));

  auto reload = [&] {
    ForgetRequests();
    content::TestNavigationObserver observer(Contents(row));
    Contents(row)->GetController().Reload(content::ReloadType::BYPASSING_CACHE,
                                          false);
    observer.Wait();
    WaitForSubresources(Contents(row));
  };
  // The rules go in asynchronously, so the page reloads until it sees them.
  auto sees = [&](int banner, int pixel) {
    for (int i = 0; i < 100; ++i) {
      reload();
      if (Seen(kBanner) == banner &&
          Seen(kPixel, "tracker.localhost") == pixel) {
        return true;
      }
    }
    return false;
  };
  settings->SetGlobal(kBlockingEnabledKey, base::Value(false));
  EXPECT_TRUE(sees(1, 1));
  EXPECT_EQ(TabField(row, "blockingEnabled"), base::Value(false));
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "block");
  EXPECT_FALSE(window().CanRunCommand("blocking.turnOff"));
  EXPECT_FALSE(window().CanRunCommand("blocking.turnOn"));
  // The lists stay installed for when it is on again.
  EXPECT_EQ(blocker().rules_version(), version);
  settings->SetGlobal(kBlockingEnabledKey, base::Value(true));
  EXPECT_TRUE(sees(0, 0));
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "none");

  settings->SetGlobal(kBlockingAdsKey, base::Value(false));
  EXPECT_TRUE(sees(1, 0));
  EXPECT_NE(blocker().rules_version(), version);
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "block");
  settings->SetGlobal(kBlockingTrackersKey, base::Value(false));
  EXPECT_TRUE(sees(1, 1));
  settings->SetGlobal(kBlockingAdsKey, base::Value(true));
  settings->SetGlobal(kBlockingTrackersKey, base::Value(true));
  EXPECT_TRUE(sees(0, 0));
  EXPECT_EQ(blocker().rules_version(), version);

  const GURL url = Contents(row)->GetLastCommittedURL();
  EXPECT_EQ(blocker().CosmeticCss(url).find("#onetrust-banner-sdk"),
            std::string::npos);
  settings->SetGlobal(kBlockingCookieBannersKey, base::Value(true));
  EXPECT_NE(blocker().CosmeticCss(url).find("#onetrust-banner-sdk"),
            std::string::npos);
  settings->SetGlobal(kBlockingCookieBannersKey, base::Value(false));
}

// Settings ▸ Advanced ▸ Dark websites: the profile draws pages dark only while Rio looks dark, and a site kept light
// refuses it in its page as soon as it joins the list.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluDarkWebsitesFollowRiosLookAndLeaveSitesLight) {
  CluAppSettings* settings = CluAppSettings::Get();
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  settings->SetGlobal(kAppearanceModeKey, base::Value("dark"));
  EXPECT_FALSE(prefs->GetBoolean(prefs::kWebKitForceDarkModeEnabled));
  settings->SetGlobal(kDarkWebsitesKey, base::Value(true));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kWebKitForceDarkModeEnabled));
  settings->SetGlobal(kAppearanceModeKey, base::Value("light"));
  EXPECT_FALSE(prefs->GetBoolean(prefs::kWebKitForceDarkModeEnabled));
  settings->SetGlobal(kAppearanceModeKey, base::Value("dark"));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kWebKitForceDarkModeEnabled));

  const std::string row = Open("/tabs/a.html", "light.localhost");
  auto scheme = [&] {
    return content::EvalJs(
               Contents(row),
               "getComputedStyle(document.documentElement).colorScheme")
        .ExtractString();
  };
  EXPECT_EQ(scheme().find("only"), std::string::npos);
  const base::Value site = TabField(row, "site");
  ASSERT_TRUE(site.is_string());
  base::ListValue light;
  light.Append(site.GetString());
  settings->SetGlobal(kLightSitesKey, base::Value(std::move(light)));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::WaitForLoadStop(Contents(row)) &&
           scheme().find("only") != std::string::npos;
  }));

  settings->SetGlobal(kLightSitesKey, base::Value(base::ListValue()));
  settings->SetGlobal(kDarkWebsitesKey, base::Value(false));
  settings->SetGlobal(kAppearanceModeKey, base::Value("auto"));
}

// My filters: the user's own rules block and allow over the lists', hide on top of them, and go when the setting
// does. Rules Chromium refuses cost nothing else.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest, CluBlockerMyFiltersGoOverTheLists) {
  CluAppSettings* settings = CluAppSettings::Get();
  const std::string row = Open(kAds);
  WaitForSubresources(Contents(row));
  ASSERT_EQ(Seen(kBanner), 0);
  auto sees = [&](int banner, int pixel) {
    for (int i = 0; i < 100; ++i) {
      ForgetRequests();
      content::TestNavigationObserver observer(Contents(row));
      Contents(row)->GetController().Reload(
          content::ReloadType::BYPASSING_CACHE, false);
      observer.Wait();
      WaitForSubresources(Contents(row));
      if (Seen(kBanner) == banner &&
          Seen(kPixel, "tracker.localhost") == pixel) {
        return true;
      }
    }
    return false;
  };
  // The list blocks the banner, and this allows it; its selector is excepted too.
  settings->SetGlobal(kBlockingMyFiltersKey, base::test::ParseJson(R"({
      "text":"", "rules":[{"action":{"type":"allow"},"condition":{"urlFilter":"/ads/banner.js"}}],
      "cosmetic":{"exceptions":{"localhost":[".ad-slot"],"127.0.0.1":[".ad-slot"]}}})"));
  EXPECT_TRUE(sees(1, 0));
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "block");

  // With both lists off, only this blocks.
  settings->SetGlobal(kBlockingAdsKey, base::Value(false));
  settings->SetGlobal(kBlockingTrackersKey, base::Value(false));
  settings->SetGlobal(kBlockingMyFiltersKey, base::test::ParseJson(R"({
      "text":"", "rules":[{"action":{"type":"block"},"condition":{"requestDomains":["tracker.localhost"]}}],
      "cosmetic":{"generic":[".ad-slot"]}})"));
  EXPECT_TRUE(sees(1, 0));
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "none");

  // A rule Chromium refuses (no resource type is left) drops My filters' rules and nothing more.
  settings->SetGlobal(kBlockingMyFiltersKey, base::test::ParseJson(R"({
      "text":"", "rules":[{"action":{"type":"block"},"condition":{"urlFilter":"/ads/","resourceTypes":[]}}],
      "cosmetic":{}})"));
  EXPECT_TRUE(sees(1, 1));
  settings->SetGlobal(kBlockingAdsKey, base::Value(true));
  settings->SetGlobal(kBlockingTrackersKey, base::Value(true));
  settings->SetGlobal(kBlockingMyFiltersKey, base::Value());
  EXPECT_TRUE(sees(0, 0));
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "none");
}

// A list added by its address is read, blocks and hides like the built-in ones, and goes when it is turned off. One
// that is a page says so and costs the built-in lists nothing.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerAddedListsBlockUntilTheyAreTurnedOff) {
  CluAppSettings* settings = CluAppSettings::Get();
  const std::string url =
      embedded_test_server()->GetURL("/blocker/filters.txt").spec();
  auto set = [&](const std::string& address, bool on) {
    settings->SetGlobal(
        kBlockingListsKey,
        base::Value(base::ListValue().Append(base::DictValue()
                                                 .Set("url", address)
                                                 .Set("name", "Fixture")
                                                 .Set("on", on))));
  };
  // The page's hiding CSS tells when the rules' version is in: both come from the same compile.
  auto version = [&] { return blocker().rules_version(); };
  // Both built-in lists off, each compile in before the next: the version then is the one with no added list.
  for (const char* key : {kBlockingAdsKey, kBlockingTrackersKey}) {
    const std::string on = version();
    settings->SetGlobal(key, base::Value(false));
    ASSERT_TRUE(base::test::RunUntil([&] { return version() != on; }));
  }
  const std::string without = version();
  set(url, true);
  ASSERT_TRUE(base::test::RunUntil([&] { return version() != without; }));
  ASSERT_EQ(CluFilterLists::Get()->List().size(), 1u);
  EXPECT_EQ(CluFilterLists::Get()->List()[0].filters, 3);
  EXPECT_FALSE(CluFilterLists::Get()->List()[0].failed);
  ForgetRequests();
  std::string row = Open(kAds);
  WaitForSubresources(Contents(row));
  EXPECT_EQ(Seen(kBanner), 0);
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "none");

  set(url, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return version() == without; }));
  row = Open(kAds);
  WaitForSubresources(Contents(row));
  EXPECT_EQ(Seen(kBanner), 1);
  EXPECT_EQ(Display(Contents(row), ".ad-slot"), "block");

  set(embedded_test_server()->GetURL(kAds).spec(), true);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return CluFilterLists::Get()->List()[0].failed; }));
  EXPECT_EQ(version(), without);
}

// A row that does not exist, or a page with no site, changes nothing.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerTheSwitchNeedsARowWithASite) {
  mojom::CallResultPtr unknown =
      SetSiteEnabled("00000000-0000-4000-8000-0000000000aa", false);
  ASSERT_TRUE(unknown->is_error());
  EXPECT_EQ(unknown->get_error()->code, mojom::ErrorCode::kNotFound);
  const std::string blank = window().CreateRow(GURL("about:blank"),
                                               std::nullopt, true).value_or("");
  ASSERT_FALSE(blank.empty());
  mojom::CallResultPtr no_site = SetSiteEnabled(blank, false);
  ASSERT_TRUE(no_site->is_error());
  EXPECT_EQ(no_site->get_error()->reason, "no-site");
  EXPECT_TRUE(site().exceptions().empty());
}

// The first page after launch is already blocked. The page is on the command line, so it starts
// loading while the profile and its blocker are still coming up; the navigation throttle holds it until the rules
// are in place.
class CluBlockerLaunchBrowserTest : public CluBlockerBrowserTest {
 protected:
  CluBlockerLaunchBrowserTest() {
    set_open_about_blank_on_browser_launch(false);
    accept_before_launch_ = true;
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    CluBlockerBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendArg(embedded_test_server()->GetURL(kAds).spec());
  }
};

IN_PROC_BROWSER_TEST_F(CluBlockerLaunchBrowserTest,
                       CluBlockerTheFirstPageAfterLaunchIsBlocked) {
  content::WebContents* page = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    page = browser()->tab_strip_model()->GetActiveWebContents();
    return page && page->GetLastCommittedURL().path() == kAds;
  }));
  ASSERT_TRUE(content::WaitForLoadStop(page));
  WaitForSubresources(page);
  EXPECT_EQ(Seen(kOk), 1);
  EXPECT_EQ(Seen(kBanner), 0);
  EXPECT_EQ(Seen(kPixel, "tracker.localhost"), 0);
  EXPECT_EQ(Display(page, ".ad-slot"), "none");
}

// Private windows block with the profile's lists (blocking still applies there).
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest, CluBlockerBlocksInAPrivateWindow) {
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito, embedded_test_server()->GetURL(kAds)));
  content::WebContents* page =
      incognito->GetTabStripModel()->GetActiveWebContents();
  WaitForSubresources(page);
  EXPECT_EQ(Seen(kOk), 1);
  EXPECT_EQ(Seen(kBanner), 0);
  EXPECT_EQ(Seen(kPixel, "tracker.localhost"), 0);
}

// The blocker's host is invisible: Chromium's extensions page and Clu's action row never list it.
IN_PROC_BROWSER_TEST_F(CluBlockerBrowserTest,
                       CluBlockerTheComponentExtensionStaysOutOfSight) {
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(browser()->GetProfile())
          ->enabled_extensions()
          .GetByID(kCluExtensionId);
  ASSERT_TRUE(extension);
  EXPECT_FALSE(extensions::ui_util::ShouldDisplayInExtensionSettings(*extension));
  const base::DictValue state = window().CurrentState();
  const base::Value* row = state.FindDict("windows")
                               ->FindDict(window().window_id())
                               ->Find("actionRow");
  EXPECT_TRUE(!row || row->is_none());
  EXPECT_FALSE(blocker().rules_version().empty());
}

}  // namespace
}  // namespace clu
