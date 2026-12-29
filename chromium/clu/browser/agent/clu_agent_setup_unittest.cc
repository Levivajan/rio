// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_setup.h"

#include <set>
#include <string>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr char kRio[] = "/Applications/Rio.app/Contents/Helpers/rio";

std::string NoApp(const AgentSetupApp&) {
  return std::string();
}
std::string ConductorApp(const AgentSetupApp& app) {
  return app.id == "conductor" ? "data:image/png;base64,AA==" : std::string();
}

// A home folder of its own: the real one is never read.
class CluAgentSetupTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(home_.CreateUniqueTempDir()); }
  base::FilePath At(const std::string& path) { return home_.GetPath().Append(path); }
  void Put(const std::string& path, const std::string& text) {
    ASSERT_TRUE(base::CreateDirectory(At(path).DirName()));
    ASSERT_TRUE(base::WriteFile(At(path), text));
  }
  std::string Text(const std::string& path) {
    std::string text;
    return base::ReadFileToString(At(path), &text) ? text : "none";
  }
  std::vector<AgentSetupRow> Rows(AgentIconOf icon = &NoApp) { return FindAgentSetups(home_.GetPath(), kRio, icon); }
  base::ScopedTempDir home_;
};

TEST_F(CluAgentSetupTest, ListsOnlyTheAgentsThatAreHere) {
  EXPECT_TRUE(Rows().empty());
  Put(".claude.json", "{}");
  Put(".codex/config.toml", "model = \"x\"\n");
  std::vector<AgentSetupRow> rows = Rows();
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].name, "Claude Code");
  EXPECT_EQ(rows[0].files, std::vector<std::string>({"~/.claude.json"}));
  EXPECT_EQ(rows[1].name, "Codex");
  // An app counts too, and runs the agents whose files it shares.
  rows = Rows(&ConductorApp);
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[2].files, std::vector<std::string>({"~/.claude.json", "~/.codex/config.toml"}));
  std::set<std::string_view> ids;
  for (const AgentSetupApp& app : AgentSetupApps()) {
    EXPECT_TRUE(ids.insert(app.id).second);
    EXPECT_FALSE(app.files.empty());
  }
}

TEST_F(CluAgentSetupTest, ShowsTheChangeThenMakesExactlyThat) {
  Put(".claude.json", "{\n  \"mcpServers\": {\n    \"other\": {\"env\": {\"KEY\": \"secret\"}}\n  }\n}\n");
  ASSERT_TRUE(base::SetPosixFilePermissions(At(".claude.json"), 0640));
  const std::string before = Text(".claude.json");
  const base::expected<AgentSetupPlan, std::string> plan = PlanAgentSetup(home_.GetPath(), kRio, "claude-code", true);
  ASSERT_TRUE(plan.has_value());
  ASSERT_EQ(plan->changes.size(), 1u);
  EXPECT_EQ(plan->changes[0].path, "~/.claude.json");
  EXPECT_FALSE(plan->changes[0].made);
  EXPECT_NE(plan->changes[0].change.added.find(kRio), std::string::npos);
  // Looking changes nothing, and only the change looked at is made.
  EXPECT_EQ(Text(".claude.json"), before);
  EXPECT_FALSE(ApplyAgentSetup(home_.GetPath(), kRio, "claude-code", true, "junk").has_value());
  EXPECT_FALSE(ApplyAgentSetup(home_.GetPath(), kRio, "claude-code", false, plan->token).has_value());
  EXPECT_EQ(Text(".claude.json"), before);
  ASSERT_TRUE(ApplyAgentSetup(home_.GetPath(), kRio, "claude-code", true, plan->token).has_value());
  EXPECT_EQ(Rows()[0].state, AgentConfigState::kAdded);
  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(At(".claude.json"), &mode));
  EXPECT_EQ(mode, 0640);

  const base::expected<AgentSetupPlan, std::string> back = PlanAgentSetup(home_.GetPath(), kRio, "claude-code", false);
  ASSERT_TRUE(back.has_value());
  ASSERT_TRUE(ApplyAgentSetup(home_.GetPath(), kRio, "claude-code", false, back->token).has_value());
  EXPECT_EQ(Text(".claude.json"), before);
}

TEST_F(CluAgentSetupTest, AFileThatChangedSinceIsLeftAlone) {
  Put(".claude.json", "{}");
  const base::expected<AgentSetupPlan, std::string> plan = PlanAgentSetup(home_.GetPath(), kRio, "claude-code", true);
  ASSERT_TRUE(plan.has_value());
  Put(".claude.json", "{\"new\": 1}");
  EXPECT_FALSE(ApplyAgentSetup(home_.GetPath(), kRio, "claude-code", true, plan->token).has_value());
  EXPECT_EQ(Text(".claude.json"), "{\"new\": 1}");
}

TEST_F(CluAgentSetupTest, MakesAMissingFileForTheUserAlone) {
  ASSERT_TRUE(base::CreateDirectory(At(".cursor")));
  const base::expected<AgentSetupPlan, std::string> plan = PlanAgentSetup(home_.GetPath(), kRio, "cursor", true);
  ASSERT_TRUE(plan.has_value());
  EXPECT_TRUE(plan->changes[0].made);
  ASSERT_TRUE(ApplyAgentSetup(home_.GetPath(), kRio, "cursor", true, plan->token).has_value());
  EXPECT_NE(Text(".cursor/mcp.json").find(kRio), std::string::npos);
  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(At(".cursor/mcp.json"), &mode));
  EXPECT_EQ(mode, 0600);
}

// People keep these files in a folder of their own and link to them.
TEST_F(CluAgentSetupTest, FollowsALinkAndKeepsIt) {
  Put("dots/claude.json", "{}");
  ASSERT_TRUE(base::CreateSymbolicLink(At("dots/claude.json"), At(".claude.json")));
  const base::expected<AgentSetupPlan, std::string> plan = PlanAgentSetup(home_.GetPath(), kRio, "claude-code", true);
  ASSERT_TRUE(plan.has_value());
  ASSERT_TRUE(ApplyAgentSetup(home_.GetPath(), kRio, "claude-code", true, plan->token).has_value());
  EXPECT_TRUE(base::IsLink(At(".claude.json")));
  EXPECT_NE(Text("dots/claude.json").find(kRio), std::string::npos);
}

TEST_F(CluAgentSetupTest, AFileRioCantChangeGetsTheEntryToCopy) {
  Put(".gemini/settings.json", "// mine\n{}");
  const std::vector<AgentSetupRow> rows = Rows();
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].state, AgentConfigState::kUnreadable);
  EXPECT_NE(rows[0].manual.find(kRio), std::string::npos);
  EXPECT_FALSE(PlanAgentSetup(home_.GetPath(), kRio, "gemini-cli", true).has_value());
  EXPECT_FALSE(PlanAgentSetup(home_.GetPath(), kRio, "junk", true).has_value());
}

TEST_F(CluAgentSetupTest, OnlyAnInstalledRioIsGivenToAnAgent) {
  EXPECT_FALSE(AgentSetupCommand(base::FilePath("/Volumes/Rio/Rio.app")).has_value());
  EXPECT_FALSE(AgentSetupCommand(base::FilePath("/private/var/folders/x/AppTranslocation/y/d/Rio.app")).has_value());
  EXPECT_FALSE(AgentSetupCommand(At("Rio.app")).has_value());
  Put("Rio.app/Contents/Helpers/rio", "");
  EXPECT_EQ(AgentSetupCommand(At("Rio.app")).value(), At("Rio.app/Contents/Helpers/rio").value());
}

}  // namespace
}  // namespace clu
