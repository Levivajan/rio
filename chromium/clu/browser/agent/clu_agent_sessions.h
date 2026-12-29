// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_SESSIONS_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_SESSIONS_H_

#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "base/values.h"
#include "clu/browser/agent/clu_agent_rules.h"

// What agents hold in this run of Rio (beta.agentControl): sessions, the spaces each one may
// use, the tabs each one holds, the actions waiting at a sensitive page and every session's action log. state.agent
// is StateValue(). Browser process, UI thread. Allow lasts for the agent, its program and the space it was given to
// until Rio quits. Only Always allow outlives the run: the list of verified apps
// each space lets in, which CluAgentController keeps in the profile's prefs.
namespace clu {

// Reading a profile's history is asked for by itself (beta.agentHistory): the same request, sheet
// and Allow as a space's, under this name for a space. No Always allow covers it.
inline constexpr char kAgentHistoryPrefix[] = "history/";
std::string AgentHistorySpace(const std::string& space_id);

// state.agent as WindowSnapshot carries it: a copyable holder of StateValue().
struct AgentStateSnapshot {
  AgentStateSnapshot();
  explicit AgentStateSnapshot(base::DictValue value);
  AgentStateSnapshot(const AgentStateSnapshot& other);
  AgentStateSnapshot& operator=(const AgentStateSnapshot& other);
  ~AgentStateSnapshot();

  base::DictValue value;
};

class CluAgentSessions {
 public:
  using Decision = base::OnceCallback<void(bool allowed)>;

  static CluAgentSessions& Get();

  CluAgentSessions(const CluAgentSessions&) = delete;
  CluAgentSessions& operator=(const CluAgentSessions&) = delete;

  // Runs whenever state.agent changes; windows republish.
  base::CallbackListSubscription AddObserver(base::RepeatingClosure changed);
  // state.agent (src/shared/state/agent.ts) with every request, hold and session.
  base::DictValue StateValue() const;
  // One window's state.agent: the holds and sessions of `spaces` (its profile's spaces; a session that asked for no
  // space yet shows too), and the oldest request for a space in `asks`, so one request shows one sheet.
  base::DictValue StateValue(const std::set<std::string>& spaces, const std::set<std::string>& asks) const;
  // state.agent with nothing in it, for private windows.
  static base::DictValue DefaultStateValue();

  // ---- sessions ------------------------------------------------------------------------------------------------
  // The session of `client` (CleanAgentClientName) calling from `identity` (AgentCallerIdentity), made on its first
  // call. One session per name and identity: each rio command of the same program shares the approval it got, and
  // the same name from another program is another session that asks again. `from` (AgentCallerFrom) is who the
  // approval sheet says is asking. `program` (AgentCallerProgram, empty for none) and `client` are what the user's Allow
  // for a space is remembered for, across their sessions, until Rio quits. `app` (AgentPeer::app) is the verified app
  // the caller runs inside, which the sheet can offer to always allow.
  const std::string& SessionFor(const std::string& client,
                                const std::string& identity,
                                const std::string& from = {},
                                const std::string& program = {},
                                const std::optional<AgentVerifiedApp>& app = std::nullopt);
  // The client a session belongs to; null for an ended or unknown session.
  const std::string* ClientOf(const std::string& session_id) const;
  // How often the user stopped the session: what runs several calls ends when it changes.
  int StopsOf(const std::string& session_id) const;
  // rio agent detach, the MCP client disconnecting, the calling process exiting: the session lets go of its tabs, its
  // waiting requests and pauses answer "not allowed", and its log stays in the Library. What the user allowed its
  // program stays remembered.
  void End(const std::string& session_id);
  // The session of `client` from `identity`, when it has one, ends.
  void EndClient(const std::string& client, const std::string& identity);
  // Socket connection `connection` speaks for `client` from `identity`: after initialize, or at its first call
  // without one ("An agent"). `cli` is the rio tool, whose session outlives its one-call connections while the process
  // its identity is bound to runs (AgentIdentityProcess).
  void Connected(int connection, const std::string& client, const std::string& identity, bool cli);
  // The connection closed: a session ends with the last connection that speaks for it, unless it is the rio tool's for
  // a bound process, which EndExitedCallers ends.
  void Disconnected(int connection);
  // A session relayed by the rio tool for a process that no longer runs (`running` false for its AgentIdentityProcess)
  // ends once no connection speaks for it: the agent that ran rio quit, so its session goes from the Library's list.
  void EndExitedCallers(base::FunctionRef<bool(std::string_view process)> running);
  // Every session ends and every remembered Allow is forgotten (the switch went off). The always-allowed apps stay.
  void EndAll();

