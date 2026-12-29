// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_service.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_context_menu_model.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "clu/browser/importer/clu_import_service.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/ui/webui/clu_tab_hooks.h"
#include "clu/browser/site/clu_site_extension.h"
#include "clu/browser/site/clu_site_key.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_anchor_view.h"
#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/clu_command_bar.h"
#include "clu/browser/ui/webui/clu_extension_actions.h"
#include "clu/browser/ui/webui/clu_site_handlers.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_dialog_auto_confirm.h"
#include "extensions/browser/extension_host.h"
#include "extensions/browser/extension_host_test_helper.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/models/menu_model.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

// Current MV3 extensions run as in Chrome. The action row lists, pins and runs them over Chromium's own toolbar
// actions, popups
// hang from the clicked button, chrome.sidePanel opens next to the page card, chrome.tabs.create makes a Clu row,
// options open in a window of their own, typed chrome-extension:// URLs are refused, enable, disable, install prompt
// and removal work. The Web Store installs of uBlock Origin Lite and Bitwarden need the network and run by hand
// (MANUAL_, --run-manual).
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kHelloId[] = "mcckmealkdgpohljofgfdabgihifolmd";
constexpr char kSidePanelId[] = "jipcjgaggonhfhgpaoppmdjbbdllaffd";

base::FilePath FixtureExtension(const char* name) {
  base::FilePath root;
  CHECK(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &root));
  return root.AppendASCII("clu")
      .AppendASCII("test")
      .AppendASCII("data")
      .AppendASCII("extensions")
      .AppendASCII(name);
}

class CluExtensionsBrowserTest : public extensions::ExtensionBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    extensions::ExtensionBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    handler_ = std::make_unique<CluExtensionsHandler>(window().GetWeakPtr());
  }

  void TearDownOnMainThread() override {
    CluImportService::Get()->SetImportedExtensionsForTesting({});
    handler_.reset();
    extensions::ExtensionBrowserTest::TearDownOnMainThread();
  }

  // The last sidebar import listed `id`, imported into the Rio profile `into`.
  void ListImported(const std::string& id, const std::string& into) {
    CluImportService::Get()->SetImportedExtensionsForTesting(
        {SidebarExtension{.id = id, .name = "Listed", .profile_id = into}});
  }

  CluShell& shell() { return *CluShell::From(browser()); }
  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluExtensionsHandler& extensions_handler() { return *handler_; }
  std::string profile_id() { return window().site().profile_id(); }

  const extensions::Extension* Load(const char* name) {
    const extensions::Extension* extension =
        LoadExtension(FixtureExtension(name));
    EXPECT_TRUE(extension);
    return extension;
  }

  // windows[id].actionRow as published, or none.
  base::Value ActionRow() {
    const base::DictValue state = window().CurrentState();
    const base::Value* row = state.FindDict("windows")
                                 ->FindDict(window().window_id())
                                 ->Find("actionRow");
    return row ? row->Clone() : base::Value();
  }

  // The row's entry for extension `id`, or none.
  base::Value Action(const std::string& id) {
    base::Value row = ActionRow();
    if (!row.is_dict()) {
      return base::Value();
    }
    for (base::Value& action : *row.GetDict().FindList("actions")) {
      if (*action.GetDict().FindString("id") == id) {
        return std::move(action);
      }
    }
    return base::Value();
  }

  mojom::CallResultPtr Call(
      base::OnceCallback<void(base::OnceCallback<void(mojom::CallResultPtr)>)>
          call) {
    CallFuture done;
    std::move(call).Run(done.GetCallback());
    return done.Take();
  }

  // Runs `script` in the hello-action fixture's service worker; its chrome.test.sendScriptResult() value.
  base::Value RunInHello(const std::string& script) {
    return extensions::BackgroundScriptExecutor::ExecuteScript(
        profile(), kHelloId, script,
        extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  }

  mojom::CallResultPtr RunAction(const std::string& id) {
    return Call(base::BindOnce(
        &CluExtensionsHandler::RunAction, base::Unretained(handler_.get()),
        mojom::ExtensionsRunActionInput::New(
            id, mojom::Rect::New(40, 52, 24, 24))));
  }

  std::unique_ptr<CluExtensionsHandler> handler_;
};

// 12.14: the fixture's action shows in the row and the extensions menu, pins, and its popup opens from the clicked
// button with "Hello from Clu fixture"; the badge reads 7.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsTheRowListsPinsAndRunsTheFixtureAction) {
  EXPECT_TRUE(ActionRow().is_none());
  ASSERT_TRUE(Load("hello-action"));
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(kHelloId).is_dict(); }));
  EXPECT_EQ(*Action(kHelloId).GetDict().FindString("name"), "Clu Fixture");
  // Clu's own component extension never shows.
  EXPECT_TRUE(Action(kCluExtensionId).is_none());

  ASSERT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::SetPinned,
                                  base::Unretained(handler_.get()),
                                  mojom::ExtensionsSetPinnedInput::New(
                                      kHelloId, true)))
                  ->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return Action(kHelloId).GetDict().FindBool("pinned") == true;
  }));
  EXPECT_TRUE(ToolbarActionsModel::Get(profile())->IsActionPinned(kHelloId));
  // The icon loads and reaches state as a PNG data URL.
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::Value action = Action(kHelloId);
    const std::string* icon = action.GetDict().FindString("icon");
    return icon && icon->starts_with("data:image/png;base64,");
  }));

  extensions::ExtensionHostTestHelper popup_waiter(profile(), kHelloId);
  popup_waiter.RestrictToType(extensions::mojom::ViewType::kExtensionPopup);
  ASSERT_TRUE(RunAction(kHelloId)->is_value_json());
  extensions::ExtensionHost* popup = popup_waiter.WaitForHostCompletedFirstLoad();
  ASSERT_TRUE(popup);
  EXPECT_NE(content::EvalJs(popup->host_contents(), "document.body.textContent")
                .ExtractString()
                .find("Hello from Clu fixture"),
            std::string::npos);
  // The popup hangs from the button the user clicked, not the page card's corner.
  views::Widget* widget =
      views::Widget::GetWidgetForNativeView(popup->host_contents()->GetNativeView());
  ASSERT_TRUE(widget);
  views::BubbleDialogDelegate* bubble =
      widget->GetTopLevelWidget()->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble);
  EXPECT_EQ(bubble->GetAnchorView(), shell().extension_anchor_view());
  EXPECT_EQ(shell().extension_anchor_view()->bounds(),
            gfx::Rect(40, 52, 24, 24));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::Value action = Action(kHelloId);
    const std::string* badge = action.GetDict().FindString("badge");
    return badge && *badge == "7";
  }));

  ASSERT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::SetPinned,
                                  base::Unretained(handler_.get()),
                                  mojom::ExtensionsSetPinnedInput::New(
                                      kHelloId, false)))
                  ->is_value_json());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return Action(kHelloId).GetDict().FindBool("pinned") == false;
  }));
  // Extensions ▸ Pin Extensions ▸ toggles the same pin; an unknown extension changes nothing.
  EXPECT_TRUE(window().site().TogglePinFromMenuBar(kHelloId));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return Action(kHelloId).GetDict().FindBool("pinned") == true;
  }));
  EXPECT_FALSE(window().site().TogglePinFromMenuBar("nope"));
}

