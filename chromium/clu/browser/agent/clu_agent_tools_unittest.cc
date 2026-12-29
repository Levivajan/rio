// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_tools.h"

#include <set>
#include <string>

#include "base/json/json_reader.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

std::string Check(std::string_view tool, std::string_view json) {
  return CheckAgentArgs(tool, *base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC));
}

TEST(CluAgentToolsTest, TheListAndTheTableAreOne) {
  const base::DictValue listed = AgentToolList();
  const base::ListValue* tools = listed.FindList("tools");
  ASSERT_TRUE(tools);
  ASSERT_EQ(tools->size(), AgentTools().size());
  std::set<std::string_view> names;
  for (const AgentTool& tool : AgentTools()) {
    EXPECT_TRUE(names.insert(tool.name).second) << tool.name;
    EXPECT_FALSE(tool.description.empty()) << tool.name;
    EXPECT_TRUE(IsAgentTool(tool.name));
  }
  for (const char* tool : {"spaces", "tabs", "open", "snapshot", "read", "click", "fill", "press", "screenshot", "attach", "detach"}) {
    EXPECT_TRUE(names.contains(tool)) << tool;
  }
}

// They go around the pause card.
TEST(CluAgentToolsTest, NoToolRunsAScriptOrChangesRequests) {
  for (const char* tool : {"evaluate", "page_evaluate", "script", "run", "mock", "headers", "cookies"}) {
    EXPECT_FALSE(IsAgentTool(tool)) << tool;
  }
}

TEST(CluAgentToolsTest, ArgumentsAreCheckedAgainstTheTable) {
  EXPECT_EQ(Check("click", R"({"ref":"e2"})"), "");
  EXPECT_EQ(Check("click", R"({"ref":"e2","count":2.0,"modifiers":["shift"]})"), "");
  EXPECT_EQ(Check("click", "{}"), "click needs ref. It takes: click <ref> [tab] [button] [count] [modifiers]");
  EXPECT_EQ(Check("click", R"({"ref":"e2","buton":"right"})"),
            "click has no buton. It takes: click <ref> [tab] [button] [count] [modifiers]");
  EXPECT_EQ(Check("click", R"({"ref":2})"), "click's ref is text");
  EXPECT_EQ(Check("click", R"({"ref":"e2","button":"top"})"), "click's button is one of left, right, middle");
  EXPECT_EQ(Check("click", R"({"ref":"e2","count":1.5})"), "click's count is a whole number");
  EXPECT_EQ(Check("dialog", R"({"accept":"yes"})"), "dialog's accept is true or false");
  EXPECT_EQ(Check("upload", R"({"ref":"e1","files":["/a",1]})"), "upload's files is a list of text");
  EXPECT_EQ(Check("evaluate", "{}"), "Rio has no tool named evaluate");
  EXPECT_EQ(Check("emulate", R"({"width":390,"height":844,"phone":true,"scheme":"dark"})"), "");
  EXPECT_EQ(Check("emulate", R"({"scheme":"sepia"})"), "emulate's scheme is one of light, dark");
}

TEST(CluAgentToolsTest, ABatchHoldsOneToTwentyCalls) {
  EXPECT_EQ(Check("batch", R"({"calls":[{"tool":"back"},{"tool":"click","arguments":{"ref":"e1"}}]})"), "");
  EXPECT_NE(Check("batch", R"({"calls":[]})"), "");
  EXPECT_NE(Check("batch", R"({"calls":["back"]})"), "");
  EXPECT_NE(Check("batch", R"({"calls":[{"tool":"back","arguments":"e1"}]})"), "");
  std::string many = R"({"calls":[)";
  for (size_t i = 0; i <= kAgentMaxBatch; ++i) {
    many += i ? R"(,{"tool":"back"})" : R"({"tool":"back"})";
  }
  EXPECT_NE(Check("batch", many + "]}"), "");
}

// The user sees what an agent does for every tool that touches a page.
TEST(CluAgentToolsTest, SaysWhatEveryPageToolDoes) {
  for (const AgentTool& tool : AgentTools()) {
    if (tool.group == "Going places" || (tool.group == "Acting" && tool.name != "batch" && tool.name != "downloads")) {
      EXPECT_FALSE(AgentToolDoing(tool.name).empty()) << tool.name;
    }
  }
  EXPECT_TRUE(AgentToolDoing("spaces").empty());
  EXPECT_TRUE(AgentToolDoing("junk").empty());
}

}  // namespace
}  // namespace clu
