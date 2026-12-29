// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_server.h"

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <tuple>

#include "base/containers/span.h"
#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/process/process_handle.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "clu/browser/agent/clu_agent_peer.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

int ConnectTo(const base::FilePath& path) {
  sockaddr_un addr = {};
  addr.sun_family = AF_UNIX;
  base::span(addr.sun_path).copy_prefix_from(path.value());
  const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

// The socket is a private file that names each connection's process, hands lines to the UI thread and writes
// answers back.
TEST(CluAgentServerTest, PrivateSocketCarriesLines) {
  base::test::TaskEnvironment env;
  base::ScopedAllowBlockingForTesting allow;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDirUnderPath(base::FilePath("/tmp")));
  const base::FilePath path = dir.GetPath().Append("agent.sock");
  std::unique_ptr<base::Environment> environment = base::Environment::Create();
  environment->SetVar("CLU_AGENT_SOCKET", path.value());
  EXPECT_EQ(CluAgentServer::SocketPath(), path);

  base::test::TestFuture<int, AgentPeer> opened;
  base::test::TestFuture<int, std::string> line;
  base::test::TestFuture<int> closed;
  CluAgentServer server(opened.GetRepeatingCallback(), line.GetRepeatingCallback(), closed.GetRepeatingCallback());
  ASSERT_TRUE(server.Start());
  EXPECT_FALSE(server.Start());

  int fd = -1;
  for (int tries = 0; tries < 200 && fd < 0; ++tries) {
    base::RunLoop().RunUntilIdle();
    usleep(10000);
    fd = ConnectTo(path);
  }
  ASSERT_GE(fd, 0);
  struct stat info = {};
  ASSERT_EQ(stat(path.value().c_str(), &info), 0);
  EXPECT_EQ(info.st_mode & 0777u, 0600u);

  // This test connected, so the peer is this process, and its code identity comes from the connection's audit token:
  // the same one a lookup of this process finds (arm64 code is always signed, at least ad hoc).
  auto [opened_id, peer] = opened.Take();
  EXPECT_EQ(peer.pid, base::GetCurrentProcId());
  EXPECT_FALSE(peer.code.empty());
  EXPECT_EQ(peer.code, AgentPeerForProcess(base::GetCurrentProcId()).code);
  EXPECT_FALSE(peer.exe.empty());
  // Not the rio tool, so whatever its initialize says, it is never a cli connection.
  EXPECT_FALSE(peer.rio_tool);
  EXPECT_TRUE(peer.process.empty());

  const std::string request = "{\"id\":1,\"method\":\"spaces\"}\n";
  ASSERT_EQ(write(fd, request.data(), request.size()), static_cast<ssize_t>(request.size()));
  auto [id, text] = line.Take();
  EXPECT_EQ(id, opened_id);
  EXPECT_EQ(text, "{\"id\":1,\"method\":\"spaces\"}");
  server.Send(id, "{\"ok\":true}\n");
  char buffer[64] = {};
  ssize_t n = 0;
  for (int tries = 0; tries < 200 && n <= 0; ++tries) {
    n = recv(fd, buffer, sizeof(buffer) - 1, MSG_DONTWAIT);
    usleep(10000);
  }
  EXPECT_EQ(std::string(buffer), "{\"ok\":true}\n");
  close(fd);
  EXPECT_EQ(closed.Take(), id);

  server.Stop();
  for (int tries = 0; tries < 200 && base::PathExists(path); ++tries) {
    usleep(10000);
  }
  EXPECT_FALSE(base::PathExists(path));
  environment->UnSetVar("CLU_AGENT_SOCKET");
}

// A connection's number is never reused, across Stop and Start too, and nothing the old socket read before Stop
// reaches the UI thread after it.
TEST(CluAgentServerTest, RestartKeepsConnectionIdsUniqueAndDropsOldLines) {
  base::test::TaskEnvironment env;
  base::ScopedAllowBlockingForTesting allow;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDirUnderPath(base::FilePath("/tmp")));
  const base::FilePath path = dir.GetPath().Append("agent.sock");
  std::unique_ptr<base::Environment> environment = base::Environment::Create();
  environment->SetVar("CLU_AGENT_SOCKET", path.value());

  base::test::TestFuture<int, AgentPeer> opened;
  base::test::TestFuture<int, std::string> line;
  base::test::TestFuture<int> closed;
  CluAgentServer server(opened.GetRepeatingCallback(), line.GetRepeatingCallback(), closed.GetRepeatingCallback());
  auto connect = [&] {
    int fd = -1;
    for (int tries = 0; tries < 200 && fd < 0; ++tries) {
      base::RunLoop().RunUntilIdle();
      usleep(10000);
      fd = ConnectTo(path);
    }
    return fd;
  };

  ASSERT_TRUE(server.Start());
  const int fd = connect();
  ASSERT_GE(fd, 0);
  const int first = std::get<0>(opened.Take());
  const std::string request = "{\"id\":1,\"method\":\"spaces\"}\n";
  ASSERT_EQ(write(fd, request.data(), request.size()), static_cast<ssize_t>(request.size()));
  // The socket's thread reads the line and posts it; the switch goes off before the UI thread runs it.
  usleep(200000);
  server.Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(line.IsReady());
  EXPECT_FALSE(closed.IsReady());
  close(fd);

  ASSERT_TRUE(server.Start());
  const int again = connect();
  ASSERT_GE(again, 0);
  EXPECT_NE(std::get<0>(opened.Take()), first);
  close(again);
  server.Stop();
  environment->UnSetVar("CLU_AGENT_SOCKET");
}

}  // namespace
}  // namespace clu