// The command bar offers "Run <name>" for an extension that works on this page, and picking it does what a click on its
// button does.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsTheCommandBarRunsAnAction) {
  ASSERT_TRUE(Load("hello-action"));
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(kHelloId).is_dict(); }));
  CluCommandHandler bar(window().GetWeakPtr(), profile());
  int listed = 0;
  for (const base::Value& value : bar.ActionRows()) {
    const base::DictValue& row = value.GetDict();
    const std::string* provider = row.FindString("providerId");
    if (!provider || *provider != CluCommandHandler::kExtensionProvider) {
      continue;
    }
    ++listed;
    EXPECT_EQ(*row.FindString("token"), kHelloId);
    EXPECT_EQ(*row.FindString("title"), "Run Clu Fixture");
    EXPECT_EQ(*row.FindString("subtitle"), "Extension");
  }
  EXPECT_EQ(listed, 1);

  const auto run = [&](const std::string& id) {
    if (!window().command_session()) {
      EXPECT_TRUE(window().RunCommand("commandbar.newTab"));
    }
    EXPECT_TRUE(window().command_session());
    return Call(base::BindOnce(
        &CluCommandHandler::Execute, base::Unretained(&bar),
        mojom::CommandExecuteInput::New(
            window().command_session()->session_id,
            mojom::CommandResult::NewProvided(
                mojom::CommandResultProvided::New(
                    "provided", CluCommandHandler::kExtensionProvider, id)),
            mojom::CommandExecuteInputDisposition::kDefault, "")));
  };
  extensions::ExtensionHostTestHelper popup_waiter(profile(), kHelloId);
  popup_waiter.RestrictToType(extensions::mojom::ViewType::kExtensionPopup);
  run(kHelloId);
  EXPECT_FALSE(window().command_session());
  EXPECT_TRUE(popup_waiter.WaitForHostCompletedFirstLoad());

  // An id the profile does not have, and Clu's own extension, run nothing: the bar stays.
  run("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  EXPECT_TRUE(window().command_session());
  run(kCluExtensionId);
  EXPECT_TRUE(window().command_session());
}

// The pinned button's right-click menu is Chromium's: Options, Unpin, Remove and Manage. A native menu cannot be clicked
// from a test, so its model runs instead. An action that does nothing on the page counts as off, so a click there opens
// this menu rather than the popup.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsActionMenuUnpinsAndDisabledActionsAreOff) {
  ASSERT_TRUE(Load("hello-action"));
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(kHelloId).is_dict(); }));
  // Its loader may have pinned it already; pinning it again says no.
  SetExtensionPinned(profile(), kHelloId, true);
  ASSERT_TRUE(ToolbarActionsModel::Get(profile())->IsActionPinned(kHelloId));
  EXPECT_FALSE(SetExtensionPinned(profile(), kHelloId, true));

  EXPECT_FALSE(ExtensionActionMenu(browser(), kCluExtensionId));
  EXPECT_FALSE(ExtensionActionMenu(browser(), std::string(32, 'a')));
  ui::MenuModel* menu = ExtensionActionMenu(browser(), kHelloId);
  ASSERT_TRUE(menu);
  auto index_of = [&](int command) -> std::optional<size_t> {
    for (size_t i = 0; i < menu->GetItemCount(); ++i) {
      if (menu->GetCommandIdAt(i) == command) {
        return i;
      }
    }
    return std::nullopt;
  };
  using Menu = extensions::ExtensionContextMenuModel;
  EXPECT_TRUE(index_of(Menu::OPTIONS));
  EXPECT_TRUE(index_of(Menu::UNINSTALL));
  EXPECT_TRUE(index_of(Menu::MANAGE_EXTENSIONS));
  const std::optional<size_t> unpin = index_of(Menu::TOGGLE_VISIBILITY);
  ASSERT_TRUE(unpin);
  menu->ActivatedAt(*unpin);
  EXPECT_FALSE(ToolbarActionsModel::Get(profile())->IsActionPinned(kHelloId));

  EXPECT_TRUE(IsExtensionActionEnabled(browser(), kHelloId));
  RunInHello("chrome.action.disable().then(() => chrome.test.sendScriptResult(1))");
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !IsExtensionActionEnabled(browser(), kHelloId); }));
}

// A side panel extension opens on the right. chrome.sidePanel with openPanelOnActionClick: a click on the action opens
// the panel at the page card's trailing edge, and the page keeps the rest.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsSidePanelOpensNextToThePageCard) {
  ASSERT_TRUE(Load("side-panel"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return extensions::SidePanelService::Get(profile())
        ->OpenSidePanelOnIconClick(kSidePanelId);
  }));
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(kSidePanelId).is_dict(); }));
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  const gfx::Rect card_before = browser_view->multi_contents_view()->bounds();

  ASSERT_TRUE(RunAction(kSidePanelId)->is_value_json());
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kExtension, kSidePanelId));
  }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return browser_view->side_panel()->GetVisible() &&
           !browser_view->side_panel()->bounds().IsEmpty();
  }));
  const gfx::Rect panel = browser_view->side_panel()->bounds();
  const gfx::Rect card = browser_view->multi_contents_view()->bounds();
  // On the right of the page, inside the card's old span, the same height; the page got narrower.
  EXPECT_GE(panel.x(), card.right());
  EXPECT_LE(panel.right(), card_before.right());
  EXPECT_EQ(panel.y(), card.y());
  EXPECT_EQ(panel.height(), card.height());
  EXPECT_LT(card.width(), card_before.width());
  EXPECT_EQ(card.x(), card_before.x());

  // A second click closes it (Chromium's toggle), and the page takes the card back.
  ASSERT_TRUE(RunAction(kSidePanelId)->is_value_json());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !side_panel_ui->IsSidePanelShowing() &&
           browser_view->multi_contents_view()->bounds() == card_before;
  }));
}

// 12.14: chrome.tabs.create from an extension makes a Clu tab: a Today row at the top of the space.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsTabsCreateMakesATodayRow) {
  ASSERT_TRUE(Load("hello-action"));
  const GURL url = embedded_test_server()->GetURL("/tabs/b.html");
  const base::Value id = extensions::BackgroundScriptExecutor::ExecuteScript(
      profile(), kHelloId,
      base::StrCat({"chrome.tabs.create({url: '", url.spec(),
                    "'}).then(t => chrome.test.sendScriptResult(t.id))"}),
      extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_TRUE(id.is_int());
  ASSERT_TRUE(base::test::RunUntil([&] {
    CluModelService* model = window().model();
    const std::vector<std::string>& today =
        model->tree().Today(window().space_id());
    if (today.empty()) {
      return false;
    }
    const TabNode* node = model->tree().Get(today.front());
    return node && GURL(node->url) == url;
  }));
}

