// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#import <AppKit/AppKit.h>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/system/clu_focus_state.h"
#include "clu/browser/system/clu_system_hooks.h"
#include "clu/browser/system/clu_system_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/download/public/common/download_item.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest_mac.h"

// The Services messages of the real provider (clu_system_mac.mm), called as macOS calls them.
@interface NSObject (CluServicesForTesting)
- (void)openInRio:(NSPasteboard*)pboard userData:(NSString*)userData error:(NSString* __autoreleasing*)error;
- (void)sendToRioSpace:(NSPasteboard*)pboard userData:(NSString*)userData error:(NSString* __autoreleasing*)error;
@end

// The macOS beta switches: each is off by default and does nothing while off;
// on, Spotlight indexes the spaces' rows and a result opens in its space, a Focus filter shows its space, the menu bar
// extra reads the current space, Shortcuts reach the current tab, Services and Dock drops open in the current space.
// The Mac parts (Core Spotlight, the status item, the Services provider) are a recording fake here.
namespace clu::system {
namespace {

class FakePlatform : public CluSystemService::Platform {
 public:
  void IndexSpotlight(const std::vector<SpotlightItem>& items, const std::vector<std::string>& stale) override {
    ++index_calls;
    indexed = items;
    deleted.insert(deleted.end(), stale.begin(), stale.end());
  }
  void ReplaceSpotlight(const std::vector<SpotlightItem>& items) override {
    ++replaces;
    indexed = items;
  }
  void ClearSpotlight() override {
    ++clears;
    indexed.clear();
  }
  void SetMenuBarExtra(bool shown) override { menu_bar = shown; }
  void SetServicesProvider(bool on) override { services = on; }
  std::string AppleEventSender() override { return sender; }
  void ActivateApp() override { ++activations; }
  void ReadFocusFilter() override { ++focus_reads; }
  void UpdateShortcutParameters() override { ++shortcut_updates; }

  int index_calls = 0;
  int replaces = 0;
  int focus_reads = 0;
  int shortcut_updates = 0;
  int clears = 0;
  int activations = 0;
  std::vector<SpotlightItem> indexed;
  std::vector<std::string> deleted;
  bool menu_bar = false;
  bool services = false;
  std::string sender;
};

class CluSystemBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(base::test::RunUntil([&] {
      CluSpacesService* spaces = CluSpacesService::Get();
      return spaces && !spaces->list().spaces().empty();
    }));
    CluSystemService* service = CluSystemService::Get();
    service->ResetForTesting();
    auto fake = std::make_unique<FakePlatform>();
    fake_ = fake.get();
    service->SetPlatformForTesting(std::move(fake));
    service->Start();
    ASSERT_TRUE(service->started());
  }

