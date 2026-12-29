// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/rio_cli_args.h"

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "clu/browser/agent/clu_agent_tools.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

std::optional<RioCliCall> Parse(std::vector<std::string> args, std::string env = "") {
  std::string error;
  return ParseRioArgs(args, env, &error);
}

std::string Wrong(std::vector<std::string> args) {
  std::string error;
  EXPECT_FALSE(ParseRioArgs(args, "", &error));
  return error;
}

// The call's arguments as JSON.
std::string Args(std::vector<std::string> args) {
  std::string error;
  std::optional<RioCliCall> call = ParseRioArgs(args, "", &error);
  if (!call) {
    return error;
  }
  std::string json;
  base::JSONWriter::Write(call->args, &json);
  return json;
}

TEST(RioCliArgsTest, BuildsEachCommand) {
  std::optional<RioCliCall> open = Parse({"open", "https://example.com", "--space", "Work", "--peek"});
  ASSERT_TRUE(open);
  EXPECT_EQ(open->tool, "open");
  EXPECT_EQ(*open->args.FindString("url"), "https://example.com");
  EXPECT_EQ(*open->args.FindString("space"), "Work");
  EXPECT_EQ(open->args.FindBool("peek"), true);
  EXPECT_EQ(open->client, "Terminal");

  std::optional<RioCliCall> fill = Parse({"--client", "Claude Code", "fill", "e3", "hello world"});
  ASSERT_TRUE(fill);
  EXPECT_EQ(fill->client, "Claude Code");
  EXPECT_EQ(*fill->args.FindString("text"), "hello world");

  std::optional<RioCliCall> shot = Parse({"screenshot", "--out", "/tmp/a.png"}, "Codex");
  ASSERT_TRUE(shot);
  EXPECT_EQ(shot->out, "/tmp/a.png");
  EXPECT_EQ(shot->client, "Codex");

  EXPECT_EQ(Parse({"agent", "attach", "--space", "Work"})->tool, "attach");
  EXPECT_EQ(Parse({"attach", "Work"})->tool, "attach");
  EXPECT_EQ(Parse({"agent", "detach"})->tool, "detach");
  EXPECT_EQ(Parse({"mcp"})->kind, RioCliCall::Kind::kMcp);
  EXPECT_TRUE(Parse({"spaces", "--json"})->json);
}

TEST(RioCliArgsTest, ReadTakesATabAndItsPaging) {
  std::optional<RioCliCall> read = Parse({"read", "t1", "--offset", "20000", "--limit", "500", "--find", "Balance"});
  ASSERT_TRUE(read);
  EXPECT_EQ(read->tool, "read");
  EXPECT_EQ(*read->args.FindString("tab"), "t1");
  EXPECT_EQ(read->args.FindInt("offset"), 20000);
  EXPECT_EQ(read->args.FindInt("limit"), 500);
  EXPECT_EQ(*read->args.FindString("find"), "Balance");
  EXPECT_TRUE(Parse({"read"})->args.empty());
  EXPECT_FALSE(Parse({"read", "--offset", "soon"}));
  EXPECT_FALSE(Parse({"read", "--limit"}));
  EXPECT_FALSE(Parse({"read", "--find"}));
  EXPECT_FALSE(Parse({"read", "t1", "t2"}));
  EXPECT_FALSE(Parse({"click", "e1", "--find", "x"}));
}

