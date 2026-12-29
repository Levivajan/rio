// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_CONTROLLER_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_CONTROLLER_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "base/process/process_handle.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "base/values.h"
#include "clu/browser/agent/clu_agent_downloads.h"
#include "clu/browser/agent/clu_agent_page.h"
#include "clu/browser/agent/clu_agent_peer.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "clu/browser/agent/clu_agent_server.h"
#include "clu/browser/agent/clu_agent_tabs.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace clu {

class CluWindowState;

// Let agents use Rio (beta.agentControl): runs the agent socket while the switch is on and
// answers each call on Rio's own model: the tools of clu_agent_tools.h, as the rio tool and MCP's tools/call name them.
// Every call into a space waits for the approval sheet first (CluAgentSessions), each call of a batch by itself; actions
// on a purchase, sign-in or banking page wait for a click. With the switch off
// the socket is closed, every session ends and nothing observes anything. Browser process, UI thread.
class CluAgentController : public CluAppSettings::Observer {
 public:
  using Reply = base::OnceCallback<void(std::string line)>;

  static CluAgentController& Get();

  CluAgentController(const CluAgentController&) = delete;
  CluAgentController& operator=(const CluAgentController&) = delete;

  // Every new window calls it; the first call starts watching the switch.
  void Watch();
  // Every new window calls it: `profile`'s always-allowed apps are read once from its prefs.
  void LoadAlways(Profile* profile);

  // Connection `connection` opened from `peer` (ReadAgentPeer): its identity (AgentCallerIdentity) is set here, once,
  // from the code identity of the program that speaks and the app that owns the process, and the icon is that app's.
  void ConnectionOpened(int connection, const AgentPeer& peer);
  // One JSON-RPC line from connection `connection`, answered through `reply` (nothing for a notification). Nothing
  // while the socket is closed: a line queued before the switch went off is dropped.
  void HandleLine(int connection, std::string_view line, Reply reply);
  // The connection closed: a session that isn't the rio tool's ends with its last connection, initialized or not.
  void ConnectionClosed(int connection);

  // An agent's input went to `contents` a moment ago: what the page opens from it stays behind what the user looks at
  // (InterceptNavigate).
  bool ActingOn(content::WebContents* contents) const;

  // A page with no window did not go to `url`: a rule of the user's keeps that site in another container
  // (CluContainerGuard). The call that went there says so.
  void NoteContainerRule(content::WebContents* contents, const GURL& url);

  bool listening() const { return server_.running(); }
  // How many icon lookups went to base::ThreadPool this run.
  int icon_lookups_for_test() const { return icon_lookups_; }

  // `window`'s state.agent: only its profile's requests, holds and sessions, nothing in a private window. A request
  // shows in the window that shows its space, or else in the profile's most recent window.
  static base::DictValue StateFor(CluWindowState* window);

 private:
  friend class base::NoDestructor<CluAgentController>;
  struct Client {
    std::string name;
    // The rio tool's one-call commands (rio.cli in initialize, from a peer ReadAgentPeer found to be the rio tool): its
    // session lasts across its connections while the process it relays for runs.
    bool cli = false;
    // This initialize's caller (CluAgentSessions::SetCallerIcon): its requests and holds wear its icon. Another
    // initialize with the same name on the connection keeps it, so the icon resolves once per connection.
    int caller = 0;
    // The connection's identity (AgentCallerIdentity), the app that owns its process and that app's bundle id, and who
    // the sheet says is asking (AgentCallerFrom), from ConnectionOpened.
    std::string identity;
    base::FilePath app;
    std::string app_id;
    std::string from;
    // The program's code identity (AgentCodeIdentity): a known agent's icon needs its maker's team.
    std::string code;
    // What the user's answer for a space is remembered for (AgentCallerProgram), empty for none.
    std::string program;
    // The verified app the connection runs inside (AgentPeer::app).
    std::optional<AgentVerifiedApp> verified;
    // The caller whose icon lookup is on base::ThreadPool, 0 for none: at most one per connection.
    int loading = 0;
  };

  CluAgentController();
  ~CluAgentController() override;

  // CluAppSettings::Observer:
  void OnAppSettingsChanged() override;
  void Sync();
  // Writes the always-allowed apps to the prefs of every profile LoadAlways read.
  void SaveAlways();

  using Done = AgentDone;
  // One tool call. `caller` (0 for none) is the connection's, for the icon on the requests and holds the tool makes.
  struct Call {
    Call();
    Call(Call&&);
    Call& operator=(Call&&);
    ~Call();

