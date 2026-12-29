// Copyright 2026 The Rio Authors. All rights reserved.

// The agent's own app icon: after initialize, the browser reads the icon of the app
// that owns the connection's process (a known agent's installed app only when that app is the caller's), through
// NSWorkspace on the thread pool, and state.agent carries it on the approval sheet's request. A peer's icon stays with
// its connection; only a known agent's icon is cached by name. Runs in the VM, where Finder and the Dock are apps every
// Mac runs.

#import <AppKit/AppKit.h>

#include <string>
#include <utility>

#include "base/environment.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/process/process_handle.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/agent/clu_agent_controller.h"
#include "clu/browser/agent/clu_agent_icon.h"
#include "clu/browser/agent/clu_agent_peer.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"

namespace clu {
namespace {

class CluAgentIconBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // A private socket, never the real agent.sock of a Rio running on this Mac.
    ASSERT_TRUE(socket_dir_.CreateUniqueTempDirUnderPath(base::FilePath("/tmp")));
    base::Environment::Create()->SetVar("CLU_AGENT_SOCKET", socket_dir_.GetPath().Append("agent.sock").value());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    CluAgentSessions::Get().ResetForTest();
    CluAppSettings::Get()->SetGlobal(kAgentControlSettingKey, base::Value(true));
    ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  }

  void TearDownOnMainThread() override {
    CluAppSettings::Get()->SetGlobal(kAgentControlSettingKey, base::Value(false));
    CluAgentSessions::Get().ResetForTest();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }

  // Connection `connection` initializes as `client`. It runs no task, so no icon lookup has answered yet.
  void Init(int connection, const std::string& client) {
    base::test::TestFuture<std::string> init;
    CluAgentController::Get().HandleLine(
        connection,
        base::StrCat({R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"clientInfo":)",
                      R"({"name":")", client, R"("}}})"}),
        init.GetCallback());
    ASSERT_TRUE(init.IsReady());
    ASSERT_NE(init.Get().find("protocolVersion"), std::string::npos);
  }

  // Connection `connection` calls `tool` with `args`; `reply` gets the answer.
  void Call(int connection, const std::string& tool, const std::string& args, CluAgentController::Reply reply) {
    CluAgentController::Get().HandleLine(
        connection,
        base::StrCat({R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")", tool,
                      R"(","arguments":)", args, "}}"}),
        std::move(reply));
  }

  // Connection `connection` from process `peer` initializes as `client`, then calls tabs, which asks for the space.
  void Ask(int connection, base::ProcessId peer, const std::string& client) {
    if (peer != base::kNullProcessId) {
      CluAgentController::Get().ConnectionOpened(connection, AgentPeerForProcess(peer));
    }
    Init(connection, client);
    Call(connection, "tabs", "{}", base::DoNothing());
    ASSERT_TRUE(base::test::RunUntil([] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); }));
  }

  // `row`'s icon on its held row; empty for none.
  static std::string HoldIcon(const std::string& row) {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    const base::DictValue* hold = state.FindDict("holds")->FindDict(row);
    const std::string* icon = hold ? hold->FindString("icon") : nullptr;
    return icon ? *icon : std::string();
  }

  // The request's icon once every icon lookup and its reply ran; empty for none.
  std::string RequestIcon() {
    content::RunAllTasksUntilIdle();
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    const std::string* icon = state.FindStringByDottedPath("request.icon");
    return icon ? *icon : std::string();
  }

  // Don't Allow on the sheet, so the same client's next call asks again.
  void Deny() {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    const std::string* id = state.FindStringByDottedPath("request.id");
    ASSERT_TRUE(id);
    ASSERT_TRUE(CluAgentSessions::Get().Decide(*id, false));
  }

  // A running app's process; kNullProcessId when it isn't running.
  static base::ProcessId AppPid(NSString* bundle_id) {
    NSRunningApplication* app = [NSRunningApplication runningApplicationsWithBundleIdentifier:bundle_id].firstObject;
    return app ? app.processIdentifier : base::kNullProcessId;
  }

  base::ScopedTempDir socket_dir_;
};

