// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_SETUP_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_SETUP_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/types/expected.h"
#include "clu/browser/agent/clu_agent_config.h"

// Settings > Agents: the agents Rio knows, whether each is on this Mac, and adding Rio to one or
// taking it out again. A change is shown first (PlanAgentSetup) and only that change is made (ApplyAgentSetup): a file
// that changed in between is left alone. Everything here blocks: base::ThreadPool with MayBlock.
namespace clu {

struct AgentSetupApp {
  std::string_view id;
  std::string_view name;
  std::vector<AgentConfigFile> files;
  std::vector<std::string_view> bundle_ids;
  // Of an app with no bundle id of its own to go by: its names in the Applications folder.
  std::vector<std::string_view> app_names;
  // Under the home folder: one that exists shows the agent is here when no app does.
  std::vector<std::string_view> markers;
  // What to do once Rio is added.
  std::string_view after;
};

// In the order Settings lists them.
base::span<const AgentSetupApp> AgentSetupApps();

struct AgentSetupRow {
  std::string id;
  std::string name;
  AgentConfigState state = AgentConfigState::kAbsent;
  // "~/.claude.json", what adding Rio changes.
  std::vector<std::string> files;
  std::string after;
  // The entry as text, for a file Rio can't change.
  std::string manual;
  // The app's icon as a data URL, empty for none.
  std::string icon;
};

struct AgentSetupChange {
  std::string path;
  // The file is made.
  bool made = false;
  AgentConfigChange change;
};
struct AgentSetupPlan {
  std::vector<AgentSetupChange> changes;
  // Stands for exactly these changes to exactly these files.
  std::string token;
};

// An agent's app's icon as a data URL, empty when no app of it is installed.
using AgentIconOf = std::string (*)(const AgentSetupApp&);

// The agents found under `home`, whose Rio entry would start `command`.
std::vector<AgentSetupRow> FindAgentSetups(const base::FilePath& home, const std::string& command, AgentIconOf icon_of);
base::expected<AgentSetupPlan, std::string> PlanAgentSetup(const base::FilePath& home,
                                                           const std::string& command,
                                                           const std::string& id,
                                                           bool add);
// Makes the change `token` stands for. A link is followed, and a file keeps its permissions.
base::expected<void, std::string> ApplyAgentSetup(const base::FilePath& home,
                                                  const std::string& command,
                                                  const std::string& id,
                                                  bool add,
                                                  const std::string& token);

// The rio tool in this app's bundle, or why no agent can be given it: a copy that runs from a disk image or a
// quarantined place is gone tomorrow.
base::expected<std::string, std::string> AgentSetupCommand(const base::FilePath& app);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_SETUP_H_