// Fix pass (leftovers 4): the window's hidden placeholder page is no tab to extensions.
// chrome.tabs.query, chrome.windows.getAll({populate: true}) and chrome.tabs.onActivated name the rows' pages only, so
// a tab-counting extension counts what the sidebar shows.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsDoNotSeeTheHiddenPlaceholderTab) {
  ASSERT_TRUE(Load("hello-action"));
  ASSERT_TRUE(window()
                  .CreateRow(embedded_test_server()->GetURL("/tabs/b.html"),
                             std::nullopt, /*activate=*/true)
                  .has_value());
  TabStripModel* strip = browser()->tab_strip_model();
  // A window showing a row keeps one placeholder beside it (RemovePlaceholderIfUnused).
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (int i = 0; i < strip->count(); ++i) {
      if (CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
        return true;
      }
    }
    return false;
  }));
  base::ListValue rows;
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* contents = strip->GetWebContentsAt(i);
    if (!CluPlaceholder::Is(contents)) {
      rows.Append(extensions::ExtensionTabUtil::GetTabId(contents));
    }
  }
  ASSERT_FALSE(rows.empty());
  EXPECT_EQ(RunInHello("chrome.tabs.query({}).then(tabs => "
                       "chrome.test.sendScriptResult(tabs.map(t => t.id)))"),
            base::Value(rows.Clone()));
  EXPECT_EQ(RunInHello("chrome.windows.getAll({populate: true}).then(ws => "
                       "chrome.test.sendScriptResult("
                       "ws.flatMap(w => w.tabs.map(t => t.id))))"),
            base::Value(rows.Clone()));

  ASSERT_EQ(RunInHello("self.cluActivated = [];"
                       "chrome.tabs.onActivated.addListener("
                       "  info => self.cluActivated.push(info.tabId));"
                       "chrome.test.sendScriptResult(true)"),
            base::Value(true));
  // Closing every page the extension sees empties the window: the placeholder becomes its active tab, and the
  // extension sees no tab at all.
  ASSERT_EQ(RunInHello("chrome.tabs.query({})"
                       "  .then(tabs => chrome.tabs.remove(tabs.map(t => t.id)))"
                       "  .then(() => chrome.test.sendScriptResult(true))"),
            base::Value(true));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return CluPlaceholder::Is(strip->GetActiveWebContents());
  }));
  const int placeholder_id =
      extensions::ExtensionTabUtil::GetTabId(strip->GetActiveWebContents());
  EXPECT_EQ(RunInHello("chrome.tabs.query({active: true}).then(tabs => "
                       "chrome.test.sendScriptResult(tabs.length))"),
            base::Value(0));

  // A new tab activates; the events name it, and never the placeholder before it.
  const base::Value created = RunInHello(base::StrCat(
      {"chrome.tabs.create({url: '",
       embedded_test_server()->GetURL("/tabs/a.html").spec(),
       "'}).then(t => chrome.test.sendScriptResult(t.id))"}));
  ASSERT_TRUE(created.is_int());
  base::Value activated;
  ASSERT_TRUE(base::test::RunUntil([&] {
    activated = RunInHello("chrome.test.sendScriptResult(self.cluActivated)");
    return activated.is_list() &&
           activated.GetList().contains(created.GetInt());
  }));
  EXPECT_FALSE(activated.GetList().contains(placeholder_id));
}

// Options open in a window of their own (a popup Browser), never a tab of the sidebar.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsOptionsOpenInAWindowOfTheirOwn) {
  ASSERT_TRUE(Load("hello-action"));
  const size_t tabs = browser()->tab_strip_model()->count();
  ASSERT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::OpenOptions,
                                  base::Unretained(handler_.get()),
                                  mojom::ExtensionsOpenOptionsInput::New(
                                      profile_id(), kHelloId)))
                  ->is_value_json());
  BrowserWindowInterface* popup = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (BrowserWindowInterface* b : GetAllBrowserWindowInterfaces()) {
      if (b->GetType() == BrowserWindowInterface::TYPE_POPUP &&
          b->GetTabStripModel()->GetActiveWebContents() &&
          b->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL() ==
              GURL(base::StrCat({"chrome-extension://", kHelloId,
                                 "/options.html"}))) {
        popup = b;
        return true;
      }
    }
    return false;
  }));
  EXPECT_NE(popup, browser());
  EXPECT_EQ(static_cast<size_t>(browser()->tab_strip_model()->count()), tabs);
}

// 12.14: "typed chrome-extension:// is refused".
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsTypedExtensionUrlsAreRefused) {
  ASSERT_TRUE(Load("hello-action"));
  base::expected<std::string, std::string> row = window().CreateRow(
      GURL(base::StrCat({"chrome-extension://", kHelloId, "/popup.html"})),
      std::nullopt, /*activate=*/true);
  ASSERT_FALSE(row.has_value());
  EXPECT_EQ(row.error(), "blocked-url");
}

// 12.14: "enable and disable toggle": a disabled extension leaves the row and comes back.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsEnableAndDisableToggle) {
  ASSERT_TRUE(Load("hello-action"));
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(kHelloId).is_dict(); }));
  auto set_enabled = [&](bool enabled) {
    return Call(base::BindOnce(&CluExtensionsHandler::SetEnabled,
                               base::Unretained(handler_.get()),
                               mojom::ExtensionsSetEnabledInput::New(
                                   profile_id(), kHelloId, enabled)));
  };
  ASSERT_TRUE(set_enabled(false)->is_value_json());
  EXPECT_FALSE(extensions::ExtensionRegistry::Get(profile())
                   ->enabled_extensions()
                   .Contains(kHelloId));
  EXPECT_TRUE(base::test::RunUntil([&] { return ActionRow().is_none(); }));
  // The list still shows it, off.
  mojom::CallResultPtr listed = Call(base::BindOnce(
      &CluExtensionsHandler::List, base::Unretained(handler_.get()),
      mojom::ExtensionsListInput::New(profile_id())));
  base::Value list =
      base::JSONReader::Read(listed->get_value_json(), base::JSON_PARSE_RFC)
          .value();
  ASSERT_EQ(list.GetList().size(), 1u);
  EXPECT_EQ(list.GetList()[0].GetDict().FindBool("enabled"), false);
  ASSERT_TRUE(set_enabled(true)->is_value_json());
  EXPECT_TRUE(base::test::RunUntil([&] { return Action(kHelloId).is_dict(); }));
  // Clu's own extension can be neither listed nor turned off.
  mojom::CallResultPtr own = Call(base::BindOnce(
      &CluExtensionsHandler::SetEnabled, base::Unretained(handler_.get()),
      mojom::ExtensionsSetEnabledInput::New(profile_id(), kCluExtensionId,
                                            false)));
  ASSERT_TRUE(own->is_error());
  EXPECT_EQ(own->get_error()->code, mojom::ErrorCode::kNotFound);
}

// Turning an extension back on goes through Chromium's enable flow: one that asked for new permissions shows the
// re-enable prompt, and only accepting it turns it on; one Chromium disabled as not allowlisted stays off.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsReEnableNeedsChromiumsPrompt) {
  ASSERT_TRUE(Load("hello-action"));
  auto set_enabled = [&](bool enabled) {
    return Call(base::BindOnce(&CluExtensionsHandler::SetEnabled,
                               base::Unretained(handler_.get()),
                               mojom::ExtensionsSetEnabledInput::New(
                                   profile_id(), kHelloId, enabled)));
  };
  auto is_enabled = [&] {
    return extensions::ExtensionRegistry::Get(profile())
        ->enabled_extensions()
        .Contains(kHelloId);
  };
  extensions::ExtensionRegistrar* registrar =
      extensions::ExtensionRegistrar::Get(profile());
  registrar->DisableExtension(
      kHelloId, {extensions::disable_reason::DISABLE_PERMISSIONS_INCREASE});
  ASSERT_FALSE(is_enabled());
  {
    extensions::ScopedTestDialogAutoConfirm decline(
        extensions::ScopedTestDialogAutoConfirm::CANCEL);
    mojom::CallResultPtr declined = set_enabled(true);
    ASSERT_TRUE(declined->is_error());
    EXPECT_EQ(declined->get_error()->code, mojom::ErrorCode::kRejected);
    EXPECT_FALSE(is_enabled());
  }
  {
    extensions::ScopedTestDialogAutoConfirm accept(
        extensions::ScopedTestDialogAutoConfirm::ACCEPT);
    ASSERT_TRUE(set_enabled(true)->is_value_json());
    EXPECT_TRUE(is_enabled());
  }

  registrar->DisableExtension(
      kHelloId, {extensions::disable_reason::DISABLE_NOT_ALLOWLISTED});
  ASSERT_FALSE(is_enabled());
  extensions::ScopedTestDialogAutoConfirm accept(
      extensions::ScopedTestDialogAutoConfirm::ACCEPT);
  ASSERT_TRUE(set_enabled(true)->is_error());
  EXPECT_FALSE(is_enabled());
}

// A popup hangs from the button just clicked for that extension only: another extension's popup (its shortcut,
// chrome.action.openPopup()) and any popup after the layout changed use the window's own anchor.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsAnOldClickAnchorsNoOtherPopup) {
  ASSERT_TRUE(Load("hello-action"));
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(kHelloId).is_dict(); }));
  ASSERT_TRUE(RunAction(kHelloId)->is_value_json());
  EXPECT_EQ(GetExtensionPopupAnchorView(browser(), kHelloId),
            shell().extension_anchor_view());
  EXPECT_EQ(GetExtensionPopupAnchorView(browser(), kSidePanelId),
            shell().anchor_view());
  shell().ToggleSidebar();
  EXPECT_EQ(GetExtensionPopupAnchorView(browser(), kHelloId),
            shell().anchor_view());
}

