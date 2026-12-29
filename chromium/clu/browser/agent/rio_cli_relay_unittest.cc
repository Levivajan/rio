// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/rio_cli_relay.h"

#include <optional>
#include <string>

#include "base/json/json_reader.h"
#include "clu/browser/agent/clu_agent_tools.h"
#include "clu/browser/agent/rio_cli_args.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr char kHello[] =
    R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"clientInfo":{"name":"Codex"}}})";
constexpr char kCall[] = R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"tabs"}})";

base::DictValue Dict(const std::string& line) {
  EXPECT_TRUE(line.ends_with('\n')) << line;
  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(line, base::JSON_PARSE_RFC);
  EXPECT_TRUE(dict) << line;
  return dict ? std::move(*dict) : base::DictValue();
}

TEST(RioRelayTest, PassesLinesOnWhileRioIsThere) {
  RioRelay relay;
  EXPECT_EQ(relay.RioOpened(), "");
  const RioRelay::Out out = relay.FromClient(kHello, true);
  EXPECT_EQ(out.to_rio, std::string(kHello) + "\n");
  EXPECT_EQ(out.to_client, "");
  EXPECT_EQ(relay.FromRio(R"({"id":0,"result":{}})"), "{\"id\":0,\"result\":{}}\n");
  EXPECT_EQ(relay.RioClosed(), "");
}

// An MCP client that starts before Rio does keeps its server: it learns the tools, and each call says what is wrong.
TEST(RioRelayTest, AnswersByItselfWhileRioIsClosed) {
  RioRelay relay;
  RioRelay::Out out = relay.FromClient(kHello, false);
  EXPECT_EQ(out.to_rio, "");
  EXPECT_EQ(*Dict(out.to_client).FindStringByDottedPath("result.serverInfo.name"), "Rio");
  EXPECT_EQ(relay.FromClient(R"({"method":"notifications/initialized"})", false).to_client, "");
  out = relay.FromClient(R"({"id":"a","method":"tools/list"})", false);
  const base::DictValue tools = Dict(out.to_client);
  EXPECT_EQ(*tools.FindString("id"), "a");
  EXPECT_EQ(tools.FindListByDottedPath("result.tools")->size(), AgentTools().size());
  const base::DictValue refused = Dict(relay.FromClient(kCall, false).to_client);
  EXPECT_EQ(refused.FindInt("id"), 7);
  EXPECT_EQ(refused.FindBoolByDottedPath("result.isError"), true);
  EXPECT_EQ(*refused.FindListByDottedPath("result.content")->front().GetDict().FindString("text"), kRioUnreachableText);
  EXPECT_EQ(Dict(relay.FromClient("junk", false).to_client).FindIntByDottedPath("error.code"), -32700);
}

// Rio asks who calls when it is back, and the client never sees the answer it didn't ask for.
TEST(RioRelayTest, IntroducesTheClientAgainWhenRioIsBack) {
  RioRelay relay;
  relay.FromClient(kHello, false);
  const base::DictValue again = Dict(relay.RioOpened());
  EXPECT_EQ(*again.FindString("method"), "initialize");
  EXPECT_EQ(*again.FindStringByDottedPath("params.clientInfo.name"), "Codex");
  EXPECT_EQ(relay.FromRio(R"({"id":"rio-relay-initialize","result":{}})"), "");
  EXPECT_EQ(relay.FromClient(kCall, true).to_rio, std::string(kCall) + "\n");
}

TEST(RioRelayTest, AnswersWhatRioStillOwedWhenItCloses) {
  RioRelay relay;
  relay.FromClient(kCall, true);
  relay.FromClient(R"({"id":"b","method":"ping"})", true);
  relay.FromRio(R"({"id":"b","result":{}})");
  const base::DictValue owed = Dict(relay.RioClosed());
  EXPECT_EQ(owed.FindInt("id"), 7);
  EXPECT_EQ(owed.FindBoolByDottedPath("result.isError"), true);
  EXPECT_EQ(relay.RioClosed(), "");
}

}  // namespace
}  // namespace clu
