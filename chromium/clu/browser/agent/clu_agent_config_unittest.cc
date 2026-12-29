// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_config.h"

#include <string>

#include "base/strings/strcat.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr char kRio[] = "/Applications/Rio.app/Contents/Helpers/rio";
constexpr AgentConfigFile kJson = {"a.json", AgentConfigFormat::kJson, "mcpServers", false};
constexpr AgentConfigFile kTyped = {"b.json", AgentConfigFormat::kJson, "servers", true};
constexpr AgentConfigFile kToml = {"c.toml", AgentConfigFormat::kToml, "", false};

std::string With(const AgentConfigFile& file, std::string_view text) {
  const base::expected<std::string, std::string> out = AgentConfigWithRio(file, text, kRio);
  return out.has_value() ? *out : base::StrCat({"error: ", out.error()});
}
std::string Without(const AgentConfigFile& file, std::string_view text) {
  const base::expected<std::string, std::string> out = AgentConfigWithoutRio(file, text);
  return out.has_value() ? *out : base::StrCat({"error: ", out.error()});
}
AgentConfigState State(const AgentConfigFile& file, std::string_view text) {
  return AgentConfigStateOf(file, text, kRio);
}

TEST(CluAgentConfigTest, MakesAFileThatIsNotThere) {
  EXPECT_EQ(With(kJson, ""), R"({
  "mcpServers": {
    "rio": {
      "command": "/Applications/Rio.app/Contents/Helpers/rio",
      "args": ["mcp"]
    }
  }
}
)");
  EXPECT_EQ(With(kTyped, " \n"), R"({
  "servers": {
    "rio": {
      "type": "stdio",
      "command": "/Applications/Rio.app/Contents/Helpers/rio",
      "args": ["mcp"]
    }
  }
}
)");
  EXPECT_EQ(With(kToml, ""), R"([mcp_servers.rio]
command = "/Applications/Rio.app/Contents/Helpers/rio"
args = ["mcp"]
)");
}

// The file keeps its order, its odd spacing and its indent, and taking Rio out gives it back as it was.
TEST(CluAgentConfigTest, ChangesOnlyItsOwnEntryInJson) {
  const std::string files[] = {
      "{\n\t\"z\": 1,\n\t\"mcpServers\": {\n\t\t\"other\": {\"command\": \"x\", \"env\": {\"KEY\": \"a}b,\\\"c\"}}\n\t},\n\t\"a\":   [1,2]\n}",
      "{\n    \"theme\": \"dark\",\n    \"mcpServers\": {}\n}\n",
      "{\"mcpServers\":{\"other\":{\"command\":\"x\"}},\"n\":1.50}",
      "{\r\n  \"mcpServers\": {\r\n    \"other\": {}\r\n  }\r\n}\r\n",
      "{\n  \"a\": {\"mcpServers\": {\"rio\": 1}},\n  \"mcpServers\": { \"other\": {} }\n}\n",
  };
  for (const std::string& text : files) {
    SCOPED_TRACE(text);
    EXPECT_EQ(State(kJson, text), AgentConfigState::kAbsent);
    const std::string with = With(kJson, text);
    EXPECT_EQ(State(kJson, with), AgentConfigState::kAdded) << with;
    // A second time changes nothing.
    EXPECT_EQ(With(kJson, with), with);
    EXPECT_EQ(State(kJson, Without(kJson, with)), AgentConfigState::kAbsent);
    if (text.find("{}\n") == std::string::npos) {
      EXPECT_EQ(Without(kJson, with), text);
    }
  }
  EXPECT_EQ(With(kJson, files[0]),
            "{\n\t\"z\": 1,\n\t\"mcpServers\": {\n\t\t\"other\": {\"command\": \"x\", \"env\": {\"KEY\": \"a}b,\\\"c\"}},\n"
            "\t\t\"rio\": {\n\t\t\t\"command\": \"/Applications/Rio.app/Contents/Helpers/rio\",\n\t\t\t\"args\": [\"mcp\"]\n"
            "\t\t}\n\t},\n\t\"a\":   [1,2]\n}");
  EXPECT_EQ(With(kJson, files[2]),
            R"({"mcpServers":{"other":{"command":"x"}, "rio": {"command": "/Applications/Rio.app/Contents/Helpers/rio", "args": ["mcp"]}},"n":1.50})");
  EXPECT_EQ(With(kJson, "{\n  \"theme\": 1\n}\n"),
            "{\n  \"theme\": 1,\n  \"mcpServers\": {\n    \"rio\": {\n      \"command\": "
            "\"/Applications/Rio.app/Contents/Helpers/rio\",\n      \"args\": [\"mcp\"]\n    }\n  }\n}\n");
}

// Rio takes itself out wherever it stands, and an older place of the app is brought up to date with what the user added.
TEST(CluAgentConfigTest, TakesItselfOutFromAnyPlaceAndMendsAnOldOne) {
  EXPECT_EQ(Without(kJson, R"({"mcpServers": {"rio": {}, "b": 1}})"), R"({"mcpServers": {"b": 1}})");
  EXPECT_EQ(Without(kJson, R"({"mcpServers": {"a": 1, "rio": {}, "b": 1}})"), R"({"mcpServers": {"a": 1, "b": 1}})");
  EXPECT_EQ(Without(kJson, R"({"mcpServers": {"a": 1, "rio": {}}})"), R"({"mcpServers": {"a": 1}})");
  EXPECT_EQ(Without(kJson, R"({"a": 1})"), R"({"a": 1})");
  const std::string old = "{\n  \"mcpServers\": {\n    \"rio\": {\"command\": \"/old/rio\", \"args\": [\"mcp\"], \"env\": {\"A\": \"b\"}}\n  }\n}\n";
  EXPECT_EQ(State(kJson, old), AgentConfigState::kOther);
  EXPECT_EQ(With(kJson, old),
            "{\n  \"mcpServers\": {\n    \"rio\": {\n      \"command\": \"/Applications/Rio.app/Contents/Helpers/rio\",\n"
            "      \"args\": [\"mcp\"],\n      \"env\": {\"A\":\"b\"}\n    }\n  }\n}\n");
}