  void TearDownOnMainThread() override {
    for (const char* key : {kBetaSpotlightKey, kBetaFocusFiltersKey, kBetaMenuBarExtraKey, kBetaShortcutsKey,
                            kBetaShareToRioKey}) {
      CluAppSettings::Get()->SetGlobal(key, base::Value(false));
    }
    CluSystemService::Get()->ResetForTesting();
    fake_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluSystemService& service() { return *CluSystemService::Get(); }

  void Switch(const char* key, bool on) { CluAppSettings::Get()->SetGlobal(key, base::Value(on)); }

  GURL Page(const std::string& path) { return embedded_test_server()->GetURL("rio.test", path); }

  std::string NewSpace(const std::string& name) {
    const std::string home = window().space_id();
    base::expected<std::string, SpacesError> created =
        space_actions::CreateSpace(&window(), name, std::nullopt, std::nullopt, std::nullopt);
    EXPECT_TRUE(created.has_value());
    // Creating switches the window; tests start from the first space again.
    EXPECT_TRUE(base::test::RunUntil([&] { return window().space_id() == *created; }));
    window().ShowSpace(home);
    return created.value_or(std::string());
  }

  GURL ActiveUrl() {
    tabs::TabInterface* tab = window().ActiveTab();
    return tab && tab->GetContents() ? tab->GetContents()->GetVisibleURL() : GURL();
  }

  raw_ptr<FakePlatform> fake_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemEverySwitchIsOffAndDoesNothing) {
  for (const char* key : {kBetaSpotlightKey, kBetaFocusFiltersKey, kBetaMenuBarExtraKey, kBetaShortcutsKey,
                          kBetaShareToRioKey}) {
    EXPECT_FALSE(CluSystemService::Enabled(key)) << key;
  }
  EXPECT_EQ(fake_->index_calls, 0);
  EXPECT_FALSE(fake_->menu_bar);
  EXPECT_FALSE(fake_->services);

  const GURL url = Page("/title1.html");
  const std::string here = window().space_id();
  EXPECT_FALSE(service().OpenSpotlightItem(SpotlightItemId(here, url.spec())));
  EXPECT_FALSE(WillContinueSpotlightActivity("com.apple.corespotlightitem"));
  fake_->sender = kDockBundleId;
  EXPECT_FALSE(OpenUrlsDroppedOnDock({url}));
  EXPECT_FALSE(service().OpenServiceText(url.spec()));
  EXPECT_FALSE(service().SendServiceTextToSpace(url.spec(), here));
  EXPECT_FALSE(service().CurrentTab());
  EXPECT_FALSE(service().OpenUrlInSpace(url, here));
  EXPECT_FALSE(service().SavePageToLibrary());
  EXPECT_FALSE(service().TidyTodayTabs(base::DoNothing()));
  EXPECT_TRUE(service().Spaces().empty());
  service().SetFocusFilter(FocusFilter{here, true});
  EXPECT_FALSE(ActiveFocusFilter());
  EXPECT_EQ(fake_->activations, 0);
  EXPECT_EQ(fake_->replaces, 0);
  EXPECT_EQ(fake_->focus_reads, 0);
  EXPECT_EQ(fake_->shortcut_updates, 0);
}

// Tabs in Spotlight and Spaces for Focus modes are held, so stored on they still do
// nothing: no index, no Spotlight result, no Focus filter read.
IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemHeldSwitchesStoredOnDoNothing) {
  const GURL url = Page("/title2.html");
  ASSERT_TRUE(window().CreateRow(url, std::nullopt, /*activate=*/true).has_value());
  const int focus_reads = fake_->focus_reads;
  Switch(kBetaSpotlightKey, true);
  Switch(kBetaFocusFiltersKey, true);
  EXPECT_FALSE(CluSystemService::Enabled(kBetaSpotlightKey));
  EXPECT_FALSE(CluSystemService::Enabled(kBetaFocusFiltersKey));
  service().RefreshSpotlight();
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(fake_->replaces, 0);
  EXPECT_EQ(fake_->index_calls, 0);
  EXPECT_TRUE(fake_->indexed.empty());
  EXPECT_TRUE(service().indexed_ids_for_testing().empty());
  EXPECT_FALSE(service().OpenSpotlightItem(SpotlightItemId(window().space_id(), url.spec())));
  EXPECT_EQ(fake_->focus_reads, focus_reads);
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, DISABLED_CluSystemSpotlightIndexesRowsAndOffRemovesTheIndex) {
  const GURL url = Page("/title2.html");
  ASSERT_TRUE(window().CreateRow(url, std::nullopt, /*activate=*/true).has_value());

  Switch(kBetaSpotlightKey, true);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return std::ranges::any_of(fake_->indexed, [&](const SpotlightItem& item) { return item.url == url.spec(); });
  }));
  // The first index replaces what an earlier run left (its ids are not known); later ones update by id.
  EXPECT_EQ(fake_->replaces, 1);
  EXPECT_EQ(fake_->index_calls, 0);
  service().RefreshSpotlight();
  ASSERT_TRUE(base::test::RunUntil([&] { return fake_->index_calls == 1; }));
  EXPECT_EQ(fake_->replaces, 1);
  for (const SpotlightItem& item : fake_->indexed) {
    EXPECT_TRUE(GURL(item.url).SchemeIsHTTPOrHTTPS()) << item.url;
    EXPECT_TRUE(ParseSpotlightItemId(item.id)) << item.id;
  }
  EXPECT_FALSE(service().indexed_ids_for_testing().empty());
  EXPECT_TRUE(WillContinueSpotlightActivity("com.apple.corespotlightitem"));

  Switch(kBetaSpotlightKey, false);
  EXPECT_EQ(fake_->clears, 1);
  EXPECT_TRUE(fake_->indexed.empty());
  EXPECT_TRUE(service().indexed_ids_for_testing().empty());
  // Off stays off: a refresh indexes nothing.
  const int calls = fake_->index_calls;
  service().RefreshSpotlight();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(fake_->index_calls, calls);
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, DISABLED_CluSystemSpotlightResultOpensInItsSpace) {
  const std::string work = NewSpace("Work");
  ASSERT_NE(window().space_id(), work);
  Switch(kBetaSpotlightKey, true);
  const GURL url = Page("/title3.html");

  EXPECT_FALSE(service().OpenSpotlightItem("junk"));
  EXPECT_FALSE(service().OpenSpotlightItem(SpotlightItemId(work, "javascript:alert(1)")));
  ASSERT_TRUE(service().OpenSpotlightItem(SpotlightItemId(work, url.spec())));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == work && ActiveUrl() == url; }));
  EXPECT_TRUE(window().model()->IsInSpace(window().model()->tree().Today(work).front(), work));

  // A space that is gone: the page opens in the current space.
  const GURL other = Page("/title1.html");
  ASSERT_TRUE(service().OpenSpotlightItem(SpotlightItemId("s-gone", other.spec())));
  ASSERT_TRUE(base::test::RunUntil([&] { return ActiveUrl() == other; }));
  EXPECT_EQ(window().space_id(), work);
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, DISABLED_CluSystemSpotlightResultShowsTheTabItHas) {
  const std::string here = window().space_id();
  const GURL pinned_url = Page("/title1.html");
  const GURL open_url = Page("/title2.html");
  base::expected<std::string, std::string> pinned = window().CreateRow(pinned_url, std::nullopt, true);
  ASSERT_TRUE(pinned.has_value());
  ASSERT_TRUE(window().TogglePin(*pinned).has_value());
  base::expected<std::string, std::string> open = window().CreateRow(open_url, std::nullopt, true);
  ASSERT_TRUE(open.has_value());
  ASSERT_TRUE(window().CreateRow(Page("/title3.html"), std::nullopt, true).has_value());
  Switch(kBetaSpotlightKey, true);
  const size_t pinned_count = window().model()->tree().Pinned(here).size();
  const size_t today_count = window().model()->tree().Today(here).size();

  // A pinned result and an open-tab result show their rows; no copy joins Today.
  ASSERT_TRUE(service().OpenSpotlightItem(SpotlightItemId(here, pinned_url.spec())));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == *pinned; }));
  ASSERT_TRUE(service().OpenSpotlightItem(SpotlightItemId(here, open_url.spec())));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == *open; }));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(window().model()->tree().Pinned(here).size(), pinned_count);
  EXPECT_EQ(window().model()->tree().Today(here).size(), today_count);

  // A URL no row shows (history) opens a new Today tab.
  const GURL visited = Page("/simple.html");
  ASSERT_TRUE(service().OpenSpotlightItem(SpotlightItemId(here, visited.spec())));
  ASSERT_TRUE(base::test::RunUntil([&] { return ActiveUrl() == visited; }));
  EXPECT_EQ(window().model()->tree().Today(here).size(), today_count + 1);
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, DISABLED_CluSystemFocusFilterShowsItsSpaceAndOffClearsIt) {
  const std::string home = window().space_id();
  const std::string work = NewSpace("Work");
  Switch(kBetaFocusFiltersKey, true);

  // Turning it on reads the filter of a Focus that is already on.
  EXPECT_EQ(fake_->focus_reads, 1);

  service().SetFocusFilter(FocusFilter{"s-unknown", true});
  EXPECT_FALSE(ActiveFocusFilter());

  service().SetFocusFilter(FocusFilter{work, true});
  ASSERT_TRUE(ActiveFocusFilter());
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == work; }));
  EXPECT_TRUE(HiddenByFocus(ActiveFocusFilter(), home, window().space_id()));
  EXPECT_FALSE(HiddenByFocus(ActiveFocusFilter(), work, window().space_id()));

  // The Focus ends: every space shows again.
  service().SetFocusFilter(std::nullopt);
  EXPECT_FALSE(ActiveFocusFilter());

  // Switching the feature off drops a filter that is on.
  service().SetFocusFilter(FocusFilter{work, true});
  ASSERT_TRUE(ActiveFocusFilter());
  Switch(kBetaFocusFiltersKey, false);
  EXPECT_FALSE(ActiveFocusFilter());
  Switch(kBetaFocusFiltersKey, true);
  EXPECT_EQ(fake_->focus_reads, 2);
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemMenuBarExtraReadsTheCurrentSpace) {
  Switch(kBetaMenuBarExtraKey, true);
  EXPECT_TRUE(fake_->menu_bar);
  const SpaceEntry* space = CluSpacesService::Get()->list().FindSpace(window().space_id());
  ASSERT_TRUE(space);
  const std::vector<MenuBarItem> items = service().MenuBarItems();
  ASSERT_GE(items.size(), 4u);
  EXPECT_EQ(items.front().title, ShortTitle(space->name, kMenuBarMaxTitle));
  EXPECT_FALSE(items.front().enabled);
  const MenuBarItem& new_tab = items[items.size() - 2];
  EXPECT_EQ(new_tab.title, "New Tab in");
  EXPECT_TRUE(std::ranges::any_of(new_tab.children, [&](const MenuBarItem& item) {
    return item.space_id == window().space_id() && item.action == MenuBarAction::kNewTab;
  }));
  EXPECT_EQ(items.back().action, MenuBarAction::kOpenRio);

  service().RunMenuBarAction(MenuBarAction::kNewTab, window().space_id());
  EXPECT_TRUE(base::test::RunUntil([&] { return window().command_session().has_value(); }));

  Switch(kBetaMenuBarExtraKey, false);
  EXPECT_FALSE(fake_->menu_bar);
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemMenuBarNowPlayingShowsItsSpace) {
  net::EmbeddedTestServer clu_data;
  clu_data.ServeFilesFromSourceDirectory("clu/test/data");
  ASSERT_TRUE(clu_data.Start());
  const std::string home = window().space_id();
  const std::string work = NewSpace("Work");
  Switch(kBetaMenuBarExtraKey, true);

  base::expected<std::string, std::string> audio =
      window().CreateRow(clu_data.GetURL("/tabs/audio.html"), std::nullopt, true);
  ASSERT_TRUE(audio.has_value());
  ASSERT_TRUE(content::WaitForLoadStop(window().ActiveTab()->GetContents()));
  content::WebContents* playing = window().ActiveTab()->GetContents();
  EXPECT_EQ("running", content::EvalJs(playing, "startTone()"));
  ASSERT_TRUE(base::test::RunUntil([&] { return playing->IsCurrentlyAudible(); }));

  // The window goes to Work; the page keeps playing in its strip.
  window().ShowSpace(work);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == work; }));
  service().RunMenuBarAction(MenuBarAction::kShowPlaying);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == home && window().ActiveRowId() == *audio; }));
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemMenuBarNewTabOpensAWindowWhenNoneIs) {
  const std::string work = NewSpace("Work");
  Switch(kBetaMenuBarExtraKey, true);
  // Rio stays in the Dock after its last window closes.
  ScopedKeepAlive keep_alive(KeepAliveOrigin::PANEL_VIEW, KeepAliveRestartOption::DISABLED);
  CloseBrowserSynchronously(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !mini_windows::LastMainWindow(); }));

  service().RunMenuBarAction(MenuBarAction::kNewTab, work);
  ASSERT_TRUE(base::test::RunUntil([&] {
    CluWindowState* opened = mini_windows::LastMainWindow();
    return opened && opened->space_id() == work && opened->command_session().has_value();
  }));
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemShortcutsReachTheCurrentTabAndSpaces) {
  const std::string work = NewSpace("Work");
  Switch(kBetaShortcutsKey, true);

  // Siri hears the space names when the switch turns on and after each change to the spaces.
  EXPECT_EQ(fake_->shortcut_updates, 1);
  const int updates = fake_->shortcut_updates;
  NewSpace("Reading");
  EXPECT_GT(fake_->shortcut_updates, updates);

  const std::vector<std::pair<std::string, std::string>> spaces = service().Spaces();
  EXPECT_TRUE(std::ranges::any_of(spaces, [&](const auto& space) { return space.first == work; }));

  const GURL url = Page("/title2.html");
  EXPECT_FALSE(service().OpenUrlInSpace(GURL("file:///etc/hosts"), std::string()));
  EXPECT_FALSE(service().OpenUrlInSpace(url, "s-unknown"));
  ASSERT_TRUE(service().OpenUrlInSpace(url, std::string()));
  ASSERT_TRUE(base::test::RunUntil([&] { return ActiveUrl() == url; }));
  ASSERT_TRUE(content::WaitForLoadStop(window().ActiveTab()->GetContents()));
  const auto tab = service().CurrentTab();
  ASSERT_TRUE(tab);
  EXPECT_EQ(tab->first, url.spec());
  EXPECT_FALSE(tab->second.empty());

  ASSERT_TRUE(service().OpenSpace(work));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == work; }));
  EXPECT_FALSE(service().OpenSpace("s-unknown"));
  EXPECT_FALSE(service().OpenSpace("bad id\n"));

  // Tidy: two hosts interleaved come out grouped.
  const GURL a1 = embedded_test_server()->GetURL("a.rio.test", "/title1.html");
  const GURL b1 = embedded_test_server()->GetURL("b.rio.test", "/title1.html");
  const GURL a2 = embedded_test_server()->GetURL("a.rio.test", "/title2.html");
  for (const GURL& each : {a2, b1, a1}) {
    ASSERT_TRUE(window().CreateRow(each, work, /*activate=*/false).has_value());
  }
  base::test::TestFuture<bool> tidied;
  ASSERT_TRUE(service().TidyTodayTabs(tidied.GetCallback()));
  EXPECT_TRUE(tidied.Get());
  std::vector<std::string> hosts;
  for (const std::string& id : window().model()->tree().Today(work)) {
    hosts.emplace_back(GURL(window().model()->tree().Get(id)->url).host());
  }
  ASSERT_EQ(hosts.size(), 3u);
  EXPECT_EQ(hosts[0], hosts[1]);
  EXPECT_NE(hosts[1], hosts[2]);
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemSavePageKeepsAnEarlierFileOfTheSameName) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir downloads;
  ASSERT_TRUE(downloads.CreateUniqueTempDir());
  browser()->GetProfile()->GetPrefs()->SetFilePath(prefs::kDownloadDefaultDirectory, downloads.GetPath());
  Switch(kBetaShortcutsKey, true);
  ASSERT_TRUE(window().CreateRow(Page("/title2.html"), std::nullopt, true).has_value());
  ASSERT_TRUE(content::WaitForLoadStop(window().ActiveTab()->GetContents()));

  const base::FilePath first = downloads.GetPath().AppendASCII("Title Of Awesomeness.mhtml");
  const base::FilePath second = downloads.GetPath().AppendASCII("Title Of Awesomeness (1).mhtml");
  // The page is written in parts: a file is whole once it ends with its closing boundary.
  auto whole = [](const base::FilePath& path) {
    std::string text;
    if (!base::ReadFileToString(path, &text)) {
      return false;
    }
    const size_t at = text.find("boundary=\"");
    const size_t end = at == std::string::npos ? at : text.find('"', at + 10);
    if (end == std::string::npos) {
      return false;
    }
    const std::string close = base::StrCat({"--", text.substr(at + 10, end - at - 10), "--"});
    return base::EndsWith(base::TrimWhitespaceASCII(text, base::TRIM_TRAILING), close);
  };
  ASSERT_TRUE(service().SavePageToLibrary());
  ASSERT_TRUE(base::test::RunUntil([&] { return whole(first); }));
  std::string before;
  ASSERT_TRUE(base::ReadFileToString(first, &before));
  ASSERT_TRUE(service().SavePageToLibrary());
  ASSERT_TRUE(base::test::RunUntil([&] { return whole(second); }));
  std::string after;
  ASSERT_TRUE(base::ReadFileToString(first, &after));
  EXPECT_EQ(before, after);
  // bt1477 #12: each save's download completes, so a quit after it asks about no download in progress.
  content::DownloadManager* downloads_manager = browser()->GetProfile()->GetDownloadManager();
  download::SimpleDownloadManager::DownloadVector items;
  EXPECT_TRUE(base::test::RunUntil([&] {
    items.clear();
    downloads_manager->GetAllDownloads(&items);
    return items.size() == 2u && std::ranges::all_of(items, [](const auto& item) {
             return item->GetState() == download::DownloadItem::COMPLETE;
           });
  })) << [&] {
    std::string states;
    for (const auto& item : items) {
      base::StrAppend(&states, {item->GetTargetFilePath().BaseName().AsUTF8Unsafe(), " state ",
                                base::NumberToString(static_cast<int>(item->GetState())), " danger ",
                                base::NumberToString(static_cast<int>(item->GetDangerType())), "; "});
    }
    return states;
  }();
  // A stuck save would hold the quit on Chromium's downloads alert: cancel it so the failure above is what shows.
  for (const auto& item : items) {
    if (item->GetState() == download::DownloadItem::IN_PROGRESS) {
      item->Cancel(/*user_cancel=*/false);
    }
  }
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemServicesAndDockDropsOpenInTheCurrentSpace) {
  Switch(kBetaShareToRioKey, true);
  EXPECT_TRUE(fake_->services);
  const std::string here = window().space_id();

  const GURL url = Page("/title1.html");
  EXPECT_FALSE(service().OpenServiceText("javascript:alert(1)"));
  EXPECT_FALSE(service().OpenServiceText("no address here"));
  ASSERT_TRUE(service().OpenServiceText("read " + url.spec() + " later"));
  ASSERT_TRUE(base::test::RunUntil([&] { return ActiveUrl() == url; }));
  EXPECT_EQ(window().space_id(), here);

  // Only the Dock's Apple event counts as a drop; a link from another app stays with the Mini window path.
  const GURL dropped = Page("/title2.html");
  fake_->sender = "com.apple.mail";
  EXPECT_FALSE(OpenUrlsDroppedOnDock({dropped}));
  fake_->sender = kDockBundleId;
  EXPECT_FALSE(OpenUrlsDroppedOnDock({dropped, GURL("file:///etc/hosts")}));
  ASSERT_TRUE(OpenUrlsDroppedOnDock({dropped}));
  ASSERT_TRUE(base::test::RunUntil([&] { return ActiveUrl() == dropped; }));
  EXPECT_EQ(window().space_id(), here);
  EXPECT_TRUE(window().model()->IsInSpace(window().model()->tree().Today(here).front(), here));

  Switch(kBetaShareToRioKey, false);
  EXPECT_FALSE(fake_->services);
  EXPECT_FALSE(OpenUrlsDroppedOnDock({dropped}));
}

