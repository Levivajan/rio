// Copyright 2026 The Rio Authors. All rights reserved.

#include <memory>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/remote_debugging_server.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/common/content_constants.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"

// Rio refuses --remote-debugging-port and --remote-debugging-pipe on its default data dir, as Google Chrome does since
// 136. Chromium checks this only under GOOGLE_CHROME_BRANDING; the patch
// chrome-browser-devtools-remote_debugging_server.cc.patch turns it on for Rio, so on an unpatched Chromium the two
// Refuses* tests on the default data dir fail. Each test asks Chromium's RemoteDebuggingServer::GetInstance, the call
// BrowserProcessImpl::CreateDevToolsProtocolHandler makes at startup, with this launch's switches.
namespace clu {

using Reason = RemoteDebuggingServer::NotStartedReason;

class CluRemoteDebuggingBrowserTest : public InProcessBrowserTest {
 protected:
  void TearDownOnMainThread() override {
    chrome::SetUsingDefaultUserDataDirectoryForTesting(std::nullopt);
    g_browser_process->local_state()->ClearPref(prefs::kDevToolsRemoteDebuggingAllowed);
    InProcessBrowserTest::TearDownOnMainThread();
  }

  static base::FilePath ActivePortFile() {
    base::FilePath user_data;
    EXPECT_TRUE(base::PathService::Get(chrome::DIR_USER_DATA, &user_data));
    return user_data.Append(content::kDevToolsActivePortFileName);
  }
};

IN_PROC_BROWSER_TEST_F(CluRemoteDebuggingBrowserTest, CluDebugDefaultDataDirRefusesPort) {
  chrome::SetUsingDefaultUserDataDirectoryForTesting(true);
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(switches::kRemoteDebuggingPort, "0");

  auto server = RemoteDebuggingServer::GetInstance(g_browser_process->local_state());
  ASSERT_FALSE(server.has_value());
  EXPECT_EQ(server.error(), Reason::kDisabledByDefaultUserDataDir);
  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_FALSE(base::PathExists(ActivePortFile()));
}

IN_PROC_BROWSER_TEST_F(CluRemoteDebuggingBrowserTest, CluDebugDefaultDataDirRefusesPipe) {
  chrome::SetUsingDefaultUserDataDirectoryForTesting(true);
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(switches::kRemoteDebuggingPipe);

  // Refused before the pipe handler starts, so no fd 3 and 4 are read.
  auto server = RemoteDebuggingServer::GetInstance(g_browser_process->local_state());
  ASSERT_FALSE(server.has_value());
  EXPECT_EQ(server.error(), Reason::kDisabledByDefaultUserDataDir);
}

// The test launch has its own --user-data-dir, as every agent and test launch must: the port opens on loopback and
// Chromium writes DevToolsActivePort into that folder.
IN_PROC_BROWSER_TEST_F(CluRemoteDebuggingBrowserTest, CluDebugOwnDataDirAllowsPort) {
  ASSERT_EQ(chrome::IsUsingDefaultDataDirectory(), std::optional<bool>(false));
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(switches::kRemoteDebuggingPort, "0");

  auto server = RemoteDebuggingServer::GetInstance(g_browser_process->local_state());
  ASSERT_TRUE(server.has_value()) << static_cast<int>(server.error());
  ASSERT_TRUE(base::test::RunUntil([] {
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::string port;
    return base::ReadFileToString(ActivePortFile(), &port) && !port.empty();
  }));
  server->reset();
}

// The DevTools policy (RemoteDebuggingAllowed) still wins over a non-default data dir.
IN_PROC_BROWSER_TEST_F(CluRemoteDebuggingBrowserTest, CluDebugPolicyOffRefusesOwnDataDir) {
  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);
  g_browser_process->local_state()->SetBoolean(prefs::kDevToolsRemoteDebuggingAllowed, false);
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(switches::kRemoteDebuggingPort, "0");

  auto server = RemoteDebuggingServer::GetInstance(g_browser_process->local_state());
  ASSERT_FALSE(server.has_value());
  EXPECT_EQ(server.error(), Reason::kDisabledByPolicy);
}

// Chrome's approval mode is unchanged: with no debugging switch, the default data dir still gets the listener that
// waits for the user's chrome://inspect switch and then asks before each connection. It opens no port by itself.
IN_PROC_BROWSER_TEST_F(CluRemoteDebuggingBrowserTest, CluDebugDefaultDataDirKeepsApprovalMode) {
  chrome::SetUsingDefaultUserDataDirectoryForTesting(true);
  base::test::ScopedCommandLine command_line;
  ASSERT_FALSE(command_line.GetProcessCommandLine()->HasSwitch(switches::kRemoteDebuggingPort));
  ASSERT_FALSE(g_browser_process->local_state()->GetBoolean(prefs::kDevToolsRemoteDebuggingEnabled));

  auto server = RemoteDebuggingServer::GetInstance(g_browser_process->local_state());
  EXPECT_TRUE(server.has_value());
  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_FALSE(base::PathExists(ActivePortFile()));
}

}  // namespace clu