TEST(CluAgentConfigTest, LeavesJsonItCantReadAlone) {
  for (const char* text : {"// mine\n{}", "{\"a\": 1,}", "[]", "nope", R"({"mcpServers": []})", R"({"mcpServers": {}, "mcpServers": {}})",
                           R"({"mcpServers": {"rio": 1, "rio": 2}})"}) {
    SCOPED_TRACE(text);
    EXPECT_EQ(State(kJson, text), AgentConfigState::kUnreadable);
    EXPECT_FALSE(AgentConfigWithRio(kJson, text, kRio).has_value());
    EXPECT_FALSE(AgentConfigWithoutRio(kJson, text).has_value());
  }
}

TEST(CluAgentConfigTest, ChangesOnlyItsOwnTableInToml) {
  const std::string files[] = {
      "model = \"gpt\"\n",
      "# mine\nmodel = \"gpt\" # a [bracket]\nnotes = \"\"\"\n[mcp_servers.rio]\n\"\"\"\n\n[mcp_servers.other]\ncommand = \"x\"\nargs = [\n  \"[a]\", # why\n  \"b\",\n]\n",
      "[mcp_servers]\nother = { command = \"x\" }\n\n[[hooks]]\nname = 'a \\'\n",
      "a.b = 1\r\n[t]\r\nc = 2\r\n",
  };
  for (const std::string& text : files) {
    SCOPED_TRACE(text);
    EXPECT_EQ(State(kToml, text), AgentConfigState::kAbsent);
    const std::string with = With(kToml, text);
    EXPECT_TRUE(with.starts_with(text)) << with;
    EXPECT_EQ(State(kToml, with), AgentConfigState::kAdded) << with;
    EXPECT_EQ(With(kToml, with), with);
    EXPECT_EQ(Without(kToml, with), text);
  }
  EXPECT_EQ(With(kToml, "a = 1"),
            "a = 1\n\n[mcp_servers.rio]\ncommand = \"/Applications/Rio.app/Contents/Helpers/rio\"\nargs = [\"mcp\"]\n");
}

TEST(CluAgentConfigTest, TakesItsTablesOutOfToml) {
  EXPECT_EQ(Without(kToml, "a = 1\n\n[ mcp_servers . \"rio\" ] # x\ncommand = \"/old\"\n\n[mcp_servers.rio.env]\nA = \"b\"\n\n# next\n[b]\nc = 1\n"),
            "a = 1\n\n# next\n[b]\nc = 1\n");
  const std::string old = "[mcp_servers.rio]\ncommand = \"/old\"\nargs = [\n  \"mcp\",\n]\nstartup_timeout_sec = 20\n\n[b]\n";
  EXPECT_EQ(State(kToml, old), AgentConfigState::kOther);
  EXPECT_EQ(With(kToml, old),
            "[mcp_servers.rio]\ncommand = \"/Applications/Rio.app/Contents/Helpers/rio\"\nargs = [\"mcp\"]\n"
            "startup_timeout_sec = 20\n\n[b]\n");
}

TEST(CluAgentConfigTest, LeavesTomlItCantFollowAlone) {
  for (const char* text :
       {"mcp_servers = { rio = { command = \"x\" } }\n", "mcp_servers.rio.command = \"x\"\n", "[mcp_servers]\nrio = { command = \"x\" }\n",
        "[mcp_servers]\nrio.command = \"x\"\n", "[[mcp_servers.rio]]\na = 1\n", "a = \"open\n", "a = [1,\n", "= 1\n", "just words\n",
        "[mcp_servers.rio]\na = 1\n[mcp_servers.rio]\nb = 1\n"}) {
    SCOPED_TRACE(text);
    EXPECT_EQ(State(kToml, text), AgentConfigState::kUnreadable);
    EXPECT_FALSE(AgentConfigWithRio(kToml, text, kRio).has_value());
    EXPECT_FALSE(AgentConfigWithoutRio(kToml, text).has_value());
  }
}

// What the user agrees to: the lines that change, and no other line of a file that holds other servers' keys.
TEST(CluAgentConfigTest, TheDiffIsOnlyWhatChanges) {
  const std::string before = "{\n  \"mcpServers\": {\n    \"other\": {\n      \"env\": {\"KEY\": \"secret\"}\n    }\n  }\n}\n";
  const AgentConfigChange change = AgentConfigDiff(before, With(kJson, before));
  EXPECT_EQ(change.line, 5);
  EXPECT_EQ(change.removed + change.added, change.added);
  EXPECT_EQ(change.added,
            "    },\n    \"rio\": {\n      \"command\": \"/Applications/Rio.app/Contents/Helpers/rio\",\n      \"args\": [\"mcp\"]");
  const AgentConfigChange back = AgentConfigDiff(With(kJson, before), before);
  EXPECT_EQ(back.added, "");
  EXPECT_EQ(back.removed, change.added);
  EXPECT_EQ(AgentConfigDiff(before, before).added, "");
  // A file on one line shows only what changes in it.
  const std::string line = base::StrCat({R"({"mcpServers":{"other":{"key":")", std::string(500, 's'), R"("}}})"});
  EXPECT_EQ(AgentConfigDiff(line, With(kJson, line)).added.find("ssss"), std::string::npos);
}

}  // namespace
}  // namespace clu
