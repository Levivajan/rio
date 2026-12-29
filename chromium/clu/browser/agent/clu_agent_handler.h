// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_HANDLER_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_HANDLER_H_

#include "base/memory/raw_ptr.h"
#include "clu/browser/ui/webui/bridge/bridge_handlers.h"

class Profile;

namespace clu {

// agent.* from the frame WebUI: the approval sheet, Stop, the pause card and the Library's log
// (CluAgentSessions), and from Settings the agents on this Mac, the spaces they may use and their notes. With
// beta.agentControl off there is nothing to answer, so the frame's calls are rejected; Settings' work all the same.
class CluAgentHandler : public DefaultAgentHandler {
 public:
  // `profile` is the WebUI's; its notes are the ones Settings lists.
  explicit CluAgentHandler(Profile* profile);
  ~CluAgentHandler() override;

  // mojom::AgentHandler:
  void Decide(mojom::AgentDecideInputPtr input, DecideCallback callback) override;
  void Stop(mojom::AgentStopInputPtr input, StopCallback callback) override;
  void Resume(mojom::AgentResumeInputPtr input, ResumeCallback callback) override;
  void CopyLog(mojom::AgentCopyLogInputPtr input, CopyLogCallback callback) override;
  void ClearLog(ClearLogCallback callback) override;
  void StopSession(mojom::AgentStopSessionInputPtr input, StopSessionCallback callback) override;
  void RemoveAlways(mojom::AgentRemoveAlwaysInputPtr input, RemoveAlwaysCallback callback) override;
  void AllowSpace(mojom::AgentAllowSpaceInputPtr input, AllowSpaceCallback callback) override;
  void ListSetups(ListSetupsCallback callback) override;
  void PlanSetup(mojom::AgentPlanSetupInputPtr input, PlanSetupCallback callback) override;
  void ApplySetup(mojom::AgentApplySetupInputPtr input, ApplySetupCallback callback) override;
  void ListNotes(ListNotesCallback callback) override;
  void DeleteNote(mojom::AgentDeleteNoteInputPtr input, DeleteNoteCallback callback) override;

 private:
  // Null in a private window: agents never see it, so it has no notes.
  const raw_ptr<Profile> profile_;
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_HANDLER_H_