IN_PROC_BROWSER_TEST_F(CluSystemBrowserTest, CluSystemServicesWithTheSwitchOffSayWhereToTurnItOn) {
  // The real Mac glue: macOS lists the Services from Info.plist either way, so its provider is always registered.
  std::unique_ptr<CluSystemService::Platform> mac = CreatePlatform();
  id provider = NSApp.servicesProvider;
  ASSERT_TRUE(provider);
  NSPasteboard* pboard = [NSPasteboard pasteboardWithUniqueName];
  [pboard clearContents];
  [pboard setString:@(Page("/title1.html").spec().c_str()) forType:NSPasteboardTypeString];
  const size_t rows = window().model()->tree().Today(window().space_id()).size();

  NSString* error = nil;
  [provider openInRio:pboard userData:@"" error:&error];
  EXPECT_NSEQ(error, @"Turn on Send to Rio in Rio Settings, New features (beta).");
  error = nil;
  [provider sendToRioSpace:pboard userData:@"" error:&error];
  EXPECT_NSEQ(error, @"Turn on Send to Rio in Rio Settings, New features (beta).");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(window().model()->tree().Today(window().space_id()).size(), rows);

  mac.reset();
  EXPECT_FALSE(NSApp.servicesProvider);
  [pboard releaseGlobally];
}

}  // namespace
}  // namespace clu::system