// Pins belong to the profile: a private window can't change them, even for an extension allowed there.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsAPrivateWindowPinsNothing) {
  ASSERT_TRUE(LoadExtension(FixtureExtension("hello-action"),
                            {.allow_in_incognito = true}));
  ToolbarActionsModel* model = ToolbarActionsModel::Get(profile());
  const bool pinned = model->IsActionPinned(kHelloId);
  BrowserWindowInterface* incognito = CreateIncognitoBrowser(profile());
  CluWindowState* private_window = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(private_window);
  CluExtensionsHandler handler(private_window->GetWeakPtr());
  mojom::CallResultPtr result = Call(base::BindOnce(
      &CluExtensionsHandler::SetPinned, base::Unretained(&handler),
      mojom::ExtensionsSetPinnedInput::New(kHelloId, !pinned)));
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->reason, "private-window");
  EXPECT_EQ(model->IsActionPinned(kHelloId), pinned);
}

// 12.14: "install prompt and rio://extensions remove work": a packed CRX installs through Chromium's install prompt
// (accepted here), its action is in the row, and removal takes it out of the row and the profile.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsInstallPromptThenRemove) {
  const base::FilePath crx = PackExtension(FixtureExtension("hello-action"));
  ASSERT_FALSE(crx.empty());
  const extensions::Extension* installed =
      InstallExtensionWithUIAutoConfirm(crx, 1);
  ASSERT_TRUE(installed);
  ASSERT_TRUE(base::test::RunUntil([&] { return Action(installed->id()).is_dict(); }));

  const std::string id = installed->id();
  ASSERT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::Remove,
                                  base::Unretained(handler_.get()),
                                  mojom::ExtensionsRemoveInput::New(
                                      profile_id(), id)))
                  ->is_value_json());
  EXPECT_FALSE(
      extensions::ExtensionRegistry::Get(profile())->GetInstalledExtension(id));
  EXPECT_TRUE(base::test::RunUntil([&] { return ActionRow().is_none(); }));
}

// The import summary's Reinstall. An extension that is already on resolves at once (the row turns to
// Installed) and shows no prompt.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsReinstallOfAnInstalledExtensionIsInstalled) {
  ASSERT_TRUE(Load("hello-action"));
  ListImported(kHelloId, profile_id());
  extensions::ScopedTestDialogAutoConfirm cancel(
      extensions::ScopedTestDialogAutoConfirm::CANCEL);
  EXPECT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::InstallFromStore,
                                  base::Unretained(handler_.get()),
                                  mojom::ExtensionsInstallFromStoreInput::New(
                                      kHelloId)))
                  ->is_value_json());
}

// The store can't be reached here (every host resolves to the test server), so the prompt never opens and
// the call answers "failed" instead of hanging; nothing is installed.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsReinstallAnswersWhenTheStoreFails) {
  constexpr char kStoreOnlyId[] = "ddkjiahejlhfcafbddmgiahcphecmpfh";
  ListImported(kStoreOnlyId, profile_id());
  extensions::ScopedTestDialogAutoConfirm accept(
      extensions::ScopedTestDialogAutoConfirm::ACCEPT);
  mojom::CallResultPtr result = Call(base::BindOnce(
      &CluExtensionsHandler::InstallFromStore, base::Unretained(handler_.get()),
      mojom::ExtensionsInstallFromStoreInput::New(kStoreOnlyId)));
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->reason, "failed");
  EXPECT_FALSE(extensions::ExtensionRegistry::Get(profile())
                   ->GetInstalledExtension(kStoreOnlyId));
}

// A private window installs nothing from the store.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsReinstallRefusesAnIdNoImportListed) {
  ASSERT_TRUE(Load("hello-action"));
  ListImported("ddkjiahejlhfcafbddmgiahcphecmpfh", profile_id());
  extensions::ScopedTestDialogAutoConfirm accept(
      extensions::ScopedTestDialogAutoConfirm::ACCEPT);
  for (const char* id : {kHelloId, "nngceckbapebfimnlniiiahkandclblb"}) {
    mojom::CallResultPtr result = Call(base::BindOnce(
        &CluExtensionsHandler::InstallFromStore,
        base::Unretained(handler_.get()),
        mojom::ExtensionsInstallFromStoreInput::New(id)));
    ASSERT_TRUE(result->is_error());
    EXPECT_EQ(result->get_error()->code, mojom::ErrorCode::kNotFound);
  }
  CluImportService::Get()->SetImportedExtensionsForTesting({});
  mojom::CallResultPtr none = Call(base::BindOnce(
      &CluExtensionsHandler::InstallFromStore, base::Unretained(handler_.get()),
      mojom::ExtensionsInstallFromStoreInput::New(
          "ddkjiahejlhfcafbddmgiahcphecmpfh")));
  ASSERT_TRUE(none->is_error());
  EXPECT_EQ(none->get_error()->code, mojom::ErrorCode::kNotFound);
}

// Reinstall from a private window (the settings window can be bound to one) installs into the
// profile the import went to, never the private one: an extension on there turns to Installed instead of answering
// private-window forever.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsReinstallFromAPrivateWindowUsesTheImportedProfile) {
  ASSERT_TRUE(Load("hello-action"));
  ListImported(kHelloId, profile_id());
  BrowserWindowInterface* incognito = CreateIncognitoBrowser(profile());
  CluWindowState* private_window = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(private_window);
  CluExtensionsHandler handler(private_window->GetWeakPtr());
  extensions::ScopedTestDialogAutoConfirm cancel(
      extensions::ScopedTestDialogAutoConfirm::CANCEL);
  EXPECT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::InstallFromStore,
                                  base::Unretained(&handler),
                                  mojom::ExtensionsInstallFromStoreInput::New(
                                      kHelloId)))
                  ->is_value_json());
}

// The extension goes to the profile its source profile became, not the calling window's. The
// calling window's profile has it on, the import's profile doesn't, so the call doesn't answer Installed at once: it
// goes to the store for the import's profile (unreachable here, so "failed"), and that profile stays without it.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsReinstallTargetsTheImportedProfile) {
  ASSERT_TRUE(Load("hello-action"));
  CluSpacesService* spaces = CluSpacesService::Get();
  base::test::TestFuture<base::expected<std::string, SpacesError>> made;
  spaces->CreateProfile(std::string("Imported"), made.GetCallback());
  ASSERT_TRUE(made.Get().has_value());
  const std::string imported_id = made.Get().value();
  base::test::TestFuture<Profile*> loaded;
  spaces->LoadProfile(imported_id, loaded.GetCallback());
  ASSERT_TRUE(loaded.Get());
  ASSERT_NE(loaded.Get(), profile());
  ListImported(kHelloId, imported_id);
  extensions::ScopedTestDialogAutoConfirm accept(
      extensions::ScopedTestDialogAutoConfirm::ACCEPT);
  mojom::CallResultPtr result = Call(base::BindOnce(
      &CluExtensionsHandler::InstallFromStore, base::Unretained(handler_.get()),
      mojom::ExtensionsInstallFromStoreInput::New(kHelloId)));
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->reason, "failed");
  EXPECT_FALSE(extensions::ExtensionRegistry::Get(loaded.Get())
                   ->GetInstalledExtension(kHelloId));
}