// An unknown agent connecting from inside an app wears that app's icon: here Finder's, as its connection's peer.
IN_PROC_BROWSER_TEST_F(CluAgentIconBrowserTest, PeerAppIconShowsOnTheSheet) {
  const base::ProcessId pid = AppPid(@"com.apple.finder");
  ASSERT_NE(pid, base::kNullProcessId) << "Finder is not running";
  Ask(7, pid, "Some Agent");
  const std::string icon = RequestIcon();
  EXPECT_TRUE(base::StartsWith(icon, "data:image/png;base64,"));
  EXPECT_LE(icon.size(), kAgentIconMaxBytes * 4 / 3 + 32);
  EXPECT_EQ(icon, AgentAppPathIconUrl(AgentPeerAppPath(pid)));
  // The frame gets it through state.agent.
  const base::DictValue state = window().CurrentState();
  const std::string* published = state.FindStringByDottedPath("agent.request.icon");
  ASSERT_TRUE(published);
  EXPECT_EQ(*published, icon);

  // The peer's icon is this connection's only: the same name from a connection without a peer gets none.
  Deny();
  Ask(8, base::kNullProcessId, "Some Agent");
  EXPECT_EQ(RequestIcon(), "");
  EXPECT_FALSE(CluAgentSessions::Get().CachedAgentIcon("Some Agent"));
}

// rio from two apps' terminals: both are "Terminal", and each request wears its own app's icon.
IN_PROC_BROWSER_TEST_F(CluAgentIconBrowserTest, TwoTerminalsWearTheirOwnIcons) {
  const base::ProcessId finder = AppPid(@"com.apple.finder");
  const base::ProcessId dock = AppPid(@"com.apple.dock");
  ASSERT_NE(finder, base::kNullProcessId) << "Finder is not running";
  ASSERT_NE(dock, base::kNullProcessId) << "The Dock is not running";
  Ask(11, finder, "Terminal");
  const std::string finder_icon = RequestIcon();
  EXPECT_EQ(finder_icon, AgentAppPathIconUrl(AgentPeerAppPath(finder)));
  ASSERT_FALSE(finder_icon.empty());
  Deny();
  Ask(12, dock, "Terminal");
  const std::string dock_icon = RequestIcon();
  EXPECT_EQ(dock_icon, AgentAppPathIconUrl(AgentPeerAppPath(dock)));
  ASSERT_FALSE(dock_icon.empty());
  EXPECT_NE(dock_icon, finder_icon);
  EXPECT_FALSE(CluAgentSessions::Get().CachedAgentIcon("Terminal"));
}

// rio opens a connection per command and sends "Terminal": the next command from the same program is the same session
// on a new caller, and the held row keeps its icon while that caller's icon loads, so it never blinks off. (A command
// from another program is another session, which asks first: SameNameFromAnotherProcessAsksAgain.)
IN_PROC_BROWSER_TEST_F(CluAgentIconBrowserTest, HeldRowKeepsItsIconWhileANewTerminalLoads) {
  const base::ProcessId finder = AppPid(@"com.apple.finder");
  ASSERT_NE(finder, base::kNullProcessId) << "Finder is not running";
  ASSERT_TRUE(embedded_test_server()->Start());
  Ask(21, finder, "Terminal");
  const std::string finder_icon = RequestIcon();
  ASSERT_FALSE(finder_icon.empty());
  const base::DictValue asked = CluAgentSessions::Get().StateValue();
  ASSERT_TRUE(CluAgentSessions::Get().Decide(*asked.FindStringByDottedPath("request.id"), true));
  base::test::TestFuture<std::string> open;
  Call(21, "open", base::StrCat({R"({"url":")", embedded_test_server()->GetURL("/title1.html").spec(), R"(","show":true})"}),
       open.GetCallback());
  ASSERT_NE(open.Get().find("Opened"), std::string::npos);
  const std::string row = window().ActiveRowId();
  // Agents act only on a committed web page.
  ASSERT_TRUE(content::WaitForLoadStop(browser()->GetActiveTabInterface()->GetContents()));
  EXPECT_EQ(HoldIcon(row), finder_icon);

  // The next command on a new connection: its lookup hasn't answered when it acts on the held tab.
  CluAgentController::Get().ConnectionOpened(22, AgentPeerForProcess(finder));
  Init(22, "Terminal");
  base::test::TestFuture<std::string> snapshot;
  Call(22, "snapshot", base::StrCat({R"({"tab":")", row, R"("})"}), snapshot.GetCallback());
  EXPECT_EQ(HoldIcon(row), finder_icon);
  EXPECT_FALSE(snapshot.Get().empty());
  EXPECT_TRUE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(HoldIcon(row), finder_icon);
}

