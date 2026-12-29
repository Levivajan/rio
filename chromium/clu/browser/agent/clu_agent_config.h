// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_CONFIG_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_CONFIG_H_

#include <string>
#include <string_view>

#include "base/types/expected.h"

// Rio's own entry in the file where an agent keeps its MCP servers (Settings > Agents). Only
// that entry's text changes: the file keeps its order, its spacing and every other server as they were. Pure.
namespace clu {

enum class AgentConfigFormat {
  // A JSON object with the servers under a key.
  kJson,
  // Codex's config.toml: one [mcp_servers.<name>] table per server.
  kToml,
};

struct AgentConfigFile {
  // Under the home folder.
  std::string_view path;
  AgentConfigFormat format;
  // JSON: the key that holds the servers.
  std::string_view key;
  // JSON: the entry says "type": "stdio" too, as that agent's own command writes it.
  bool stdio_type = false;
};

enum class AgentConfigState {
  kAbsent,
  // Rio's entry starts this Rio's tool.
  kAdded,
  // An entry of Rio's name starts something else, as an older place of the app.
  kOther,
  // Not a file Rio can change safely: JSON with comments, or servers kept inline in TOML.
  kUnreadable,
};

// The name of Rio's entry.
inline constexpr char kAgentConfigEntry[] = "rio";

// `text` is empty for a file that doesn't exist. `command` is the rio tool's full path.
AgentConfigState AgentConfigStateOf(const AgentConfigFile& file, std::string_view text, std::string_view command);
// The file with Rio's entry added, or brought up to date with what else it held kept; or why not.
base::expected<std::string, std::string> AgentConfigWithRio(const AgentConfigFile& file,
                                                            std::string_view text,
                                                            std::string_view command);
// The file without Rio's entry.
base::expected<std::string, std::string> AgentConfigWithoutRio(const AgentConfigFile& file, std::string_view text);

// The lines that differ between two texts that differ in one place. A line longer than 400 characters shows only what
// changed in it.
struct AgentConfigChange {
  // The first line that differs, from 1.
  int line = 1;
  std::string removed;
  std::string added;
};
AgentConfigChange AgentConfigDiff(std::string_view before, std::string_view after);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_CONFIG_H_