TEST(RioCliArgsTest, NamesComeInThreeWays) {
  const std::string want = R"({"count":2,"ref":"e2"})";
  EXPECT_EQ(Args({"click", "e2", "--count", "2"}), want);
  EXPECT_EQ(Args({"click", "--count=2", "--ref=e2"}), want);
  EXPECT_EQ(Args({"click", "count=2", "ref=e2"}), want);
  // Words fill what has no name yet.
  EXPECT_EQ(Args({"fill", "text=hi", "e3"}), R"({"ref":"e3","text":"hi"})");
  // After -- nothing is an option, and a word that only looks like a name stays whole.
  EXPECT_EQ(Args({"fill", "e3", "--", "text=--x"}), R"({"ref":"e3","text":"text=--x"})");
  EXPECT_EQ(Args({"fill", "e3", "a=b"}), R"({"ref":"e3","text":"a=b"})");
  EXPECT_EQ(Args({"open", "https://a.example/?url=1"}), R"({"url":"https://a.example/?url=1"})");
  EXPECT_EQ(Args({"fill", "e3", ""}), R"({"ref":"e3","text":""})");
  EXPECT_EQ(Args({"drag", "e1", "--dx", "-20"}), R"({"dx":-20,"ref":"e1"})");
}

TEST(RioCliArgsTest, WordsGoWhereAPersonExpects) {
  EXPECT_EQ(Args({"close", "t1"}), R"({"tab":"t1"})");
  EXPECT_EQ(Args({"drag", "e1", "e2"}), R"({"ref":"e1","to":"e2"})");
  EXPECT_EQ(Args({"scroll", "down"}), R"({"direction":"down"})");
  EXPECT_EQ(Args({"folder", "create", "Trips"}), R"({"action":"create","name":"Trips"})");
  EXPECT_EQ(Args({"folder", "rename", "Trips", "Travel"}), R"({"action":"rename","folder":"Trips","name":"Travel"})");
  EXPECT_EQ(Args({"folder", "delete", "Trips"}), R"({"action":"delete","folder":"Trips"})");
  EXPECT_EQ(Args({"dialog", "ok"}), R"({"accept":true})");
  EXPECT_EQ(Args({"dialog", "cancel"}), R"({"accept":false})");
  EXPECT_EQ(Args({"pin", "t1", "--pinned=false"}), R"({"pinned":false,"tab":"t1"})");
  EXPECT_EQ(Args({"click", "e2", "--modifiers", "shift,meta"}), R"({"modifiers":["shift","meta"],"ref":"e2"})");
  EXPECT_EQ(Args({"upload", "e2", "a, b.pdf", "c.pdf"}), R"({"files":["a, b.pdf","c.pdf"],"ref":"e2"})");
}

TEST(RioCliArgsTest, ABatchIsJsonHereOrOnStdin) {
  EXPECT_EQ(Args({"batch", R"([{"tool":"back"}])"}), R"({"calls":[{"tool":"back"}]})");
  EXPECT_FALSE(Parse({"batch", "back"}));
  EXPECT_FALSE(Parse({"batch", "[]"}));
  std::optional<RioCliCall> later = Parse({"batch", "-", "--go-on"});
  ASSERT_TRUE(later);
  EXPECT_TRUE(later->calls_from_stdin);
  EXPECT_EQ(later->args.FindBool("go_on"), true);
  EXPECT_TRUE(SetRioBatchCalls(R"([{"tool":"back"}])", *later));
  EXPECT_FALSE(SetRioBatchCalls("{}", *later));
}

TEST(RioCliArgsTest, HelpNamesEveryTool) {
  const std::string help = RioHelp();
  for (const AgentTool& tool : AgentTools()) {
    EXPECT_NE(help.find(base::StrCat({"\n  ", tool.name, " "})), std::string::npos) << tool.name;
    EXPECT_TRUE(RioToolHelp(tool.name).starts_with(base::StrCat({"usage: rio ", tool.name}))) << tool.name;
  }
  EXPECT_EQ(Parse({})->help, help);
  EXPECT_EQ(Parse({"help"})->help, help);
  EXPECT_EQ(Parse({"--help"})->help, help);
  EXPECT_EQ(Parse({"click", "--help"})->help, RioToolHelp("click"));
  EXPECT_EQ(Parse({"help", "click"})->help, RioToolHelp("click"));
  EXPECT_TRUE(RioToolHelp("click").starts_with(
      "usage: rio click <ref> [--tab ...] [--button ...] [--count ...] [--modifiers ...]\n\nClick a ref."));
}

TEST(RioCliArgsTest, SaysWhatIsWrongAndHowToMendIt) {
  EXPECT_EQ(Wrong({"clik", "e2"}), "no command named clik. Did you mean click?");
  EXPECT_EQ(Wrong({"evaluate", "alert(1)"}), "no command named evaluate");
  EXPECT_EQ(Wrong({"help", "clik"}), "no command named clik. Did you mean click?");
  EXPECT_EQ(Wrong({"tabs", "--nope", "x"}), "tabs has no --nope. rio help tabs says what it takes");
  EXPECT_EQ(Wrong({"tabs", "--space"}), "--space needs a value");
  EXPECT_EQ(Wrong({"click", "e1", "--ref", "e2", "--ref", "e3"}), "ref is given twice");
  EXPECT_EQ(Wrong({"click"}), "click needs ref. It takes: click <ref> [tab] [button] [count] [modifiers]");
  EXPECT_EQ(Wrong({"click", "e1", "--button", "top"}), "click's button is one of left, right, middle");
  EXPECT_EQ(Wrong({"click", "e1", "e2"}), "too many words for click: e2. rio help click says what it takes");
  EXPECT_EQ(Wrong({"dialog", "maybe"}), "accept is true or false, not maybe");
  EXPECT_FALSE(Parse({"open"}));
  EXPECT_FALSE(Parse({"fill", "e1"}));
  EXPECT_FALSE(Parse({"agent", "attach"}));
  EXPECT_FALSE(Parse({"agent", "explode"}));
}

// A page wrote its title and text: neither may drive the terminal.
TEST(RioCliArgsTest, APageCantDriveTheTerminal) {
  EXPECT_EQ(RioTerminalText("a\x1b]0;pwned\x07" "b\tc\nd"), "a\\u001b]0;pwned\\u0007b\tc\nd");
  EXPECT_EQ(RioTerminalText("\r\x7f\xC2\x9b" "31m"), "\\u000d\\u007f\\u009b31m");
  EXPECT_EQ(RioTerminalText("a\xE2\x80\xAE" "b"), "a\\u202eb");
  EXPECT_EQ(RioTerminalText("\xE6\x97\xA5 \xF0\x9F\x98\x80"), "\xE6\x97\xA5 \xF0\x9F\x98\x80");
  EXPECT_EQ(RioTerminalText("\xFF"), "\xEF\xBF\xBD");
}

TEST(RioCliArgsTest, FilesOfOneAnswerAreNumbered) {
  EXPECT_EQ(RioOutFile("", "rio-screenshot.png", 0), "rio-screenshot.png");
  EXPECT_EQ(RioOutFile("", "rio-screenshot.png", 1), "rio-screenshot-2.png");
  EXPECT_EQ(RioOutFile("/tmp/a.b/shot.png", "x", 2), "/tmp/a.b/shot-3.png");
}

TEST(RioCliArgsTest, LinesAreJsonRpc) {
  std::optional<RioCliCall> call = Parse({"click", "e2", "--tab", "t"});
  std::optional<base::Value> init = base::JSONReader::Read(RioInitializeLine("Claude Code"), base::JSON_PARSE_RFC);
  ASSERT_TRUE(init);
  EXPECT_EQ(*init->GetDict().FindStringByDottedPath("params.clientInfo.name"), "Claude Code");
  EXPECT_EQ(init->GetDict().FindBoolByDottedPath("params.rio.cli"), true);
  std::optional<base::Value> line = base::JSONReader::Read(RioCallLine(*call), base::JSON_PARSE_RFC);
  ASSERT_TRUE(line);
  EXPECT_EQ(*line->GetDict().FindString("method"), "tools/call");
  EXPECT_EQ(*line->GetDict().FindStringByDottedPath("params.name"), "click");
  EXPECT_EQ(*line->GetDict().FindStringByDottedPath("params.arguments.ref"), "e2");
}

}  // namespace
}  // namespace clu