// One connection initializing again as the same app resolves its icon once; a new name waits for the lookup in
// flight, whose reply is dropped, and then looks up its own.
IN_PROC_BROWSER_TEST_F(CluAgentIconBrowserTest, RepeatedInitializeLooksUpOnce) {
  const base::ProcessId finder = AppPid(@"com.apple.finder");
  ASSERT_NE(finder, base::kNullProcessId) << "Finder is not running";
  CluAgentController& controller = CluAgentController::Get();
  const int before = controller.icon_lookups_for_test();
  controller.ConnectionOpened(31, AgentPeerForProcess(finder));
  Init(31, "Some Agent");
  Init(31, "Some Agent");
  Init(31, "Some Agent");
  EXPECT_EQ(controller.icon_lookups_for_test(), before + 1);
  Init(31, "Other Agent");
  EXPECT_EQ(controller.icon_lookups_for_test(), before + 1);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(controller.icon_lookups_for_test(), before + 2);
  // The same name again after its icon landed looks up nothing, and the request wears the icon.
  Init(31, "Other Agent");
  Call(31, "tabs", "{}", base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); }));
  EXPECT_EQ(RequestIcon(), AgentAppPathIconUrl(AgentPeerAppPath(finder)));
  EXPECT_EQ(controller.icon_lookups_for_test(), before + 2);
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*state.FindStringByDottedPath("request.client"), "Other Agent");
}

// A known agent's name lends its app's icon only to a caller whose app is that agent's app: "Claude Code" from Finder
// wears Finder's icon and the sheet says it comes from Finder; with no app it wears none.
IN_PROC_BROWSER_TEST_F(CluAgentIconBrowserTest, NameIconOnlyFromTheAgentsOwnApp) {
  const base::ProcessId finder = AppPid(@"com.apple.finder");
  ASSERT_NE(finder, base::kNullProcessId) << "Finder is not running";
  Ask(9, base::kNullProcessId, "Claude Code");
  EXPECT_EQ(RequestIcon(), "");
  Deny();
  Ask(10, finder, "Claude Code");
  EXPECT_EQ(RequestIcon(), AgentAppPathIconUrl(AgentPeerAppPath(finder)));
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*state.FindStringByDottedPath("request.from"), "Finder");
  EXPECT_FALSE(CluAgentSessions::Get().CachedAgentIcon("Claude Code"));
  Deny();
  // From Claude's own app, when it runs here, the name's icon stands.
  const base::ProcessId claude = AppPid(@"com.anthropic.claudefordesktop");
  if (claude == base::kNullProcessId) {
    GTEST_SKIP() << "Claude is not running in this VM";
  }
  Ask(11, claude, "Claude Code");
  EXPECT_EQ(RequestIcon(), AgentAppIconUrl({"com.anthropic.claudefordesktop"}));
  EXPECT_TRUE(CluAgentSessions::Get().CachedAgentIcon("Claude Code"));
}

// No known app and no peer process: no icon, so the sheet draws the letter.
IN_PROC_BROWSER_TEST_F(CluAgentIconBrowserTest, NoAppNoIcon) {
  Ask(13, base::kNullProcessId, "Some Agent");
  EXPECT_EQ(RequestIcon(), "");
  EXPECT_FALSE(CluAgentSessions::Get().CachedAgentIcon("Some Agent"));
  EXPECT_TRUE(AgentPeerAppPath(base::kNullProcessId).empty());
  // Rio's own process never lends its icon.
  EXPECT_TRUE(AgentPeerAppPath(base::GetCurrentProcId()).empty());
}

}  // namespace
}  // namespace clu