  // ---- icons ---------------------------------------------------------------------------------------------------
  // Each agent connection's initialize is a caller (a number above 0, never reused in a run). A request or hold
  // shows the icon of the caller that made it, never another caller's under the same client name: two `rio` calls
  // both named "Terminal" can come from two different apps.
  // `caller`'s app icon (AgentIconDataUrl, empty for none). Its requests and holds take it, the ones made before it
  // landed too, and publish when one changes.
  void SetCallerIcon(int caller, std::string icon);
  // `caller`'s connection closed: its requests and holds keep their icon.
  void ForgetCaller(int caller);
  // A known agent's icon by client name, so its next connection skips the lookup. Only for a name AgentAppBundleIds
  // maps and a non-empty icon; a run remembers kAgentMaxIcons names, dropping the oldest. Rows keep their own copy,
  // so dropping one never takes an icon off the sheet or a held row.
  void CacheAgentIcon(const std::string& client, std::string icon);
  // Null when `client` has no cached icon.
  const std::string* CachedAgentIcon(const std::string& client) const;

  // ---- spaces --------------------------------------------------------------------------------------------------
  // The user allowed the session the space, allowed its agent and program the space earlier in this run, or always
  // allows its app there.
  bool Allowed(const std::string& session_id, const std::string& space_id) const;
  // The first call into a space shows the approval sheet; `done` runs once the user answers (or the session ends).
  // A second request for the same space while one waits joins it. `caller` (0 for none) lends the request its icon.
  // An agent and program the user allowed this space gets in with no sheet until Rio quits, the switch goes off, Stop,
  // or the space is deleted, and so does every program of an always-allowed app. A session refused this space is
  // refused quietly; another session asks again.
  void RequestSpace(const std::string& session_id,
                    const std::string& space_id,
                    const std::string& space_name,
                    Decision done,
                    int caller = 0);
  // The sheet's Allow / Don't Allow. Allow is remembered for the request's agent, program and space; Don't Allow for its
  // session only. The same agent's other requests from that program for that space get the same answer, each lending
  // its own icon. `always` is Always allow: the request's verified app may use the space from now on, whatever program
  // it runs, and its other requests for the space are answered too. False for an unknown request, and for `always`
  // without Allow or a verified app, which answers nothing.
  bool Decide(const std::string& request_id, bool allow, bool always = false);
  // The space was deleted: no Allow is remembered for it, no session may use it, and its requests are refused.
  void ForgetSpace(const std::string& space_id);
  // The space now keeps agents out: every session loses it and lets go of its tabs there, and its requests are refused.
  // Its always-allowed apps stay on the list, and are asked for again if it opens to agents.
  void CloseSpace(const std::string& space_id);

  // ---- always allow --------------------------------------------------------------------------------------------
  // Settings' Remove: the app no longer has the space. Its sessions lose the space and let go of their tabs there, and
  // its programs ask again. False when the app wasn't on the space's list.
  bool RemoveAlways(const std::string& team_id, const std::string& bundle_id, const std::string& space_id);
  // Adds a profile's saved rows ({teamId, bundleId, name, spaceId}), skipping junk and any space not in `spaces`.
  void LoadAlways(const base::ListValue& rows, const std::set<std::string>& spaces);
  // The rows of `spaces`, as LoadAlways reads them.
  base::ListValue AlwaysValue(const std::set<std::string>& spaces) const;
  // Runs whenever the list changes, so it can be saved.
  void SetAlwaysChanged(base::RepeatingClosure changed);

  // ---- tabs ----------------------------------------------------------------------------------------------------
  // `caller` (0 for none) lends the row its icon; a later call on the tab lends its own once that has landed.
  void Hold(const std::string& session_id, const std::string& tab_id, const std::string& space_id, int caller = 0);
  bool Holds(const std::string& session_id, const std::string& tab_id) const;
  // The session that holds the tab, empty for none.
  std::string HolderOf(const std::string& tab_id) const;
  // Some session holds the tab: Rio's tab sleep leaves it awake.
  bool IsHeld(const std::string& tab_id) const;
  // The tab closed: nobody holds it.
  void Release(const std::string& tab_id);
  // Stop in the URL pill: the agent lets go of the tab and loses the tab's space, for its session and for every session
  // of that agent from its program, which asks again next time. An always-allowed app stays on the list but asks again
  // in that space until Always allow is chosen again or Rio restarts, so Stop stops it. False when no agent holds the
  // tab.
  bool Stop(const std::string& tab_id);

  // Stop on the agent's card: Stop for every space the session may use or holds a tab in, and its waiting requests are
  // refused. False for an unknown session.
  bool StopSession(const std::string& session_id);

  // ---- what an agent is doing ----------------------------------------------------------------------------------
  // The session's call is running on `tab_id` (empty for none): state.agent.working shows `text` ("Clicking") until a
  // newer one or ClearWorking with the number this returned. Nothing for an ended session.
  int SetWorking(const std::string& session_id, const std::string& tab_id, const std::string& text, int caller = 0);
  void ClearWorking(const std::string& session_id, int number);

  // ---- sensitive pages -----------------------------------------------------------------------------------------
  // `action` on a held tab waits for a click: Continue runs it, Stop refuses it. `target` (AgentActionText) is what
  // the pause card names. Each pause has its own id in state.agent.holds[tab].pauseId; a new pause on the same tab
  // refuses the older one and shows itself. `pause_id` is the id the element was pinned under in the page (a new one
  // when empty). Returns the pause's id, empty when it ran or was refused at once.
  std::string Pause(const std::string& session_id,
                    const std::string& tab_id,
                    AgentPause reason,
                    const std::string& action,
                    const std::string& target,
                    Decision done,
                    const std::string& pause_id = {});
  // True while the tab waits on a pause: snapshot and every action on it are refused until the user answers.
  bool PauseWaiting(const std::string& tab_id) const;
  // Continue or Stop on pause `pause_id` of the tab. False when the tab waits on no pause by that id (a newer one
  // replaced it), so a click on a card the user saw never approves an action they didn't.
  bool Resume(const std::string& tab_id, const std::string& pause_id, bool allow);

