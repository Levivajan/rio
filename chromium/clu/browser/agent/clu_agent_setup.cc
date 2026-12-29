// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_setup.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "crypto/hash.h"

namespace clu {
namespace {

constexpr AgentConfigFile kClaudeCode = {".claude.json", AgentConfigFormat::kJson, "mcpServers", true};
constexpr AgentConfigFile kCodex = {".codex/config.toml", AgentConfigFormat::kToml, "", false};
// No agent's own file comes near it.
constexpr size_t kMaxFileBytes = 32 * 1024 * 1024;

// The agents and where each keeps its servers.
std::vector<AgentSetupApp> MakeApps() {
  return {
      {"claude-code", "Claude Code", {kClaudeCode}, {}, {}, {".claude.json", ".claude"}, "New Claude Code sessions can use Rio."},
      {"claude", "Claude",
       {{"Library/Application Support/Claude/claude_desktop_config.json", AgentConfigFormat::kJson, "mcpServers", false}},
       {"com.anthropic.claudefordesktop"},
       {},
       {"Library/Application Support/Claude"},
       "Quit Claude and open it again."},
      {"codex", "Codex", {kCodex}, {"com.openai.codex"}, {}, {".codex"}, "New Codex sessions can use Rio."},
      {"cursor", "Cursor", {{".cursor/mcp.json", AgentConfigFormat::kJson, "mcpServers", false}},
       {"com.todesktop.230313mzl4w4u92"}, {}, {".cursor"}, "New Cursor chats can use Rio."},
      {"t3-code", "T3 Code", {kCodex, kClaudeCode}, {},
       {"T3 Code", "T3 Code (Alpha)", "T3 Code (Beta)", "T3 Code (Nightly)"}, {}, "New T3 Code threads can use Rio."},
      {"conductor", "Conductor", {kClaudeCode, kCodex}, {"com.conductor.app"}, {}, {}, "New Conductor workspaces can use Rio."},
      {"vscode", "VS Code",
       {{"Library/Application Support/Code/User/mcp.json", AgentConfigFormat::kJson, "servers", true}},
       {"com.microsoft.VSCode"}, {}, {"Library/Application Support/Code"}, "Start Rio from VS Code's list of MCP servers."},
      {"windsurf", "Windsurf", {{".codeium/windsurf/mcp_config.json", AgentConfigFormat::kJson, "mcpServers", false}},
       {"com.exafunction.windsurf"}, {}, {".codeium/windsurf"}, "Refresh Windsurf's MCP servers."},
      {"gemini-cli", "Gemini CLI", {{".gemini/settings.json", AgentConfigFormat::kJson, "mcpServers", false}}, {}, {},
       {".gemini"}, "New Gemini CLI sessions can use Rio."},
      {"lm-studio", "LM Studio", {{".lmstudio/mcp.json", AgentConfigFormat::kJson, "mcpServers", false}},
       {"ai.elementlabs.lmstudio"}, {}, {".lmstudio"}, "Turn Rio on among LM Studio's integrations."},
  };
}

const AgentSetupApp* FindApp(std::string_view id) {
  for (const AgentSetupApp& app : AgentSetupApps()) {
    if (app.id == id) {
      return &app;
    }
  }
  return nullptr;
}

// Those whose folder is there, or all of them when none is: Conductor runs Codex only where Codex has run.
std::vector<AgentConfigFile> FilesFor(const base::FilePath& home, const AgentSetupApp& app) {
  std::vector<AgentConfigFile> out;
  for (const AgentConfigFile& file : app.files) {
    if (base::DirectoryExists(home.Append(file.path).DirName())) {
      out.push_back(file);
    }
  }
  return out.empty() ? app.files : out;
}

// The file as it is, empty for one that isn't there. Null for one that can't be read.
std::optional<std::string> ReadConfig(const base::FilePath& path) {
  if (!base::PathExists(path)) {
    // A link to nowhere is no missing file: writing would replace the link.
    return base::IsLink(path) ? std::nullopt : std::optional<std::string>(std::string());
  }
  std::string text;
  if (base::DirectoryExists(path) || !base::ReadFileToStringWithMaxSize(path, &text, kMaxFileBytes)) {
    return std::nullopt;
  }
  return text;
}

std::string Tilde(const AgentConfigFile& file) {
  return base::StrCat({"~/", file.path});
}

AgentConfigState Together(const std::vector<AgentConfigState>& states) {
  auto all = [&](AgentConfigState state) {
    return std::ranges::all_of(states, [&](AgentConfigState one) { return one == state; });
  };
  if (std::ranges::contains(states, AgentConfigState::kUnreadable)) {
    return AgentConfigState::kUnreadable;
  }
  return all(AgentConfigState::kAbsent) ? AgentConfigState::kAbsent
         : all(AgentConfigState::kAdded) ? AgentConfigState::kAdded
                                         : AgentConfigState::kOther;
}

struct Edit {
  AgentConfigFile file;
  bool there = false;
  std::string before;
  std::string after;
};

struct Edits {
  std::vector<Edit> edits;
  AgentSetupPlan plan;
};

base::expected<Edits, std::string> MakeEdits(const base::FilePath& home,
                                             const std::string& command,
                                             const std::string& id,
                                             bool add) {
  const AgentSetupApp* app = FindApp(id);
  if (!app) {
    return base::unexpected("Rio doesn't know that agent");
  }
  Edits out;
  std::string stands_for = add ? "add" : "remove";
  for (const AgentConfigFile& file : FilesFor(home, *app)) {
    const base::FilePath path = home.Append(file.path);
    std::optional<std::string> text = ReadConfig(path);
    if (!text) {
      return base::unexpected(base::StrCat({"Rio can't read ", Tilde(file)}));
    }
    base::expected<std::string, std::string> after =
        add ? AgentConfigWithRio(file, *text, command) : AgentConfigWithoutRio(file, *text);
    if (!after.has_value()) {
      return base::unexpected(base::StrCat({Tilde(file), ": ", after.error()}));
    }
    if (*after == *text) {
      continue;
    }
    Edit edit{file, base::PathExists(path), std::move(*text), std::move(*after)};
    for (const std::string& part : {std::string(file.path), edit.before, edit.after}) {
      base::StrAppend(&stands_for, {"\n", base::NumberToString(part.size()), ":", part});
    }
    out.plan.changes.push_back({Tilde(file), !edit.there, AgentConfigDiff(edit.before, edit.after)});
    out.edits.push_back(std::move(edit));
  }
  out.plan.token = base::HexEncodeLower(crypto::hash::Sha256(base::as_byte_span(stands_for)));
  return out;
}

// Next to the file, then in its place, so nothing ever reads half of it.
bool WriteConfig(const base::FilePath& path, const std::string& before, const std::string& text) {
  const base::FilePath folder = path.DirName();
  if (!base::DirectoryExists(folder) && !base::CreateDirectory(folder)) {
    return false;
  }
  // The file a link stands for, so the link stays.
  base::FilePath target = path;
  // It may hold keys: only the user reads a new one.
  int mode = base::FILE_PERMISSION_READ_BY_USER | base::FILE_PERMISSION_WRITE_BY_USER;
  if (base::PathExists(path)) {
    target = base::MakeAbsoluteFilePath(path);
    if (target.empty() || !base::GetPosixFilePermissions(target, &mode)) {
      return false;
    }
  }
  base::FilePath fresh;
  if (!base::CreateTemporaryFileInDir(target.DirName(), &fresh)) {
    return false;
  }
  std::optional<std::string> now;
  const bool written = base::WriteFile(fresh, text) && base::SetPosixFilePermissions(fresh, mode) &&
                       (now = ReadConfig(target)) && *now == before && base::ReplaceFile(fresh, target, nullptr);
  if (!written) {
    base::DeleteFile(fresh);
  }
  return written;
}

}  // namespace

base::span<const AgentSetupApp> AgentSetupApps() {
  static const base::NoDestructor<std::vector<AgentSetupApp>> apps(MakeApps());
  return *apps;
}

std::vector<AgentSetupRow> FindAgentSetups(const base::FilePath& home, const std::string& command, AgentIconOf icon_of) {
  std::vector<AgentSetupRow> out;
  for (const AgentSetupApp& app : AgentSetupApps()) {
    AgentSetupRow row;
    row.icon = icon_of(app);
    const bool here = !row.icon.empty() || std::ranges::any_of(app.markers, [&](std::string_view marker) {
      return base::PathExists(home.Append(marker));
    });
    if (!here) {
      continue;
    }
    row.id = app.id;
    row.name = app.name;
    row.after = app.after;
    std::vector<AgentConfigState> states;
    for (const AgentConfigFile& file : FilesFor(home, app)) {
      std::optional<std::string> text = ReadConfig(home.Append(file.path));
      states.push_back(text ? AgentConfigStateOf(file, *text, command) : AgentConfigState::kUnreadable);
      row.files.push_back(Tilde(file));
      if (states.back() == AgentConfigState::kUnreadable && row.manual.empty()) {
        row.manual = AgentConfigWithRio(file, "", command).value_or("");
      }
    }
    row.state = Together(states);
    out.push_back(std::move(row));
  }
  return out;
}

base::expected<AgentSetupPlan, std::string> PlanAgentSetup(const base::FilePath& home,
                                                           const std::string& command,
                                                           const std::string& id,
                                                           bool add) {
  base::expected<Edits, std::string> edits = MakeEdits(home, command, id, add);
  if (!edits.has_value()) {
    return base::unexpected(edits.error());
  }
  return std::move(edits->plan);
}

base::expected<void, std::string> ApplyAgentSetup(const base::FilePath& home,
                                                  const std::string& command,
                                                  const std::string& id,
                                                  bool add,
                                                  const std::string& token) {
  base::expected<Edits, std::string> edits = MakeEdits(home, command, id, add);
  if (!edits.has_value()) {
    return base::unexpected(edits.error());
  }
  if (edits->plan.token != token) {
    return base::unexpected("The file changed since you looked. Look again.");
  }
  for (const Edit& edit : edits->edits) {
    if (!WriteConfig(home.Append(edit.file.path), edit.before, edit.after)) {
      return base::unexpected(base::StrCat({"Rio couldn't write ", Tilde(edit.file)}));
    }
  }
  return base::ok();
}

base::expected<std::string, std::string> AgentSetupCommand(const base::FilePath& app) {
  const std::string path = app.value();
  if (path.starts_with("/Volumes/") || path.find("/AppTranslocation/") != std::string::npos) {
    return base::unexpected("Move Rio to your Applications folder first.");
  }
  const base::FilePath tool = app.Append("Contents/Helpers/rio");
  if (!base::PathExists(tool)) {
    return base::unexpected("This copy of Rio has no rio tool.");
  }
  return base::ok(tool.value());
}

}  // namespace clu