// The Developer Mode row in Site controls turns Developer Mode on for the page's site. The tab publishes
// devMode, the page card moves under the strip's band, and the choice is stored per site in local state. Local sites
// start on with no stored row; turning one off stores false. The strip's console button opens DevTools on the page.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsDeveloperModeTurnsOnPerSiteAndShowsTheStrip) {
  CluSiteControlsHandler site_controls(window().GetWeakPtr());
  auto active = [&] {
    return browser()->tab_strip_model()->GetActiveWebContents();
  };
  // The window's front row as published, and its devMode.
  auto front = [&] {
    const base::DictValue state = window().CurrentState();
    const std::string* id = state.FindDict("windows")
                                ->FindDict(window().window_id())
                                ->FindString("activeTabId");
    return id ? *id : std::string();
  };
  auto dev_mode = [&] {
    const base::DictValue state = window().CurrentState();
    const base::DictValue* tab = state.FindDict("tabs")->FindDict(front());
    return tab && tab->FindBool("devMode") == true;
  };
  auto set = [&](bool on) {
    return Call(base::BindOnce(
        &CluSiteControlsHandler::SetDevMode, base::Unretained(&site_controls),
        mojom::SiteControlsSetDevModeInput::New(front(), on)));
  };
  const int band_top = kCardInset + kToolbarHeight;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/tabs/a.html")));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue state = window().CurrentState();
    return !front().empty() &&
           state.FindDict("tabs")->FindDict(front()) != nullptr;
  }));
  EXPECT_FALSE(dev_mode());
  EXPECT_FALSE(shell().chrome_state().dev_strip);
  EXPECT_EQ(shell().layout().page_rect.y(), kCardInset);

  ASSERT_TRUE(set(true)->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return dev_mode() && shell().chrome_state().dev_strip;
  }));
  EXPECT_EQ(shell().layout().page_rect.y(), band_top);
  EXPECT_EQ(g_browser_process->local_state()
                ->GetDict(kCluDevModeSitesPref)
                .FindBool("a.test"),
            true);

  // The strip's console button: DevTools opens on the page.
  ASSERT_TRUE(Call(base::BindOnce(&CluSiteControlsHandler::DevTool,
                                  base::Unretained(&site_controls),
                                  mojom::SiteControlsDevToolInput::New(
                                      mojom::SiteControlsDevToolInputTool::
                                          kConsole)))
                  ->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return DevToolsWindow::GetInstanceForInspectedWebContents(active()) !=
           nullptr;
  }));
  DevToolsWindowTesting::CloseDevToolsWindowSync(
      DevToolsWindow::GetInstanceForInspectedWebContents(active()));

  // The globe: DevTools opens on its Network panel, and a second press switches to it again without closing it.
  auto network = [&] {
    return Call(base::BindOnce(
        &CluSiteControlsHandler::DevTool, base::Unretained(&site_controls),
        mojom::SiteControlsDevToolInput::New(
            mojom::SiteControlsDevToolInputTool::kNetwork)));
  };
  ASSERT_TRUE(network()->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return DevToolsWindow::GetInstanceForInspectedWebContents(active()) !=
           nullptr;
  }));
  DevToolsWindow* devtools =
      DevToolsWindow::GetInstanceForInspectedWebContents(active());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return devtools->GetDevToolsWebContents() != nullptr; }));
  ASSERT_TRUE(content::WaitForLoadStop(devtools->GetDevToolsWebContents()));
  EXPECT_NE(devtools->GetDevToolsWebContents()->GetVisibleURL().query().find(
                "panel=network"),
            std::string::npos);
  ASSERT_TRUE(network()->is_value_json());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(DevToolsWindow::GetInstanceForInspectedWebContents(active()),
            devtools);
  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);

  // A local site starts on with no stored row; off stores false and the band goes.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("localhost", "/tabs/b.html")));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return dev_mode() && shell().chrome_state().dev_strip;
  }));
  EXPECT_FALSE(g_browser_process->local_state()
                   ->GetDict(kCluDevModeSitesPref)
                   .contains("localhost"));
  ASSERT_TRUE(set(false)->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !dev_mode() && !shell().chrome_state().dev_strip;
  }));
  EXPECT_EQ(shell().layout().page_rect.y(), kCardInset);
  EXPECT_EQ(g_browser_process->local_state()
                ->GetDict(kCluDevModeSitesPref)
                .FindBool("localhost"),
            false);

  // Turning a.test off again drops its row: off is its default.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/tabs/a.html")));
  ASSERT_TRUE(base::test::RunUntil([&] { return dev_mode(); }));
  ASSERT_TRUE(set(false)->is_value_json());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !shell().chrome_state().dev_strip;
  }));
  EXPECT_FALSE(g_browser_process->local_state()
                   ->GetDict(kCluDevModeSitesPref)
                   .contains("a.test"));
}

// The row works in a private window too, for its private windows only,
// and stores nothing about the visit.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsDeveloperModeInAPrivateWindowStoresNothing) {
  const base::DictValue stored =
      g_browser_process->local_state()->GetDict(kCluDevModeSitesPref).Clone();
  BrowserWindowInterface* incognito = CreateIncognitoBrowser(profile());
  CluWindowState* private_window = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(private_window);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito, embedded_test_server()->GetURL("a.test", "/tabs/a.html")));
  auto front = [&] {
    const base::DictValue state = private_window->CurrentState();
    const std::string* id = state.FindDict("windows")
                                ->FindDict(private_window->window_id())
                                ->FindString("activeTabId");
    return id ? *id : std::string();
  };
  ASSERT_TRUE(base::test::RunUntil([&] { return !front().empty(); }));
  CluSiteControlsHandler site_controls(private_window->GetWeakPtr());
  ASSERT_TRUE(Call(base::BindOnce(
                       &CluSiteControlsHandler::SetDevMode,
                       base::Unretained(&site_controls),
                       mojom::SiteControlsSetDevModeInput::New(front(), true)))
                  ->is_value_json());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return private_window->shell().chrome_state().dev_strip;
  }));
  EXPECT_TRUE(private_window->site().DevModeHere("a.test"));
  EXPECT_FALSE(CluWindowSite::IsDevMode("a.test"));
  EXPECT_EQ(g_browser_process->local_state()->GetDict(kCluDevModeSitesPref),
            stored);
  // Ctrl+D turns it off again.
  ASSERT_TRUE(private_window->RunCommand("devMode.toggle"));
  EXPECT_FALSE(private_window->site().DevModeHere("a.test"));
}

// Real Chrome Web Store installs of uBlock Origin Lite and Bitwarden (current MV3) work end to end:
// the store page's own button, Chromium's install prompt (accepted), the CRX from Google's update servers, the action
// in Clu's row, the popup from it. Needs the network and never signs in: run by hand with --run-manual.
class CluExtensionsWebStoreBrowserTest : public CluExtensionsBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    CluExtensionsBrowserTest::SetUpOnMainThread();
    host_resolver()->AllowDirectLookup("*");
  }

  void InstallFromStore(const char* id) {
    extensions::ScopedTestDialogAutoConfirm accept(
        extensions::ScopedTestDialogAutoConfirm::ACCEPT);
    extensions::TestExtensionRegistryObserver installed(
        extensions::ExtensionRegistry::Get(profile()), id);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL(base::StrCat(
                       {"https://chromewebstore.google.com/detail/", id}))));
    content::WebContents* store =
        browser()->tab_strip_model()->GetActiveWebContents();
    constexpr char kAdd[] = R"(
      new Promise(resolve => {
        const find = () => [...document.querySelectorAll('button')]
            .find(b => /^\s*Add to /i.test(b.textContent));
        const tick = () => { const b = find(); if (b) { b.click(); resolve(true); }
                             else setTimeout(tick, 250); };
        tick();
      }))";
    ASSERT_EQ(true, content::EvalJs(store, kAdd));
    scoped_refptr<const extensions::Extension> extension =
        installed.WaitForExtensionInstalled();
    ASSERT_TRUE(extension);
    EXPECT_EQ(extension->manifest_version(), 3);
    ASSERT_TRUE(base::test::RunUntil([&] { return Action(id).is_dict(); }));
    extensions::ExtensionHostTestHelper popup_waiter(profile(), id);
    popup_waiter.RestrictToType(extensions::mojom::ViewType::kExtensionPopup);
    ASSERT_TRUE(RunAction(id)->is_value_json());
    EXPECT_TRUE(popup_waiter.WaitForHostCompletedFirstLoad());
  }
};

