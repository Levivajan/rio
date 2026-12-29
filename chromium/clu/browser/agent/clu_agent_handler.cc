// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_handler.h"

#include <optional>
#include <string>
#include <utility>

#include "base/apple/bundle_locations.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile.h"
#include "clu/browser/agent/clu_agent_icon.h"
#include "clu/browser/agent/clu_agent_notes.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/agent/clu_agent_setup.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"

namespace clu {
namespace {

bool SwitchOn() {
  CluAppSettings* settings = CluAppSettings::Get();
  return settings && settings->GetBool(kAgentControlSettingKey);
}

mojom::CallResultPtr Done(bool found) {
  return found ? NullResult() : ErrorResult(mojom::ErrorCode::kNotFound, "no such agent request or tab");
}

mojom::CallResultPtr Off() {
  return RejectedResult("Let agents use Rio is off");
}

// Reads and writes under the home folder block, and NSWorkspace gives icons on any thread.
constexpr base::TaskTraits kSetupTraits = {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
                                           base::TaskShutdownBehavior::BLOCK_SHUTDOWN};

// The agent's app's icon: by its bundle ids, else by its name in the Applications folder.
std::string SetupIcon(const AgentSetupApp& app) {
  std::string icon = app.bundle_ids.empty() ? std::string() : AgentAppIconUrl(app.bundle_ids);
  for (std::string_view name : app.app_names) {
    const base::FilePath path = base::FilePath("/Applications").Append(base::StrCat({name, ".app"}));
    if (icon.empty() && base::PathExists(path)) {
      icon = AgentAppPathIconUrl(path);
    }
  }
  return icon;
}

std::string_view StateName(AgentConfigState state) {
  switch (state) {
    case AgentConfigState::kAbsent:
      return "absent";
    case AgentConfigState::kAdded:
      return "added";
    case AgentConfigState::kOther:
      return "other";
    case AgentConfigState::kUnreadable:
      return "unreadable";
  }
  return "unreadable";
}

base::Value ListSetupsNow(base::FilePath app) {
  const base::expected<std::string, std::string> command = AgentSetupCommand(app);
  base::ListValue agents;
  for (AgentSetupRow& row : FindAgentSetups(base::GetHomeDir(), command.value_or(""), &SetupIcon)) {
    base::ListValue files;
    for (std::string& file : row.files) {
      files.Append(std::move(file));
    }
    agents.Append(base::DictValue()
                      .Set("id", std::move(row.id))
                      .Set("name", std::move(row.name))
                      .Set("state", StateName(row.state))
                      .Set("files", std::move(files))
                      .Set("after", std::move(row.after))
                      .Set("manual", std::move(row.manual))
                      .Set("icon", std::move(row.icon)));
  }
  return base::Value(base::DictValue()
                         .Set("agents", std::move(agents))
                         .Set("problem", command.has_value() ? base::Value() : base::Value(command.error())));
}

// Its text goes into Settings as it is: a config file is UTF-8, and one that isn't shows as well as it can.
std::string Shown(const std::string& text) {
  return std::string(base::TruncateUTF8ToByteSize(base::UTF16ToUTF8(base::UTF8ToUTF16(text)), 16 * 1024));
}

base::expected<base::Value, std::string> PlanSetupNow(base::FilePath app, std::string id, bool add) {
  const base::expected<std::string, std::string> command = AgentSetupCommand(app);
  // Taking Rio out needs no tool.
  if (add && !command.has_value()) {
    return base::unexpected(command.error());
  }
  base::expected<AgentSetupPlan, std::string> plan =
      PlanAgentSetup(base::GetHomeDir(), command.value_or(""), id, add);
  if (!plan.has_value()) {
    return base::unexpected(plan.error());
  }
  base::ListValue changes;
  for (const AgentSetupChange& one : plan->changes) {
    changes.Append(base::DictValue()
                       .Set("path", one.path)
                       .Set("made", one.made)
                       .Set("line", one.change.line)
                       .Set("removed", Shown(one.change.removed))
                       .Set("added", Shown(one.change.added)));
  }
  return base::ok(base::Value(base::DictValue().Set("changes", std::move(changes)).Set("token", plan->token)));
}

base::expected<base::Value, std::string> ApplySetupNow(base::FilePath app, std::string id, bool add, std::string token) {
  const base::expected<std::string, std::string> command = AgentSetupCommand(app);
  if (add && !command.has_value()) {
    return base::unexpected(command.error());
  }
  const base::expected<void, std::string> done =
      ApplyAgentSetup(base::GetHomeDir(), command.value_or(""), id, add, token);
  if (!done.has_value()) {
    return base::unexpected(done.error());
  }
  return base::ok(base::Value());
}

mojom::CallResultPtr SetupResult(base::expected<base::Value, std::string> result) {
  return result.has_value() ? ValueResult(std::move(*result)) : RejectedResult(result.error());
}

}  // namespace

CluAgentHandler::CluAgentHandler(Profile* profile)
    : profile_(profile && !profile->IsOffTheRecord() ? profile : nullptr) {}
CluAgentHandler::~CluAgentHandler() = default;

void CluAgentHandler::Decide(mojom::AgentDecideInputPtr input, DecideCallback callback) {
  if (!SwitchOn()) {
    std::move(callback).Run(Off());
    return;
  }
  std::move(callback).Run(
      Done(CluAgentSessions::Get().Decide(input->request_id, input->allow, input->always.value_or(false))));
}

void CluAgentHandler::Stop(mojom::AgentStopInputPtr input, StopCallback callback) {
  // Stop works with the switch off too: turning it off ends every session, so there is nothing held anyway.
  std::move(callback).Run(Done(CluAgentSessions::Get().Stop(input->tab_id)));
}

void CluAgentHandler::Resume(mojom::AgentResumeInputPtr input, ResumeCallback callback) {
  if (!SwitchOn() && input->allow) {
    std::move(callback).Run(Off());
    return;
  }
  std::move(callback).Run(Done(CluAgentSessions::Get().Resume(input->tab_id, input->pause_id, input->allow)));
}

void CluAgentHandler::CopyLog(mojom::AgentCopyLogInputPtr input, CopyLogCallback callback) {
  std::optional<std::u16string> text = CluAgentSessions::Get().LogText(input->session_id);
  if (text) {
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste).WriteText(*text);
  }
  std::move(callback).Run(ValueResult(base::Value(base::DictValue().Set("copied", text.has_value()))));
}