    std::string session;
    int caller = 0;
    std::string tool;
    base::DictValue args;
    // The call's tab and its space, once it is known.
    std::string tab_id;
    std::string space_id;
    // A call of a batch.
    bool batched = false;
    Done done;
  };
  // One action on a page on its way through the checks: click, hover, scroll, fill, type, select, press, drag, upload.
  struct Step {
    Step();
    Step(Step&&);
    Step& operator=(Step&&);
    ~Step();

    std::string session;
    std::string tab_id;
    std::string space_id;
    AgentAction action;
    // The snapshot whose facts were checked.
    std::string gen;
    // The frame its ref is in, 0 for the page, and the snapshot's token there.
    int frame = 0;
    std::string frame_gen;
    // The page around that frame was looked at again and holds what lands in it.
    bool covered = false;
    // Why it waited for the user, kNone when it didn't.
    AgentPause reason = AgentPause::kNone;
    // The element is pinned under this pause's id, empty when it isn't.
    std::string pin;
    // The page grew a frame that changes nothing for this action, so it ran again: at most once.
    bool again = false;
    Done done;
  };
  // The page as an action found it.
  struct Settled {
    Settled();
    Settled(Settled&&);
    Settled& operator=(Settled&&);
    ~Settled();

    std::vector<AgentLine> lines;
    int document = 0;
    GURL url;
    // How long what it loads may take before Rio looks anyway.
    base::TimeTicks until;
  };
  struct Batch;

  // Every call passes here: its arguments, then the space it touches (AskSpace), then the tool.
  void RunTool(Call call);
  void RunBatch(std::unique_ptr<Batch> batch);
  // Runs `next` once the user let the session into `space`, else answers the call. A space that keeps agents out answers
  // with no sheet.
  void AskSpace(Call call, const AgentSpaceRef& space, base::OnceCallback<void(Call)> next);
  void OnSpaceTool(AgentSpaceRef space, GURL url, Call call);
  void Open(const AgentSpaceRef& space, const GURL& url, Call call);
  void OnTab(Call call);
  void OnMove(AgentSpaceRef to, Call call);
  // The sidebar says what the call does until a little after it answered.
  void Working(Call& call);
  void OnHistory(AgentSpaceRef space, Call call);

  // ---- a tab's page (clu_agent_controller_page.cc) -------------------------------------------------------------------
  // Every one of these is on a tab the session holds, with a live page.
  void OnPage(Call call, CluAgentPage& page);
  // A dialog the page opens answers the call: the page's scripts stand still until someone answers it.
  void ShareWithDialog(Call& call, CluAgentPage& page);
  // Answers `said` and the tab's line once the page has loaded, or at `until` as it is then.
  void AnswerLoaded(Call call, std::string said, base::TimeTicks until);
  // Takes a new snapshot into the page's facts, then runs `next` with what is wrong, empty for nothing, and what the
  // page's frames of the same site showed.
  using Looked = base::OnceCallback<void(std::string error, std::vector<AgentFrame> frames)>;
  void Look(CluAgentPage& page, const AgentSnapshotArgs& args, Looked next);
  // The page's own script, after its frames answered. The frames' facts go in with the page's, in one step.
  void LookAtPage(CluAgentPage& page, const AgentSnapshotArgs& args, std::vector<AgentFrame> frames, Looked next);
  void Read(Call call, CluAgentPage& page);
  void ReadPage(Call call, CluAgentPage& page, const AgentReadArgs& args, std::vector<AgentFrame> frames);
  void Snapshot(Call call, CluAgentPage& page);
  void Screenshot(Call call, CluAgentPage& page);
  void Pdf(Call call, CluAgentPage& page);
  void Styles(Call call, CluAgentPage& page);
  void Emulate(Call call, CluAgentPage& page);
  void Go(Call call, CluAgentPage& page);
  void Wait(Call call, CluAgentPage& page);
  void WaitUntil(Call call, base::TimeTicks until);
  void AnswerDialog(Call call, CluAgentPage& page);
  void Downloads(Call call, CluAgentPage& page);
  void Download(Call call, CluAgentPage& page);
  // A download an agent's click, key or navigation led to (CluAgentDownloadWatch): it waits for the user as the
  // download tool does. One no session answers for any more, or that comes while a card waits, is dropped.
  void OnHeldDownload(AgentDownload download);
  void Handoff(Call call, CluAgentPage& page);
  void Notes(Call call, CluAgentPage& page);
  // The site's note, once per session, after what the page says.
  void AddNote(const Call& call, CluAgentPage& page, std::string& text);