IN_PROC_BROWSER_TEST_F(CluExtensionsWebStoreBrowserTest,
                       MANUAL_CluExtensionsWebStoreInstallsUBlockOriginLiteAndBitwarden) {
  InstallFromStore("ddkjiahejlhfcafbddmgiahcphecmpfh");  // uBlock Origin Lite
  InstallFromStore("nngceckbapebfimnlniiiahkandclblb");  // Bitwarden
}

// With the network: Reinstall shows Chromium's Web Store install prompt (accepted here) and resolves once
// uBlock Origin Lite is installed; a second click resolves at once.
IN_PROC_BROWSER_TEST_F(CluExtensionsWebStoreBrowserTest,
                       MANUAL_CluExtensionsReinstallInstallsFromTheStorePrompt) {
  constexpr char kUBlockLite[] = "ddkjiahejlhfcafbddmgiahcphecmpfh";
  ListImported(kUBlockLite, profile_id());
  extensions::ScopedTestDialogAutoConfirm accept(
      extensions::ScopedTestDialogAutoConfirm::ACCEPT);
  for (int click = 0; click < 2; ++click) {
    EXPECT_TRUE(Call(base::BindOnce(&CluExtensionsHandler::InstallFromStore,
                                    base::Unretained(handler_.get()),
                                    mojom::ExtensionsInstallFromStoreInput::New(
                                        kUBlockLite)))
                    ->is_value_json());
    EXPECT_TRUE(extensions::ExtensionRegistry::Get(profile())
                    ->enabled_extensions()
                    .Contains(kUBlockLite));
  }
}


// A browser-automation extension's calls, in its order, keep the id the create call returned. Without care the
// next call failed with "No tab with id: N". `create_url` is the create calls' URL; empty is none (the new-tab page).
void ExpectAutomationSequence(Profile* profile,
                              const extensions::ExtensionId& id,
                              const std::string& create_url,
                              const GURL& next_url) {
  const std::string create_arg =
      create_url.empty() ? std::string("undefined")
                         : base::StrCat({"'", create_url, "'"});
  const base::Value result = extensions::BackgroundScriptExecutor::ExecuteScript(
      profile, id,
      base::StrCat({"runSequence(", create_arg, ", '", next_url.spec(),
                    "').then(r => chrome.test.sendScriptResult(r))"}),
      extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_TRUE(result.is_dict()) << create_url;
  const base::DictValue& out = result.GetDict();
  const std::string* error = out.FindString("error");
  ASSERT_FALSE(error) << create_url << ": " << *error;
  const base::ListValue* steps = out.FindList("steps");
  ASSERT_TRUE(steps);
  for (const std::string name :
       {"windows.create", "tabs.create", "tabs.get", "tabs.get(window tab)",
        "tabs.query", "tabs.group", "tabGroups.update", "tabs.get(grouped)",
        "tabs.update", "tabs.onUpdated(complete)", "debugger.attach",
        "debugger.sendCommand", "debugger.detach", "scripting.executeScript",
        "tabs.get(last)", "tabs.update(window tab)",
        "tabs.query(window tab)", "debugger.attach(window tab)",
        "debugger.sendCommand(Page.navigate)", "debugger.detach(window tab)",
        "tabs.query(Page.navigate)"}) {
    bool ok = false;
    for (const base::Value& step : *steps) {
      const base::DictValue& dict = step.GetDict();
      if (*dict.FindString("name") == name) {
        ok = dict.FindBool("ok").value_or(false);
      }
    }
    EXPECT_TRUE(ok) << create_url << ": " << name;
  }
  const int tab_id = out.FindInt("tabId").value_or(-1);
  ASSERT_GT(tab_id, 0);
  EXPECT_EQ(out.FindInt("getId"), tab_id);
  EXPECT_EQ(out.FindInt("updateId"), tab_id);
  EXPECT_EQ(out.FindInt("lastId"), tab_id);
  EXPECT_EQ(out.FindInt("lastWindowId"), out.FindInt("windowId"));
  EXPECT_EQ(out.FindInt("windowTabGetId"), out.FindInt("windowTabId"));
  // tabs.query names the created tab, and the window's own tab when a URL opened it.
  const base::ListValue* query_ids = out.FindList("queryIds");
  ASSERT_TRUE(query_ids);
  EXPECT_TRUE(std::ranges::contains(*query_ids, base::Value(tab_id)));
  if (!create_url.empty()) {
    EXPECT_TRUE(std::ranges::contains(
        *query_ids, base::Value(out.FindInt("windowTabId").value_or(-1))));
  }
  const int group_id = out.FindInt("groupId").value_or(-1);
  EXPECT_GE(group_id, 0);
  EXPECT_EQ(out.FindInt("groupedGroupId"), group_id);
  EXPECT_EQ(*out.FindString("groupTitle"), "Automation");
  EXPECT_EQ(*out.FindString("groupColor"), "blue");
  EXPECT_EQ(out.FindInt("debuggerValue"), 42);
  EXPECT_EQ(*out.FindString("scriptUrl"), next_url.spec());
  // The first tab of the window the extension made is the extension's from the start, also when it opened on the
  // new-tab page: it keeps its id, and tabs.query lists it after tabs.update and after a debugger Page.navigate.
  EXPECT_EQ(out.FindBool("windowTabQueried"), true);
  EXPECT_EQ(out.FindBool("cdpQueried"), true);
  // The page is still the one the extension made: its WebContents carries the same tab id.
  content::WebContents* contents = nullptr;
  ASSERT_TRUE(extensions::ExtensionTabUtil::GetTabById(
      tab_id, profile, /*include_incognito=*/false, &contents));
  EXPECT_FALSE(CluPlaceholder::Is(contents));
}

// What the extension's script `call` resolves with.
base::DictValue RunAutomation(Profile* profile,
                              const extensions::ExtensionId& id,
                              const std::string& call) {
  base::Value result = extensions::BackgroundScriptExecutor::ExecuteScript(
      profile, id, base::StrCat({call, ".then(r => chrome.test.sendScriptResult(r))"}),
      extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  return result.is_dict() ? std::move(result).TakeDict() : base::DictValue();
}

// The first tab of a window an extension makes (chrome.windows.create, no URL) is the extension's tab from the
// start, in a normal, a full-screen and a private window: sent by tabs.update to the extension's own page or to a site,
// it keeps its id, tabs.query lists it, and the window shows it, never as a hidden placeholder. In a normal window it
// is the space's active row. windows.create marks it before Show(), whose full-screen transition can spin a nested
// loop that runs the window's posted tasks.
void ExpectExtensionWindowTab(Profile* profile,
                            CluModelService& model,
                            const extensions::Extension& extension,
                            const std::string& site) {
  const std::string dashboard = extension.GetResourceURL("dashboard.html").spec();
  struct Case {
    std::string options;
    std::string url;
    bool is_private;
  };
  for (const Case& c : {Case{"{focused: false}", dashboard, false},
                        Case{"{state: 'fullscreen'}", site, false},
                        Case{"{focused: false, incognito: true}", site, true}}) {
    const base::DictValue out = RunAutomation(
        profile, extension.id(),
        base::StrCat({"claimWindowTab(", c.options, ", '", c.url, "')"}));
    const std::string* error = out.FindString("error");
    ASSERT_FALSE(error) << c.url << ": " << *error;
    const int tab_id = out.FindInt("windowTabId").value_or(-1);
    ASSERT_GT(tab_id, 0) << c.url;
    EXPECT_EQ(out.FindInt("updateId"), tab_id) << c.url;
    EXPECT_EQ(out.FindInt("getId"), tab_id) << c.url;
    EXPECT_EQ(out.FindBool("queried"), true) << c.url;
    content::WebContents* contents = nullptr;
    ASSERT_TRUE(extensions::ExtensionTabUtil::GetTabById(
        tab_id, profile, /*include_incognito=*/true, &contents));
    EXPECT_FALSE(CluPlaceholder::Is(contents)) << c.url;
    EXPECT_EQ(contents->GetBrowserContext()->IsOffTheRecord(), c.is_private);
    // The window shows the page: it is the active tab, not the empty state over a placeholder.
    tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(contents);
    CluWindowState* state =
        CluWindowState::GetOrCreate(tab->GetBrowserWindowInterface());
    ASSERT_TRUE(state);
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return state->ActiveTab() == tab; }))
        << c.url;
    EXPECT_TRUE(CluExtensionTab::Is(contents)) << c.url;
    if (!c.is_private) {
      // A row names the page, so its media reach the sidebar like any row's, and the space and the recent list
      // record it as the page that shows.
      const std::string row_id = CluTabId::Get(contents);
      EXPECT_TRUE(model.tree().Get(row_id)) << c.url;
      EXPECT_EQ(state->ActiveRowId(), row_id) << c.url;
      ASSERT_FALSE(state->mru_for_testing().list().empty()) << c.url;
      EXPECT_EQ(state->mru_for_testing().list().front(), row_id) << c.url;
    }
  }
}

