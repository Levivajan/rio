// Copyright 2026 The Rio Authors. All rights reserved.

#include <optional>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/model/clu_menu_items.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_tab_group_mirror.h"
#include "clu/browser/ui/webui/clu_tab_menu.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/common/extension.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "url/gurl.h"

// Tab groups: the sidebar's menus make, leave, ungroup, close and reopen them, and
// extensions see and change them through chrome.tabs.group(), chrome.tabs.ungroup() and chrome.tabGroups
// (CluTabGroupMirror).
namespace clu {
namespace {

class CluTabGroupsBrowserTest : public extensions::ExtensionBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    extensions::ExtensionBrowserTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return window().model() && model().loaded(); }));
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluModelService& model() { return *window().model(); }
  const CluTabTree& tree() { return model().tree(); }
  TabStripModel& strip() { return *browser()->GetTabStripModel(); }
  std::string space() { return window().space_id(); }

  std::string Open(const std::string& page) {
    base::expected<std::string, std::string> id = window().CreateRow(
        embedded_test_server()->GetURL(base::StrCat({"/tabs/", page})),
        std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    tabs::TabInterface* tab = window().FindTab(id.value());
    EXPECT_TRUE(tab && content::WaitForLoadStop(tab->GetContents()));
    return id.value();
  }

  std::string GroupOf(const std::string& row_id) {
    const TabNode* row = tree().Get(row_id);
    return row ? row->group_id : "no row";
  }

  // The name of the strip group the row's page is in, or empty.
  std::string StripGroupOf(const std::string& row_id) {
    tabs::TabInterface* tab = window().FindTab(row_id);
    const std::optional<tab_groups::TabGroupId> group =
        tab ? tab->GetGroup() : std::nullopt;
    return group ? base::UTF16ToUTF8(strip()
                                         .group_model()
                                         ->GetTabGroup(*group)
                                         ->visual_data()
                                         ->title())
                 : std::string();
  }

  CluTabMenu::Request On(const std::string& menu, const std::string& node_id) {
    CluTabMenu::Request request;
    request.menu = menu;
    request.node_id = node_id;
    return request;
  }

  void Load() {
    base::FilePath root;
    ASSERT_TRUE(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &root));
    const extensions::Extension* extension =
        LoadExtension(root.AppendASCII("clu/test/data/extensions")
                          .AppendASCII("tab-automation"));
    ASSERT_TRUE(extension);
    extension_id_ = extension->id();
  }

  // What the async function body `script` returns in the extension's service worker, or its error's text.
  base::Value Run(const std::string& script) {
    return extensions::BackgroundScriptExecutor::ExecuteScript(
        profile(), extension_id_,
        base::StrCat({"(async () => {", script,
                      "})().then(r => chrome.test.sendScriptResult(r ?? null),"
                      " e => chrome.test.sendScriptResult(String(e)))"}),
        extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  }

  std::string extension_id_;
};

// New Group with N Tabs, Remove from Group, Close Group, Cmd+Shift+T and Ungroup.
IN_PROC_BROWSER_TEST_F(CluTabGroupsBrowserTest, CluTabGroupsFromTheMenus) {
  const std::string c = Open("c.html");
  const std::string b = Open("b.html");
  const std::string a = Open("a.html");
  CluTabMenu menu(window());
  CluTabMenu::Request many;
  many.menu = "row";
  many.node_id = a;
  many.tab_ids = {a, b, c};
  menu.Run(many, kMenuBulkGroup, std::string());
  const std::string group = GroupOf(a);
  ASSERT_FALSE(group.empty());
  EXPECT_EQ(GroupOf(b), group);
  EXPECT_EQ(GroupOf(c), group);

  menu.Run(On("row", c), kMenuGroupLeave, std::string());
  EXPECT_EQ(GroupOf(c), std::string());
  // The startup tab is the last row.
  std::vector<std::string> today = tree().Today(space());
  ASSERT_GE(today.size(), 3u);
  today.resize(3);
  EXPECT_EQ(today, (std::vector<std::string>{a, b, c}));

  // The whole group closes as one entry and comes back as it was.
  model().mutable_tree().MutableGroup(group)->name = "Trip";
  model().Commit();
  menu.Run(On("group", group), kMenuGroupClose, std::string());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !tree().Get(a) && !tree().Get(b); }));
  EXPECT_FALSE(tree().GetGroup(group));
  EXPECT_TRUE(tree().Get(c));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_RESTORE_TAB));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Get(a) && tree().Get(b); }));
  const std::string again = GroupOf(a);
  ASSERT_TRUE(tree().GetGroup(again));
  EXPECT_EQ(GroupOf(b), again);
  EXPECT_EQ(tree().GetGroup(again)->name, "Trip");

  menu.Run(On("group", again), kMenuGroupUngroup, std::string());
  EXPECT_FALSE(tree().GetGroup(again));
  EXPECT_EQ(GroupOf(a), std::string());
  EXPECT_TRUE(tree().Get(a));
}

