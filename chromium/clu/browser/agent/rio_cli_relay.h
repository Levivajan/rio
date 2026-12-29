// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_RIO_CLI_RELAY_H_
#define CLU_BROWSER_AGENT_RIO_CLI_RELAY_H_

#include <map>
#include <string>
#include <string_view>

#include "base/values.h"

// What `rio mcp` says and passes on. An MCP client starts it once and keeps it for hours, so it
// stays up while Rio is closed or the switch is off: it answers initialize and tools/list by itself then, says what is
// wrong for every call, and introduces the client again when Rio is back. Pure: rio_cli.cc owns the pipes.
namespace clu {

class RioRelay {
 public:
  // What to write to each side; empty for nothing. Lines end with a new line.
  struct Out {
    std::string to_rio;
    std::string to_client;
  };

  RioRelay();
  RioRelay(const RioRelay&) = delete;
  RioRelay& operator=(const RioRelay&) = delete;
  ~RioRelay();

  // Rio was reached: what the client said first is said again, and Rio's answer to that is dropped.
  std::string RioOpened();
  // One line of the client's, without its new line. `connected` says whether Rio is there to pass it to.
  Out FromClient(std::string_view line, bool connected);
  // One line of Rio's, for the client.
  std::string FromRio(std::string_view line);
  // Rio went: every call it still owed is answered.
  std::string RioClosed();

 private:
  // The client's initialize params, none until it sent one.
  base::Value hello_;
  // How many answers to a repeated initialize are on their way.
  int again_ = 0;
  // Requests Rio has not answered, by their id as JSON.
  std::map<std::string, base::Value> waiting_;
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_RIO_CLI_RELAY_H_
