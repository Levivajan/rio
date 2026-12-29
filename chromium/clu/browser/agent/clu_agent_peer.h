// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_PEER_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_PEER_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/process/process_handle.h"
#include "clu/browser/agent/clu_agent_rules.h"

// The program on the other end of an agent connection, as the kernel and its code signature
// report it, never as the caller names itself.
namespace clu {

struct AgentPeer {
  AgentPeer();
  AgentPeer(const AgentPeer&);
  AgentPeer& operator=(const AgentPeer&);
  ~AgentPeer();

  // The connecting process (LOCAL_PEERPID); base::kNullProcessId when the socket can't say.
  base::ProcessId pid = base::kNullProcessId;
  // The program that speaks: the connecting process, or the program that ran the rio tool, which only relays. Its
  // path (an app's bundle for an app) and its code identity (AgentCodeIdentity), empty when either can't be read.
  base::FilePath exe;
  std::string code;
  // For the rio tool's parent only: that exact process, "<pid>.<pidversion>" from its audit token, so a grant is
  // shared only with connections relayed for the same process. Empty for a direct connection.
  std::string process;
  // True when the program that speaks is a known shell (IsKnownShell): it is remembered for its process only
  // (AgentCallerProgram).
  bool shell = false;
  // True when the connecting process is Rio's own rio tool, whether or not the program that ran it could be read:
  // only such a connection may be a cli one (CluAgentSessions::Connected).
  bool rio_tool = false;
  // The app the connecting process runs inside, when its running code's signature is verified: the nearest top-level
  // app up its parents, read through its audit token, past another user's process in no app (Terminal's root login).
  // Null for an unverified app or none, and when the program that speaks isn't the app's own code
  // (AgentAppMadeRequest).
  std::optional<AgentVerifiedApp> app;
};

// The peer of connected Unix socket `fd`, read through its audit token (LOCAL_PEERTOKEN), so the code identity is the
// exact process that connected, never a later process that reused its pid. When that process is Rio's own rio tool
// (Contents/Helpers/rio, or rio_cli/rio next to a test binary), the program that ran it speaks: its parent, or past
// shells started for one command (Apple's, or a validly signed Homebrew or /etc/shells zsh, bash or fish) the first
// other program up the chain, each read through its own audit token while the one below still runs as its child, and
// bound to that process (`process`); with no such token or code identity the caller is unknown (empty `code`) and
// `exe` is the parent's path. Blocks briefly in Security.framework and on /etc/shells: the socket's own thread.
AgentPeer ReadAgentPeer(int fd);

// True while the process `process` names ("<pid>.<pidversion>", AgentPeer::process) still runs as that program: the
// pid's audit token has that pidversion, so an exec or a reused pid reads as gone.
bool AgentProcessRunning(std::string_view process);

// The code identity and path of process `pid`, looked up by pid, never `shell` (it would read /etc/shells on the
// caller's thread): for tests.
AgentPeer AgentPeerForProcess(base::ProcessId pid);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_PEER_H_