// The rows' groups are what an extension reads.
IN_PROC_BROWSER_TEST_F(CluTabGroupsBrowserTest,
                       CluTabGroupsExtensionsSeeTheRowsGroups) {
  ASSERT_NO_FATAL_FAILURE(Load());
  const std::string b = Open("b.html");
  const std::string a = Open("a.html");
  const std::string group =
      window().CreateGroup({a, b}, "Trip", "green").value();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return StripGroupOf(a) == "Trip" && StripGroupOf(b) == "Trip";
  }));
  EXPECT_EQ(Run("const [g] = await chrome.tabGroups.query({});"
                "const tabs = await chrome.tabs.query({groupId: g.id});"
                "return `${g.title} ${g.color} ${tabs.length}`;"),
            base::Value("Trip green 2"));

  model().mutable_tree().MutableGroup(group)->name = "Later";
  model().Commit();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return StripGroupOf(a) == "Later"; }));
  ASSERT_TRUE(model().mutable_tree().Ungroup(group));
  model().Commit();
  ASSERT_TRUE(base::test::RunUntil([&] { return StripGroupOf(a).empty(); }));
  EXPECT_EQ(Run("return (await chrome.tabGroups.query({})).length;"),
            base::Value(0));
}

// What an extension does to the strip's groups reaches the rows, under the ids the extension holds.
IN_PROC_BROWSER_TEST_F(CluTabGroupsBrowserTest,
                       CluTabGroupsExtensionsChangeTheRowsGroups) {
  ASSERT_NO_FATAL_FAILURE(Load());
  const std::string c = Open("c.html");
  const std::string b = Open("b.html");
  const std::string a = Open("a.html");
  const auto tab = [](const std::string& page) {
    return base::StrCat({"(await chrome.tabs.query({})).find(t => "
                         "t.url.endsWith('",
                         page, "')).id"});
  };
  ASSERT_EQ(Run(base::StrCat(
                {"globalThis.made = await chrome.tabs.group({tabIds: [",
                 tab("a.html"), ", ", tab("b.html"),
                 "]});"
                 "await chrome.tabGroups.update(made, {title: 'Read',"
                 " color: 'red'}); return 'ok';"})),
            base::Value("ok"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const TabGroup* group = tree().GetGroup(GroupOf(a));
    return group && group->name == "Read";
  }));
  const std::string group = GroupOf(a);
  EXPECT_EQ(GroupOf(b), group);
  EXPECT_EQ(tree().GetGroup(group)->color, "red");
  EXPECT_EQ(GroupOf(c), std::string());

  // One more tab into the same group, and one out of it.
  ASSERT_EQ(Run(base::StrCat({"await chrome.tabs.group({groupId: made,"
                              " tabIds: [",
                              tab("c.html"),
                              "]}); await chrome.tabs.ungroup([", tab("a.html"),
                              "]); return 'ok';"})),
            base::Value("ok"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return GroupOf(c) == group && GroupOf(a).empty(); }));
  EXPECT_EQ(GroupOf(b), group);
  EXPECT_EQ(Run("return (await chrome.tabGroups.get(made)).title;"),
            base::Value("Read"));
}

// chrome.tabs.group() with a tab of another window moves it over first: it joins the group, in the group's space.
IN_PROC_BROWSER_TEST_F(CluTabGroupsBrowserTest,
                       CluTabGroupsAnExtensionBringsATabFromAnotherWindow) {
  ASSERT_NO_FATAL_FAILURE(Load());
  const std::string b = Open("b.html");
  const std::string home = space();
  const std::string away =
      CluSpacesService::Get()
          ->CreateSpace("Away", std::nullopt, std::nullopt, std::nullopt)
          .value();
  CluWindowState& other = *CluWindowState::GetOrCreate(CreateBrowser(profile()));
  other.ShowSpace(away);
  const std::string a =
      other
          .CreateRow(embedded_test_server()->GetURL("/tabs/a.html"), away,
                     /*activate=*/true)
          .value();
  ASSERT_TRUE(base::test::RunUntil([&] { return other.FindTab(a); }));
  ASSERT_TRUE(content::WaitForLoadStop(other.FindTab(a)->GetContents()));
  ASSERT_EQ(tree().Get(a)->space_id, away);
  ASSERT_EQ(Run("const all = await chrome.tabs.query({});"
                "const at = p => all.find(t => t.url.endsWith(p));"
                "await chrome.tabs.group({tabIds: [at('b.html').id,"
                " at('a.html').id], createProperties: {windowId:"
                " at('b.html').windowId}}); return 'ok';"),
            base::Value("ok"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !GroupOf(b).empty() && GroupOf(a) == GroupOf(b);
  }));
  EXPECT_EQ(tree().Get(a)->space_id, home);
}

// The strip never keeps a group the rows refuse: a favorite has none.
IN_PROC_BROWSER_TEST_F(CluTabGroupsBrowserTest, CluTabGroupsAFavoriteHasNone) {
  ASSERT_NO_FATAL_FAILURE(Load());
  const std::string a = Open("a.html");
  ASSERT_TRUE(
      window().MoveRows({a}, DropTarget::Favorite(0), false).has_value());
  Run("const [t] = await chrome.tabs.query({url: '*://*/tabs/a.html'});"
      "await chrome.tabs.group({tabIds: [t.id]}); return 'ok';");
  ASSERT_TRUE(base::test::RunUntil([&] { return StripGroupOf(a).empty(); }));
  EXPECT_EQ(GroupOf(a), std::string());
}

}  // namespace
}  // namespace clu