// At launch an extension's tabs.create() can run before the profile's rows are read. That new-tab page is the
// extension's tab, never a placeholder the window deletes once its restored row shows.
void ExpectTabBeforeRowsLoadKept(Profile* profile,
                                 CluWindowState& window,
                                 const extensions::ExtensionId& id) {
  window.SetModelReadyForTesting(false);
  const base::Value created = extensions::BackgroundScriptExecutor::ExecuteScript(
      profile, id,
      base::StrCat({"createBlank(",
                    base::NumberToString(extensions::ExtensionTabUtil::GetWindowId(
                        window.browser())),
                    ").then(r => chrome.test.sendScriptResult(r))"}),
      extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_TRUE(created.is_int());
  const int tab_id = created.GetInt();
  window.SetModelReadyForTesting(true);
  content::RunAllTasksUntilIdle();
  const base::DictValue out = RunAutomation(
      profile, id,
      base::StrCat({"findTab(", base::NumberToString(tab_id), ")"}));
  const std::string* error = out.FindString("error");
  ASSERT_FALSE(error) << *error;
  EXPECT_EQ(out.FindInt("getId"), tab_id);
  EXPECT_EQ(out.FindBool("queried"), true);
  content::WebContents* contents = nullptr;
  ASSERT_TRUE(extensions::ExtensionTabUtil::GetTabById(
      tab_id, profile, /*include_incognito=*/false, &contents));
  EXPECT_FALSE(CluPlaceholder::Is(contents));
  EXPECT_TRUE(window.model()->tree().Get(CluTabId::Get(contents)));
}

// An extension's service worker that sends every new-tab page on (tabs.onCreated, then tabs.update) leaves the
// start page of a window the user opens (Cmd+N) as it is: the window's hidden placeholder, no Today row, the empty
// state. Only tabs the extension made itself are its tabs.
void ExpectUserWindowStartPageKept(BrowserWindowInterface* browser,
                                   CluModelService& model,
                                   const extensions::ExtensionId& id,
                                   const std::string& site) {
  const base::DictValue armed = RunAutomation(
      browser->GetProfile(), id, base::StrCat({"armNewTabRedirect('", site, "')"}));
  ASSERT_EQ(armed.FindBool("armed"), true);
  const size_t rows = model.tree().All().size();
  ui_test_utils::BrowserCreatedObserver created;
  chrome::NewWindow(browser);
  BrowserWindowInterface* opened = created.Wait();
  ASSERT_TRUE(opened);
  content::WebContents* page = opened->GetTabStripModel()->GetWebContentsAt(0);
  ASSERT_TRUE(page);
  // Whatever tabs.update answered (it may find no tab once the page is the placeholder), the page stays one.
  RunAutomation(browser->GetProfile(), id, "newTabRedirected()");
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(CluPlaceholder::Is(page));
  EXPECT_FALSE(CluExtensionTab::Is(page));
  EXPECT_EQ(opened->GetTabStripModel()->count(), 1);
  EXPECT_EQ(model.tree().All().size(), rows);
  CluWindowState* state = CluWindowState::GetOrCreate(opened);
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->ActiveTab());
}

// A tab manager that lists every window with its tabs (windows.getAll({populate: true}) on tabs.onUpdated) while
// the user opens a window (Cmd+N) leaves that window's start page the hidden placeholder, also when the listing runs
// in the task that built the window, before the window takes its opening pages. Listing a window marks no page; only
// tabs.create and windows.create do, where they make their tabs.
void ExpectListingKeepsUserStartPage(BrowserWindowInterface* browser,
                                     CluModelService& model,
                                     const extensions::Extension& extension) {
  const size_t rows = model.tree().All().size();
  ui_test_utils::BrowserCreatedObserver created;
  chrome::NewWindow(browser);
  BrowserWindowInterface* opened = created.Wait();
  ASSERT_TRUE(opened);
  content::WebContents* page = opened->GetTabStripModel()->GetWebContentsAt(0);
  ASSERT_TRUE(page);
  // windows.getAll({populate: true}) builds each window's answer this way, here before any posted task has run.
  const base::DictValue listed_now =
      extensions::ExtensionTabUtil::CreateWindowValueForExtension(
          *opened, &extension, extensions::WindowController::kPopulateTabs,
          extensions::mojom::ContextType::kPrivilegedExtension);
  EXPECT_TRUE(listed_now.FindList("tabs"));
  EXPECT_FALSE(CluExtensionTab::Is(page));
  // The extension's own call, once the window is built.
  const base::DictValue listed =
      RunAutomation(browser->GetProfile(), extension.id(), "listAllWindows()");
  const std::string* error = listed.FindString("error");
  ASSERT_FALSE(error) << *error;
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(CluPlaceholder::Is(page));
  EXPECT_FALSE(CluExtensionTab::Is(page));
  EXPECT_EQ(opened->GetTabStripModel()->count(), 1);
  EXPECT_EQ(model.tree().All().size(), rows);
  CluWindowState* state = CluWindowState::GetOrCreate(opened);
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->ActiveTab());
  // Nor does a later listing name the placeholder.
  const base::DictValue again =
      RunAutomation(browser->GetProfile(), extension.id(), "listAllWindows()");
  const base::ListValue* ids = again.FindList("tabIds");
  ASSERT_TRUE(ids);
  EXPECT_FALSE(std::ranges::contains(
      *ids, base::Value(extensions::ExtensionTabUtil::GetTabId(page))));
}

// A new-tab override that sends its own page on (New Tab Redirect) leaves a new window's opening page hidden:
// Rio has no new-tab page, so the window adds no Today row for it.
void ExpectNewTabRedirectHidden(BrowserWindowInterface* browser,
                                CluModelService& model,
                                const extensions::Extension& extension) {
  const size_t rows = model.tree().All().size();
  ui_test_utils::BrowserCreatedObserver created;
  chrome::NewWindow(browser);
  BrowserWindowInterface* opened = created.Wait();
  ASSERT_TRUE(opened);
  content::WebContents* page =
      opened->GetTabStripModel()->GetWebContentsAt(0);
  ASSERT_TRUE(page);
  const GURL landing = extension.GetResourceURL("landing.html");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return page->GetLastCommittedURL() == landing; }));
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(CluPlaceholder::Is(page));
  EXPECT_EQ(model.tree().All().size(), rows);
  CluWindowState* state = CluWindowState::GetOrCreate(opened);
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->ActiveTab());
}

