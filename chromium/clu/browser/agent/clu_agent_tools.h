// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_TOOLS_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_TOOLS_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/values.h"

// Every tool an agent may call, once: tools/list, the argument check and the rio tool's help and name=value arguments
// all read this table. Pure, and linked into the rio tool too.
namespace clu {

struct AgentToolParam {
  enum class Type { kString, kInteger, kBoolean, kStrings, kCalls };
  std::string_view name;
  Type type = Type::kString;
  bool required = false;
  std::string_view description;
  // What a string may be, separated by |; empty for anything.
  std::string_view choices;
};

struct AgentTool {
  AgentTool(std::string_view name,
            std::string_view group,
            std::string_view description,
            std::vector<AgentToolParam> params);
  AgentTool(const AgentTool&);
  ~AgentTool();

  std::string_view name;
  // Which part of `rio help` lists it.
  std::string_view group;
  std::string_view description;
  std::vector<AgentToolParam> params;
};

// In the order tools/list and rio help show them.
base::span<const AgentTool> AgentTools();
// Null for a name that is no tool.
const AgentTool* FindAgentTool(std::string_view name);
bool IsAgentTool(std::string_view name);
// tools/list's answer: every tool with its input schema.
base::DictValue AgentToolList();
// What is wrong with a call's arguments, in words that say how to mend it; empty when they fit the table. An argument
// the tool doesn't have is wrong too, so a misspelled one never passes silently.
std::string CheckAgentArgs(std::string_view tool, const base::DictValue& args);
// "click <ref> [tab] [button] ...", the tool's line in help and in CheckAgentArgs' answers.
std::string AgentToolUsage(const AgentTool& tool);

// What the user sees while the tool runs ("Clicking"), empty for one that is over at once.
std::string_view AgentToolDoing(std::string_view tool);
// The most calls one batch holds.
inline constexpr size_t kAgentMaxBatch = 20;

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_TOOLS_H_
