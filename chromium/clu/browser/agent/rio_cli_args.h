// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_RIO_CLI_ARGS_H_
#define CLU_BROWSER_AGENT_RIO_CLI_ARGS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/values.h"

// The rio tool's arguments and help, pure so clu_unittests covers them. Every tool of
// clu_agent_tools.h is a command: `rio click e2 --count 2`, `rio click ref=e2 count=2` and `rio click --ref=e2` are one
// call. What a tool needs comes in order without a name; words after -- are never options.
namespace clu {

struct RioCliCall {
  enum class Kind {
    // A tool call.
    kCall,
    // `rio mcp`: relay stdio to the socket.
    kMcp,
    // `help` is all there is to say.
    kHelp,
  };
  RioCliCall();
  RioCliCall(RioCliCall&&);
  RioCliCall& operator=(RioCliCall&&);
  ~RioCliCall();

  Kind kind = Kind::kCall;
  std::string help;
  std::string tool;
  base::DictValue args;
  std::string client;
  // Where a picture or a PDF goes; empty for rio-screenshot.png and rio-page.pdf here.
  std::string out;
  // Print the answer as JSON.
  bool json = false;
  // `rio batch -`: the calls come from stdin.
  bool calls_from_stdin = false;
};

// Null with `error` set for a bad command line. `env_client` is RIO_AGENT_NAME, possibly empty.
std::optional<RioCliCall> ParseRioArgs(const std::vector<std::string>& args,
                                       const std::string& env_client,
                                       std::string* error);

// Every command with its line, by group; then what one command takes.
std::string RioHelp();
std::string RioToolHelp(std::string_view tool);

// A batch's calls from their JSON: the list itself. False when it isn't one.
bool SetRioBatchCalls(std::string_view json, RioCliCall& call);

// The two lines the tool sends: initialize (marking it the rio tool) and the tools/call.
std::string RioInitializeLine(const std::string& client);
std::string RioCallLine(const RioCliCall& call);

// A page's text as a terminal may show it: control characters, and the ones that turn text around, as \u001b. A page
// can't move the cursor, retitle the window or hide a line. Keeps new lines and tabs.
std::string RioTerminalText(std::string_view text);

// The file for picture or PDF number `index` (from 0) of an answer: `out`, numbered from the second on.
std::string RioOutFile(const std::string& out, std::string_view fallback, int index);

// What the tool ends with.
inline constexpr int kRioDone = 0;
// Rio answered that it could not or may not do it.
inline constexpr int kRioRefused = 1;
inline constexpr int kRioBadArguments = 2;
inline constexpr int kRioUnreachable = 3;

extern const char kRioUnreachableText[];

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_RIO_CLI_ARGS_H_