// Rows that show a new-tab or blank page, which only a mistaken placeholder adoption adds.
size_t BlankRows(CluModelService& model) {
  size_t blank = 0;
  for (const TabNode* node : model.tree().All()) {
    if (node->is_tab() && (node->url.empty() || node->url == "about:blank" ||
                           node->url.starts_with("chrome://newtab"))) {
      ++blank;
    }
  }
  return blank;
}

// A window the user closed and an extension restores (chrome.sessions.restore) keeps its opening page as the
// hidden placeholder: the answer lists the restored pages in the task that made the window, and none of them is the
// extension's tab, so the sidebar gains no "New Tab" row.
void ExpectSessionsRestoreAddsNoRow(BrowserWindowInterface* browser,
                                    CluModelService& model,
                                    const extensions::ExtensionId& id,
                                    const GURL& a,
                                    const GURL& b) {
  ui_test_utils::BrowserCreatedObserver created;
  chrome::NewWindow(browser);
  BrowserWindowInterface* opened = created.Wait();
  ASSERT_TRUE(opened);
  chrome::AddTabAt(opened, a, -1, true);
  chrome::AddTabAt(opened, b, -1, true);
  content::RunAllTasksUntilIdle();
  const size_t blank = BlankRows(model);
  base::WeakPtr<BrowserWindowInterface> weak = opened->GetWeakPtr();
  opened->GetWindow()->Close();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak; }));
  const base::DictValue out = RunAutomation(browser->GetProfile(), id, "restoreLastWindow()");
  const std::string* error = out.FindString("error");
  ASSERT_FALSE(error) << *error;
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(BlankRows(model), blank);
  BrowserWindowInterface* restored = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* window) {
        if (extensions::ExtensionTabUtil::GetWindowId(window) ==
            out.FindInt("windowId").value_or(-1)) {
          restored = window;
        }
        return !restored;
      });
  ASSERT_TRUE(restored);
  TabStripModel* strip = restored->GetTabStripModel();
  for (int i = 0; i < strip->count(); ++i) {
    EXPECT_FALSE(CluExtensionTab::Is(strip->GetWebContentsAt(i))) << i;
  }
}

// A duplicate of an extension's new-tab row, moved to a new window, stays a row there (it carries a row id): the
// new window does not hide it as its opening page, so its tab id stays findable.
void ExpectMovedRowNotOpening(BrowserWindowInterface* browser, CluModelService& model) {
  content::WebContents* page = &chrome::NewTab(browser, NewTabTypes::kNoUserAction);
  OnExtensionCreatesTab(page);
  content::RunAllTasksUntilIdle();
  ASSERT_FALSE(CluPlaceholder::Is(page));
  const std::string row_id = CluTabId::Get(page);
  ASSERT_TRUE(model.tree().Get(row_id));
  ui_test_utils::BrowserCreatedObserver created;
  chrome::MoveTabsToNewWindow(browser, {browser->GetTabStripModel()->GetIndexOfWebContents(page)});
  ASSERT_TRUE(created.Wait());
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(CluPlaceholder::Is(page));
  EXPECT_EQ(CluTabId::Get(page), row_id);
  EXPECT_TRUE(model.tree().Get(row_id));
}

// An opening page an extension sent to a site before the rows were read is a row once they are, not a hidden
// placeholder that keeps the site running.
void ExpectNavigatedOpeningPageIsRow(BrowserWindowInterface* browser, const GURL& site) {
  ui_test_utils::BrowserCreatedObserver created;
  chrome::NewWindow(browser);
  BrowserWindowInterface* opened = created.Wait();
  ASSERT_TRUE(opened);
  CluWindowState* state = CluWindowState::GetOrCreate(opened);
  ASSERT_TRUE(state);
  content::RunAllTasksUntilIdle();
  ASSERT_TRUE(state->model());
  // The opening page an extension sent to a site (tabs.update on tabs.onCreated) before the rows were read.
  content::WebContents* page = &chrome::NewTab(opened, NewTabTypes::kNoUserAction);
  ASSERT_TRUE(content::NavigateToURL(page, site));
  state->AdoptOpeningPageForTesting(page);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(CluPlaceholder::Is(page));
  EXPECT_TRUE(state->model()->tree().Get(CluTabId::Get(page)));
}

IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsAutomationKeepsTabIds) {
  const extensions::Extension* extension = LoadExtension(
      FixtureExtension("tab-automation"), {.allow_in_incognito = true});
  ASSERT_TRUE(extension);
  const GURL next = embedded_test_server()->GetURL("/tabs/b.html");
  ExpectAutomationSequence(profile(), extension->id(),
                           embedded_test_server()->GetURL("/tabs/a.html").spec(),
                           next);
  ExpectAutomationSequence(profile(), extension->id(), "about:blank", next);
  // No URL: Chromium's new-tab page, which Clu otherwise treats as a window's hidden placeholder.
  ExpectAutomationSequence(profile(), extension->id(), std::string(), next);
  ASSERT_TRUE(window().model());
  // The first tab of a window the extension made, sent to the extension's page, and in a private window to a site.
  ExpectExtensionWindowTab(profile(), *window().model(), *extension,
                           embedded_test_server()->GetURL("/tabs/a.html").spec());
  // A window the user opens keeps its start page, whatever the extension's tabs.onCreated does with it.
  ExpectUserWindowStartPageKept(browser(), *window().model(), extension->id(),
                                embedded_test_server()->GetURL("/tabs/a.html").spec());
  // A tab manager listing every window while the user opens one.
  ExpectListingKeepsUserStartPage(browser(), *window().model(), *extension);
  // At launch, before the profile's rows are read.
  ExpectTabBeforeRowsLoadKept(profile(), window(), extension->id());
  // chrome.sessions.restore of a window the user closed, a moved duplicate, a navigated opening page.
  ExpectSessionsRestoreAddsNoRow(browser(), *window().model(), extension->id(),
                                 embedded_test_server()->GetURL("/tabs/a.html"),
                                 embedded_test_server()->GetURL("/tabs/b.html"));
  ExpectMovedRowNotOpening(browser(), *window().model());
  ExpectNavigatedOpeningPageIsRow(browser(), embedded_test_server()->GetURL("/tabs/a.html"));
  // Last: the override page replaces the new-tab page of every window opened after it.
  const extensions::Extension* redirect = Load("newtab-redirect");
  ASSERT_TRUE(redirect);
  ExpectNewTabRedirectHidden(browser(), *window().model(), *redirect);
}

// A session restored at startup ("Continue where you left off") keeps every window's opening page hidden: the
// restored pages are no extension's tabs, so none of them is marked as one, and no blank row comes back.
IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       PRE_CluExtensionsStartupRestoreAddsNoRow) {
  SessionStartupPref::SetStartupPref(profile(),
                                     SessionStartupPref(SessionStartupPref::LAST));
  ui_test_utils::BrowserCreatedObserver created;
  chrome::NewWindow(browser());
  ASSERT_TRUE(created.Wait());
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_F(CluExtensionsBrowserTest,
                       CluExtensionsStartupRestoreAddsNoRow) {
  content::RunAllTasksUntilIdle();
  ASSERT_TRUE(window().model());
  EXPECT_EQ(BlankRows(*window().model()), 0u);
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* each) {
        TabStripModel* strip = each->GetTabStripModel();
        for (int i = 0; i < strip->count(); ++i) {
          EXPECT_FALSE(CluExtensionTab::Is(strip->GetWebContentsAt(i))) << i;
        }
        return true;
      });
}

}  // namespace
}  // namespace clu