  // An action's check: the page and the refs it names. It runs at once, or waits for the user.
  void Check(Step step, CluAgentPage& page);
  // An action that pauses, or one whose element changed since its check: pins its refs, checks it again on the elements'
  // facts as they are now and shows the card built from them. Continue runs Act with that pin.
  void PinThenPause(Step step);
  // After the check: runs the action on its ref of snapshot `gen`, or on the element pinned under the pause. Nothing is
  // done when the element's facts changed since the check (PinThenPause checks again) or another document came in while
  // the act script ran.
  void Act(Step step, bool allowed);
  // Before an action in a frame: the page around it, as it is now, is checked too and covered (kActScript).
  void Cover(Step step, CluAgentPage& page);
  // The rule for the page and, for a ref in a frame, for that frame's own address.
  static AgentPause PauseOf(const CluAgentPage& page,
                            const AgentPageFacts& facts,
                            const Step& step,
                            const AgentTargetFacts* target,
                            const AgentTargetFacts* to);
  void OnActed(Step step, int document, base::Value value);
  // Finds a point of the step's frame in the tab and goes on with it, or answers that something of the page's lies there.
  using Placed = base::OnceCallback<void(Step step, CluAgentPage& page, gfx::PointF at)>;
  void Place(Step step, CluAgentPage& page, gfx::PointF at, int document, Placed next);
  // The checked drag, both ends in the tab.
  void Drag(Step step, CluAgentPage& page, gfx::PointF from, gfx::PointF to);
  // The checked action's own mouse and keys, `at` a point of the page.
  void SendInput(Step step, CluAgentPage& page, gfx::PointF at);
  // The files of an upload the user allowed go to the picker the click opens.
  void GiveFiles(Step step, CluAgentPage& page, gfx::PointF at);
  // Answers an action with what it changed, once the page has settled.
  void Finish(Step step, CluAgentPage& page, std::string text);
  void Settle(Step step, Settled before, std::string text);

  // The session still may use the page: the switch is on, it holds the tab, the tab is still in the space it was allowed
  // and that space still lets agents in. What outlives Stop or a move to another space answers nothing.
  bool MayStillAnswer(const std::string& session, const std::string& tab_id, const std::string& space_id) const;

  // `connection`'s app icon for its caller: a known agent's cached icon at once, else looked up on base::ThreadPool
  // after initialize has answered, so the socket's IO thread and the reply never wait; state.agent republishes when
  // it lands. Only a known agent's app icon is cached by name; the peer's app stands for this connection only. While
  // a lookup is in flight none is posted; a reply for a replaced caller is dropped and the newest caller looks up.
  void ResolveIcon(int connection);

  // A held tab's page went: nobody holds it, a paused action is refused, its page facts go.
  void TabGone(const std::string& tab_id);
  // The session holds the tab, and Rio watches its page while anyone holds it.
  CluAgentPage& HoldTab(const Call& call, content::WebContents* contents);
  // Null when nobody holds the tab.
  CluAgentPage* PageOf(const std::string& tab_id) const;
  // Pages nobody holds any more are watched no more, and those with no window close.
  void Prune();
  void PruneSoon();

  bool watching_ = false;
  // The Clu ids of the profiles LoadAlways read. Only these are saved, so a profile's rows are never overwritten
  // before they were read.
  std::set<std::string> always_profiles_;
  std::map<std::string, std::unique_ptr<CluAgentPage>> pages_;
  base::CallbackListSubscription sessions_changed_;
  bool prune_posted_ = false;
  // The tab each session used last: a call that names none means this one.
  std::map<std::string, std::string> last_tab_;
  // The sites whose note a session has read.
  std::map<std::string, std::set<std::string>> noted_;
  base::CancelableTaskTracker history_tracker_;
  std::map<int, Client> clients_;
  // Each open connection's identity, app and sheet line, from the socket's peer.
  struct Peer {
    std::string identity;
    base::FilePath app;
    std::string app_id;
    std::string from;
    std::string code;
    std::string program;
    std::optional<AgentVerifiedApp> verified;
    bool rio_tool = false;
  };
  // Copies `connection`'s peer into `client`; a connection the socket never described is its own identity.
  void TakePeer(int connection, Client& client);
  std::map<int, Peer> peers_;
  int last_caller_ = 0;
  int icon_lookups_ = 0;
  CluAgentServer server_;
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_CONTROLLER_H_