void CluAgentHandler::ClearLog(ClearLogCallback callback) {
  CluAgentSessions::Get().ClearLog();
  std::move(callback).Run(NullResult());
}

void CluAgentHandler::RemoveAlways(mojom::AgentRemoveAlwaysInputPtr input, RemoveAlwaysCallback callback) {
  std::move(callback).Run(
      Done(CluAgentSessions::Get().RemoveAlways(input->team_id, input->bundle_id, input->space_id)));
}

void CluAgentHandler::StopSession(mojom::AgentStopSessionInputPtr input, StopSessionCallback callback) {
  std::move(callback).Run(Done(CluAgentSessions::Get().StopSession(input->session_id)));
}

void CluAgentHandler::AllowSpace(mojom::AgentAllowSpaceInputPtr input, AllowSpaceCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  SpacePrivacyPatch patch;
  patch.allow_agents = input->allow;
  if (!spaces || !spaces->SetSpacePrivacy(input->space_id, patch).has_value()) {
    std::move(callback).Run(ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  if (!input->allow) {
    CluAgentSessions::Get().CloseSpace(input->space_id);
  }
  std::move(callback).Run(NullResult());
}

void CluAgentHandler::ListSetups(ListSetupsCallback callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kSetupTraits, base::BindOnce(&ListSetupsNow, base::apple::OuterBundlePath()),
      base::BindOnce(&ValueResult).Then(std::move(callback)));
}

void CluAgentHandler::PlanSetup(mojom::AgentPlanSetupInputPtr input, PlanSetupCallback callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kSetupTraits, base::BindOnce(&PlanSetupNow, base::apple::OuterBundlePath(), input->agent_id, input->add),
      base::BindOnce(&SetupResult).Then(std::move(callback)));
}

void CluAgentHandler::ApplySetup(mojom::AgentApplySetupInputPtr input, ApplySetupCallback callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kSetupTraits,
      base::BindOnce(&ApplySetupNow, base::apple::OuterBundlePath(), input->agent_id, input->add, input->token),
      base::BindOnce(&SetupResult).Then(std::move(callback)));
}

void CluAgentHandler::ListNotes(ListNotesCallback callback) {
  std::move(callback).Run(ValueResult(base::Value(base::DictValue().Set(
      "notes", profile_ ? AgentNoteRows(profile_->GetPrefs()->GetDict(kAgentNotesPref)) : base::ListValue()))));
}

void CluAgentHandler::DeleteNote(mojom::AgentDeleteNoteInputPtr input, DeleteNoteCallback callback) {
  if (profile_) {
    ScopedDictPrefUpdate(profile_->GetPrefs(), kAgentNotesPref)->Remove(input->site);
  }
  std::move(callback).Run(NullResult());
}

}  // namespace clu
