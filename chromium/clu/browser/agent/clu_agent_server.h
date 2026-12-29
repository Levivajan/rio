// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_SERVER_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_SERVER_H_

#include <memory>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process_handle.h"
#include "base/threading/sequence_bound.h"
#include "base/threading/thread.h"
#include "clu/browser/agent/clu_agent_peer.h"

// The agent socket (beta.agentControl): a Unix socket at
// ~/Library/Application Support/Rio/agent.sock, mode 0600 in a 0700 folder, that only takes connections from the
// same user (getpeereid). Never a TCP port. Each connection sends JSON-RPC lines; the server hands each line to the
// UI thread and writes back what the UI answers. Its own IO thread does the socket work; a new connection's peer
// (ReadAgentPeer: its process and the code identity its audit token names) goes to the UI thread before its first
// line.
namespace clu {

class CluAgentServer {
 public:
  // A connection opening from `peer`; a line from connection `id`; a connection closing.
  using OpenedCallback = base::RepeatingCallback<void(int id, AgentPeer peer)>;
  using LineCallback = base::RepeatingCallback<void(int id, std::string line)>;
  using ClosedCallback = base::RepeatingCallback<void(int id)>;

  CluAgentServer(OpenedCallback on_opened, LineCallback on_line, ClosedCallback on_closed);
  CluAgentServer(const CluAgentServer&) = delete;
  CluAgentServer& operator=(const CluAgentServer&) = delete;
  ~CluAgentServer();

  // ~/Library/Application Support/Rio/agent.sock; CLU_AGENT_SOCKET (configuration, for tests) overrides it.
  static base::FilePath SocketPath();

  // Listens; false when it already does. Stop closes the socket and every connection and removes the file.
  bool Start();
  void Stop();
  bool running() const { return !core_.is_null(); }

  // Writes `text` (whole lines) to connection `id`; nothing when it closed.
  void Send(int id, std::string text);
  // Closes connection `id`.
  void Close(int id);

 private:
  class Core;

  void OnOpened(int id, AgentPeer peer) { on_opened_.Run(id, std::move(peer)); }
  void OnLine(int id, std::string line) { on_line_.Run(id, std::move(line)); }
  void OnClosed(int id) { on_closed_.Run(id); }
  // The socket could not listen: running() turns false, so the next switch change tries again.
  void OnListenFailed();

  OpenedCallback on_opened_;
  LineCallback on_line_;
  ClosedCallback on_closed_;
  std::unique_ptr<base::Thread> thread_;
  base::SequenceBound<Core> core_;
  base::WeakPtrFactory<CluAgentServer> weak_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_SERVER_H_
