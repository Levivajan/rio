// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_ICON_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_ICON_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/process/process_handle.h"

// The agent's own app icon for state.agent, read from the Mac at runtime through
// NSWorkspace, so Rio bundles no other company's logo. Each icon is AgentIconDataUrl (a kAgentIconPixels PNG data
// URL), empty for none.
namespace clu {

// The bundle path of the app that owns process `pid`: the first process up from it whose NSRunningApplication is an
// app's own bundle (AgentAppProcess, IsTopLevelAppBundle), and its bundle id into `bundle_id` when given. Empty for
// none or base::kNullProcessId. UI thread.
base::FilePath AgentPeerAppPath(base::ProcessId pid, std::string* bundle_id = nullptr);

// The rest blocks (NSWorkspace, drawing, PNG encoding): base::ThreadPool with MayBlock, like
// chrome/browser/icon_loader_mac.mm. NSWorkspace is thread-safe.
// The icon of the first installed app among `bundle_ids`.
std::string AgentAppIconUrl(const std::vector<std::string_view>& bundle_ids);
// The icon of the app bundle at `app`.
std::string AgentAppPathIconUrl(const base::FilePath& app);
struct AgentIcon {
  std::string url;
  // From a known agent's app (AgentAppBundleIds), so it may stand for the client's name; a peer's icon never does.
  bool known = false;
};
// A known agent's app by `bundle_ids` (passed only when `peer_app` is that agent's app, IsAgentAppFor), else the
// connection's app at `peer_app`, else none: the sheet draws the name's first letter.
AgentIcon LoadAgentIcon(std::vector<std::string_view> bundle_ids, base::FilePath peer_app);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_ICON_H_