  // ---- the log -------------------------------------------------------------------------------------------------
  void Log(const std::string& session_id,
           const std::string& action,
           const std::string& target,
           const std::string& outcome);
  // The Library's Copy: one line per action. Null for an unknown session.
  std::optional<std::u16string> LogText(const std::string& session_id) const;
  // Forgets the logs of ended sessions.
  void ClearLog();

  void ResetForTest();

 private:
  friend class base::NoDestructor<CluAgentSessions>;

  struct Entry {
    base::Time at;
    std::string action;
    std::string target;
    std::string outcome;
  };
  struct Session {
    Session();
    Session(Session&&);
    Session& operator=(Session&&);
    ~Session();

    std::string id;
    std::string client;
    std::string identity;
    std::string from;
    // AgentCallerProgram, empty for none.
    std::string program;
    // The verified app it runs inside, if any.
    std::optional<AgentVerifiedApp> app;
    // The user allowed it a space at least once.
    bool granted = false;
    base::Time started_at;
    std::optional<base::Time> ended_at;
    int stops = 0;
    std::set<std::string> spaces;
    // Every space the session asked for, allowed or not: the windows of that space's profile show the session.
    std::set<std::string> asked;
    // Spaces the user refused this session: asked again only by another session.
    std::set<std::string> refused;
    std::deque<Entry> log;
  };
  struct Request {
    Request();
    Request(Request&&);
    Request& operator=(Request&&);
    ~Request();

    std::string id;
    std::string session_id;
    std::string space_id;
    std::string space_name;
    std::vector<Decision> waiting;
    int caller = 0;
    std::string icon;
  };
  struct HoldRow {
    HoldRow();
    HoldRow(HoldRow&&);
    HoldRow& operator=(HoldRow&&);
    ~HoldRow();

    std::string session_id;
    std::string space_id;
    AgentPause paused = AgentPause::kNone;
    std::string pause_id;
    std::string action;
    std::string target;
    Decision resume;
    int caller = 0;
    std::string icon;
  };

  struct WorkingRow {
    int number = 0;
    std::string tab_id;
    std::string text;
    int caller = 0;
    std::string icon;
  };

  CluAgentSessions();
  ~CluAgentSessions();

  // Stop for one space: the session's agent and program, and every program of an always-allowed app, lose the space and
  // the history asked for with it, and let go of their tabs there.
  void Revoke(const std::string& session_id, const std::string& space_id);

  base::DictValue Scoped(const std::set<std::string>* spaces, const std::set<std::string>* asks) const;
  // `caller`'s icon, empty for none.
  std::string CallerIcon(int caller) const;
  struct Link {
    std::string client;
    std::string identity;
    bool cli = false;
  };

  Session* Find(const std::string& session_id);
  const Session* Find(const std::string& session_id) const;
  // The user allowed `session`'s client from its program `space_id` earlier in the run; false for an empty program.
  bool Remembered(const Session& session, const std::string& space_id) const;
  // True when `a` and `b` are one program: the same AgentCallerProgram, or the same identity when either has none.
  static bool SameProgram(const Session& a, const Session& b);
  // (team, bundle id, space).
  using AlwaysKey = std::tuple<std::string, std::string, std::string>;
  static AlwaysKey KeyOf(const AgentVerifiedApp& app, const std::string& space_id);
  // `session`'s app is on `space_id`'s list and Stop hasn't paused it.
  bool AlwaysAllowed(const Session& session, const std::string& space_id) const;
  base::ListValue AlwaysRows(const std::set<std::string>* spaces) const;
  void Changed();

  // Newest last; capped at kAgentMaxSessions, dropping the oldest ended one.
  std::vector<Session> sessions_;
  std::deque<Request> requests_;
  std::map<std::string, HoldRow> holds_;
  // By session.
  std::map<std::string, WorkingRow> working_;
  int last_working_ = 0;
  // (client, AgentCallerProgram, space) the user allowed, for this run only: never written to disk.
  std::set<std::tuple<std::string, std::string, std::string>> remembered_;
  // The always-allowed apps and their names, saved in the profile.
  std::map<AlwaysKey, std::string> always_;
  // Rows Stop paused for this run.
  std::set<AlwaysKey> always_stopped_;
  base::RepeatingClosure always_changed_;
  // Each open socket connection's client.
  std::map<int, Link> connections_;
  // Each open caller's icon.
  std::map<int, std::string> caller_icons_;
  // Known agents' client names to icon; `known_order_` oldest first.
  std::map<std::string, std::string> known_icons_;
  std::deque<std::string> known_order_;
  base::RepeatingClosureList observers_;
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_SESSIONS_H_
