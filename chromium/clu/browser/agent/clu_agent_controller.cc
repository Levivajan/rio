// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_controller.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "clu/browser/agent/clu_agent_icon.h"
#include "clu/browser/agent/clu_agent_peer.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/agent/clu_agent_text.h"
#include "clu/browser/agent/clu_agent_tools.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "url/gurl.h"

namespace clu {
namespace {

constexpr char kVersion[] = "2025-06-18";
// JSON-RPC errors.
// Visits aren't tied to spaces, so one space's answer can't leave another's out.
constexpr char kHistoryKept[] =
    "A space of that profile keeps agents out, and the profile has one history for all its spaces. Only the user can "
    "change that, in the space's settings.";
constexpr int kParseError = -32700;
constexpr int kMethodNotFound = -32601;
// How long the sidebar goes on saying what an agent did last, so the card doesn't blink between two calls.
constexpr base::TimeDelta kWorkingLinger = base::Seconds(8);
// How long open waits for the page before it answers anyway.
constexpr base::TimeDelta kOpenWait = base::Seconds(10);

bool SwitchOn() {
  CluAppSettings* settings = CluAppSettings::Get();
  return settings && settings->GetBool(kAgentControlSettingKey);
}

// "YYYY-MM-DD HH:MM", local time.
std::string WhenOf(base::Time time) {
  base::Time::Exploded at;
  time.LocalExplode(&at);
  return base::StringPrintf("%04d-%02d-%02d %02d:%02d", at.year, at.month, at.day_of_month, at.hour, at.minute);
}

// The tools that arrange a tab's row and need no page.
bool IsRowTool(std::string_view tool) {
  return tool == "close" || tool == "move" || tool == "pin" || tool == "rename";
}

// The tools that can load a tab that has no live page. The others would wake it, and the user never asked for that.
bool LoadsTab(std::string_view tool) {
  return tool == "reload" || tool == "navigate";
}

}  // namespace

CluAgentController::Call::Call() = default;
CluAgentController::Call::Call(Call&&) = default;
CluAgentController::Call& CluAgentController::Call::operator=(Call&&) = default;
CluAgentController::Call::~Call() = default;

struct CluAgentController::Batch {
  Call call;
  base::ListValue calls;
  size_t next = 0;
  // CluAgentSessions::StopsOf when it began.
  int stops = 0;
  bool go_on = false;
  bool failed = false;
  base::ListValue content;
};

// static
base::DictValue CluAgentController::StateFor(CluWindowState* window) {
  Profile* profile = window->browser()->GetProfile();
  CluModelService* model = profile->IsOffTheRecord() ? nullptr : CluModelService::Get(profile);
  if (!model) {
    return CluAgentSessions::DefaultStateValue();
  }
  std::set<std::string> spaces;
  for (const SpaceRow& row : model->spaces()) {
    spaces.insert(row.id);
  }
  CluWindowState* recent = nullptr;
  for (CluWindowState* w : AgentWindows()) {
    if (w->browser()->GetProfile() == profile) {
      recent = w;
      break;
    }
  }
  std::set<std::string> asks;
  for (const std::string& id : spaces) {
    CluWindowState* showing = AgentWindowShowing(id);
    if (showing == window || (!showing && recent == window)) {
      asks.insert(id);
    }
  }
  return CluAgentSessions::Get().StateValue(spaces, asks);
}

CluAgentPage& CluAgentController::HoldTab(const Call& call, content::WebContents* contents) {
  CluAgentSessions::Get().Hold(call.session, call.tab_id, call.space_id, call.caller);
  last_tab_[call.session] = call.tab_id;
  auto it = pages_.find(call.tab_id);
  if (it == pages_.end() || it->second->web_contents() != contents) {
    it = pages_
             .insert_or_assign(call.tab_id, std::make_unique<CluAgentPage>(
                                                call.tab_id, contents, base::BindRepeating([](const std::string& id) {
                                                  // Destroys the page's watcher.
                                                  CluAgentController::Get().TabGone(id);
                                                })))
             .first;
  }
  return *it->second;
}

CluAgentPage* CluAgentController::PageOf(const std::string& tab_id) const {
  auto it = pages_.find(tab_id);
  return it != pages_.end() ? it->second.get() : nullptr;
}

void CluAgentController::TabGone(const std::string& tab_id) {
  CluAgentSessions::Get().Release(tab_id);
  // Out of the map first: what it still owed answers now, and looks here again.
  auto it = pages_.find(tab_id);
  if (it != pages_.end()) {
    std::unique_ptr<CluAgentPage> page = std::move(it->second);
    pages_.erase(it);
  }
}

void CluAgentController::PruneSoon() {
  if (prune_posted_) {
    return;
  }
  prune_posted_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&CluAgentController::Prune, base::Unretained(this)));
}

void CluAgentController::Prune() {
  prune_posted_ = false;
  CluAgentSessions& sessions = CluAgentSessions::Get();
  std::vector<std::string> gone;
  for (const auto& [id, page] : pages_) {
    if (!sessions.IsHeld(id)) {
      gone.push_back(id);
    }
  }
  for (const std::string& id : gone) {
    TabGone(id);
  }
  // A page with no window is its session's: it closes with the hold.
  for (const std::string& id : WindowlessAgentPages()) {
    if (!sessions.IsHeld(id)) {
      CloseWindowlessAgentPage(id);
    }
  }
  std::erase_if(last_tab_, [&](const auto& entry) { return !sessions.ClientOf(entry.first); });
  std::erase_if(noted_, [&](const auto& entry) { return !sessions.ClientOf(entry.first); });
}

bool CluAgentController::ActingOn(content::WebContents* contents) const {
  for (const auto& [id, page] : pages_) {
    if (page->web_contents() == contents) {
      return page->acting();
    }
  }
  return false;
}

void CluAgentController::NoteContainerRule(content::WebContents* contents, const GURL& url) {
  for (const auto& [id, page] : pages_) {
    if (page->web_contents() == contents) {
      page->set_refused(base::StrCat(
          {"The user keeps ", TruncateAgentText(url.host(), 253),
           " in a container of its own, and this page is in another, so it did not go there. Open that address by itself, "
           "with open."}));
    }
  }
}

bool CluAgentController::MayStillAnswer(const std::string& session,
                                        const std::string& tab_id,
                                        const std::string& space_id) const {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  std::optional<AgentTabRef> tab = FindAgentTab(&tab_id);
  return SwitchOn() && tab && tab->space.id == space_id && sessions.Holds(session, tab_id) &&
         sessions.Allowed(session, space_id) && AgentsMayUseSpace(space_id);
}

CluAgentController::CluAgentController()
    : server_(base::BindRepeating(
                  [](int id, AgentPeer peer) { CluAgentController::Get().ConnectionOpened(id, peer); }),
              base::BindRepeating(
                  [](int id, std::string line) {
                    CluAgentController& self = CluAgentController::Get();
                    self.HandleLine(id, line, base::BindOnce([](int id, std::string answer) {
                                                CluAgentController::Get().server_.Send(id, std::move(answer));
                                              },
                                              id));
                  }),
              base::BindRepeating([](int id) { CluAgentController::Get().ConnectionClosed(id); })) {
  CluAgentDownloadWatch::SetHandler(
      base::BindRepeating(&CluAgentController::OnHeldDownload, base::Unretained(this)));
  CluAgentSessions::Get().SetAlwaysChanged(
      base::BindRepeating(&CluAgentController::SaveAlways, base::Unretained(this)));
  sessions_changed_ = CluAgentSessions::Get().AddObserver(
      base::BindRepeating(&CluAgentController::PruneSoon, base::Unretained(this)));
}

CluAgentController::~CluAgentController() = default;

// static
CluAgentController& CluAgentController::Get() {
  static base::NoDestructor<CluAgentController> instance;
  return *instance;
}

void CluAgentController::Watch() {
  if (watching_) {
    return;
  }
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings) {
    return;
  }
  watching_ = true;
  settings->AddObserver(this);
  Sync();
}

void CluAgentController::LoadAlways(Profile* profile) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const std::string id = spaces ? spaces->ProfileIdOf(profile) : std::string();
  if (id.empty() || always_profiles_.contains(id)) {
    return;
  }
  std::set<std::string> space_ids;
  for (const SpaceEntry& space : spaces->list().SpacesOf(id)) {
    space_ids.insert(space.id);
  }
  // With no spaces listed yet its rows can't be checked: they stay on disk for the next window.
  if (space_ids.empty()) {
    return;
  }
  always_profiles_.insert(id);
  CluAgentSessions::Get().LoadAlways(profile->GetPrefs()->GetList(kAgentAlwaysAllowedPref), space_ids);
  // Drops rows that were junk or name a space the profile no longer has.
  SaveAlways();
}

void CluAgentController::SaveAlways() {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces) {
    return;
  }
  for (const std::string& id : always_profiles_) {
    Profile* profile = spaces->LoadedProfile(id);
    if (!profile) {
      continue;
    }
    std::set<std::string> space_ids;
    for (const SpaceEntry& space : spaces->list().SpacesOf(id)) {
      space_ids.insert(space.id);
    }
    profile->GetPrefs()->SetList(kAgentAlwaysAllowedPref, CluAgentSessions::Get().AlwaysValue(space_ids));
  }
}

void CluAgentController::OnAppSettingsChanged() {
  Sync();
}

void CluAgentController::Sync() {
  CluAppSettings* settings = CluAppSettings::Get();
  const bool on = settings && settings->GetBool(kAgentControlSettingKey);
  if (on && !server_.running()) {
    server_.Start();
  } else if (!on && server_.running()) {
    server_.Stop();
    for (const auto& [id, client] : clients_) {
      CluAgentSessions::Get().ForgetCaller(client.caller);
      CluAgentSessions::Get().Disconnected(id);
    }
    clients_.clear();
    peers_.clear();
    CluAgentSessions::Get().EndAll();
    Prune();
  }
}

void CluAgentController::HandleLine(int connection, std::string_view line, Reply reply) {
  if (!server_.running()) {
    return;
  }
  std::optional<AgentCall> call = ParseAgentCall(line);
  if (!call) {
    std::move(reply).Run(AgentErrorLine(base::Value(), kParseError, "not a JSON-RPC request"));
    return;
  }
  base::Value id = call->id.Clone();
  if (call->method == "initialize") {
    Client& client = clients_[connection];
    const std::string* raw_name = call->args.FindStringByDottedPath("clientInfo.name");
    std::string name = CleanAgentClientName(raw_name ? *raw_name : std::string());
    TakePeer(connection, client);
    // Only the rio tool, as the socket read its peer, runs one-call commands: rio.cli from any other caller is ignored.
    const auto peer = peers_.find(connection);
    client.cli = peer != peers_.end() && peer->second.rio_tool &&
                 call->args.FindBoolByDottedPath("rio.cli").value_or(false);
    if (!client.name.empty() && name != client.name) {
      // Renamed on its connection: the old name's session ends as if this connection closed.
      CluAgentSessions::Get().Disconnected(connection);
    }
    CluAgentSessions::Get().Connected(connection, name, client.identity, client.cli);
    // The same client initializing again on its connection keeps its caller and icon: no second lookup.
    if (client.caller == 0 || name != client.name) {
      CluAgentSessions::Get().ForgetCaller(client.caller);
      client.name = std::move(name);
      client.caller = ++last_caller_;
      ResolveIcon(connection);
    }
    std::move(reply).Run(AgentResultLine(
        id, base::Value(base::DictValue()
                            .Set("protocolVersion", kVersion)
                            .Set("capabilities", base::DictValue().Set("tools", base::DictValue()))
                            .Set("serverInfo", base::DictValue().Set("name", "Rio").Set("version", "1")))));
    return;
  }
  if (id.is_none()) {
    // A notification (notifications/initialized and the like) gets no answer.
    return;
  }
  if (call->method == "ping") {
    std::move(reply).Run(AgentResultLine(id, base::Value(base::DictValue())));
    return;
  }
  if (call->method == "tools/list") {
    std::move(reply).Run(AgentResultLine(id, base::Value(AgentToolList())));
    return;
  }
  if (!IsAgentTool(call->method)) {
    std::move(reply).Run(AgentErrorLine(id, kMethodNotFound, "no such method"));
    return;
  }
  auto it = clients_.find(connection);
  if (it == clients_.end()) {
    // A caller that never sent initialize is "An agent" from its own process, and its session ends when it closes.
    Client& anonymous = clients_[connection];
    anonymous.name = CleanAgentClientName("");
    TakePeer(connection, anonymous);
    CluAgentSessions::Get().Connected(connection, anonymous.name, anonymous.identity, false);
    it = clients_.find(connection);
  }
  const std::string client = it->second.name;
  const int caller = it->second.caller;
  const std::string session =
      CluAgentSessions::Get().SessionFor(client, it->second.identity, it->second.from, it->second.program,
                                         it->second.verified);
  Call run;
  run.session = session;
  run.caller = caller;
  run.tool = call->method;
  run.args = std::move(call->args);
  run.done = base::BindOnce([](Reply reply, base::Value id,
                               base::Value result) { std::move(reply).Run(AgentResultLine(id, std::move(result))); },
                            std::move(reply), std::move(id));
  RunTool(std::move(run));
}

void CluAgentController::ConnectionOpened(int connection, const AgentPeer& peer) {
  // The app that owns the process as the icon lookup walks it (UI thread, NSRunningApplication), with the code
  // identity the socket read from the connection's audit token.
  Peer found;
  found.app = AgentPeerAppPath(peer.pid, &found.app_id);
  // A connection whose app was verified is never one session with one whose app wasn't, so neither inherits the other's
  // Always allow.
  const std::string owner =
      peer.app ? base::StrCat({found.app.value(), "\nverified:", peer.app->team_id, "/", peer.app->bundle_id})
               : found.app.value();
  found.identity = AgentCallerIdentity(owner, peer.code, peer.process, connection);
  found.from = AgentCallerFrom(found.app.value(), peer.exe.value(), peer.code, base::GetHomeDir().value());
  found.code = peer.code;
  found.program = AgentCallerProgram(found.app.value(), peer.exe.value(), peer.code, peer.process, peer.shell);
  found.verified = peer.app;
  found.rio_tool = peer.rio_tool;
  peers_.insert_or_assign(connection, std::move(found));
}

void CluAgentController::TakePeer(int connection, Client& client) {
  auto peer = peers_.find(connection);
  if (peer == peers_.end()) {
    // The socket never said who it is: this connection is its own identity.
    client.identity = AgentCallerIdentity("", "", "", connection);
    client.app = base::FilePath();
    client.app_id.clear();
    client.from = AgentCallerFrom("", "", "", "");
    client.code.clear();
    client.program.clear();
    client.verified.reset();
    return;
  }
  client.identity = peer->second.identity;
  client.app = peer->second.app;
  client.app_id = peer->second.app_id;
  client.from = peer->second.from;
  client.code = peer->second.code;
  client.program = peer->second.program;
  client.verified = peer->second.verified;
}

void CluAgentController::ResolveIcon(int connection) {
  auto it = clients_.find(connection);
  if (it == clients_.end() || it->second.loading) {
    // Gone, or the lookup in flight looks again for this caller when it lands.
    return;
  }
  Client& client = it->second;
  CluAgentSessions& sessions = CluAgentSessions::Get();
  // A known agent's app icon only when the caller's own app is that agent's app; anyone else wears its own app's.
  const bool known = IsAgentAppFor(client.name, client.app_id, client.code);
  if (const std::string* icon = known ? sessions.CachedAgentIcon(client.name) : nullptr) {
    sessions.SetCallerIcon(client.caller, *icon);
    return;
  }
  client.loading = client.caller;
  ++icon_lookups_;
  // The walk up the peer's parents reads NSRunningApplication, which AppKit updates on this thread, so it stays here;
  // NSWorkspace, drawing and PNG encoding go to the pool.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE, base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&LoadAgentIcon, known ? AgentAppBundleIds(client.name) : std::vector<std::string_view>(),
                     client.app),
      base::BindOnce(
          [](int connection, int caller, std::string name, AgentIcon icon) {
            CluAgentController& controller = CluAgentController::Get();
            CluAgentSessions& sessions = CluAgentSessions::Get();
            if (icon.known) {
              sessions.CacheAgentIcon(name, icon.url);
            }
            auto it = controller.clients_.find(connection);
            if (it == controller.clients_.end() || it->second.loading != caller) {
              // The connection closed while the icon loaded: its rows get it, and nothing more will ask.
              sessions.SetCallerIcon(caller, std::move(icon.url));
              sessions.ForgetCaller(caller);
              return;
            }
            it->second.loading = 0;
            if (it->second.caller != caller) {
              // A new initialize replaced the caller: its rows still get this icon, and the newest
              // caller's is looked up.
              sessions.SetCallerIcon(caller, std::move(icon.url));
              sessions.ForgetCaller(caller);
              controller.ResolveIcon(connection);
              return;
            }
            sessions.SetCallerIcon(caller, std::move(icon.url));
          },
          connection, client.caller, client.name));
}

void CluAgentController::ConnectionClosed(int connection) {
  peers_.erase(connection);
  auto it = clients_.find(connection);
  if (it != clients_.end()) {
    if (it->second.loading && it->second.loading != it->second.caller) {
      // A new initialize waited for the lookup in flight, and nothing on this connection asks again: the newest
      // caller's lookup starts now, and its rows get the icon when it lands.
      it->second.loading = 0;
      ResolveIcon(connection);
    }
    CluAgentSessions::Get().ForgetCaller(it->second.caller);
    clients_.erase(it);
  }
  CluAgentSessions::Get().Disconnected(connection);
  // The rio tool's sessions outlive its one-call connections; one whose agent quit goes now.
  CluAgentSessions::Get().EndExitedCallers(&AgentProcessRunning);
}

void CluAgentController::RunTool(Call call) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  if (const std::string wrong = CheckAgentArgs(call.tool, call.args); !wrong.empty()) {
    std::move(call.done).Run(AgentTextResult(wrong, true));
    return;
  }
  if (call.tool == "spaces") {
    std::string text;
    for (const AgentSpaceRef& space : AgentSpaces()) {
      base::StrAppend(&text, {space.name, "\t", space.id,
                              !AgentsMayUseSpace(space.id)               ? "\tkeeps agents out"
                              : sessions.Allowed(call.session, space.id) ? "\tallowed"
                                                                         : "",
                              "\n"});
    }
    sessions.Log(call.session, call.tool, "", "listed");
    std::move(call.done).Run(AgentTextResult(text.empty() ? "No spaces. Open a Rio window first." : text));
    return;
  }
  if (call.tool == "detach") {
    sessions.Log(call.session, call.tool, "", "detached");
    sessions.End(call.session);
    std::move(call.done).Run(AgentTextResult("Detached"));
    return;
  }
  if (call.tool == "batch") {
    auto batch = std::make_unique<Batch>();
    batch->calls = std::move(*call.args.FindList("calls"));
    batch->go_on = call.args.FindBool("go_on").value_or(false);
    batch->stops = sessions.StopsOf(call.session);
    batch->call = std::move(call);
    RunBatch(std::move(batch));
    return;
  }
  const std::string* key = call.args.FindString("space");
  if (call.tool == "find_tabs" && !key) {
    // Only where the session is in already: a search never asks for every space at once.
    std::vector<AgentSpaceRef> spaces;
    for (const AgentSpaceRef& space : AgentSpaces()) {
      if (sessions.Allowed(call.session, space.id) && AgentsMayUseSpace(space.id)) {
        spaces.push_back(space);
      }
    }
    if (spaces.empty()) {
      std::move(call.done).Run(AgentTextResult("This session may use no space yet. Name one with space, or attach.", true));
      return;
    }
    sessions.Log(call.session, call.tool, "", "listed");
    std::move(call.done).Run(AgentTextResult(AgentFindTabsText(spaces, *call.args.FindString("query"))));
    return;
  }
  if (call.tool == "attach" || call.tool == "tabs" || call.tool == "open" || call.tool == "folder" ||
      call.tool == "find_tabs" || call.tool == "history") {
    std::optional<AgentSpaceRef> space;
    if (key) {
      space = FindAgentSpace(*key);
    } else if (std::vector<CluWindowState*> windows = AgentWindows(); !windows.empty()) {
      space = AgentSpaceOfWindow(windows.front());
    }
    if (!space) {
      std::move(call.done).Run(
          AgentTextResult(key ? "No space by that name. spaces lists them." : "No Rio window is open", true));
      return;
    }
    if (call.tool == "history") {
      CluAppSettings* settings = CluAppSettings::Get();
      if (!settings || !settings->GetBool(kBetaAgentHistoryKey)) {
        std::move(call.done).Run(AgentTextResult(
            "Agents can't read history. Only the user can turn that on, in Rio's settings under AI.", true));
        return;
      }
      // The space's own switch answers in AskSpace.
      if (AgentsMayUseSpace(space->id) && !AgentsMayReadHistoryOf(space->profile)) {
        sessions.Log(call.session, call.tool, space->name, "refused: a space of the profile keeps agents out");
        std::move(call.done).Run(AgentTextResult(kHistoryKept, true));
        return;
      }
      AskSpace(std::move(call), {space->profile, AgentHistorySpace(space->id), space->name},
               base::BindOnce(&CluAgentController::OnHistory, base::Unretained(this), *space));
      return;
    }
    GURL url;
    if (call.tool == "open") {
      const std::string& raw = *call.args.FindString("url");
      url = GURL(raw);
      if (raw.size() > 8192 || !url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
        std::move(call.done).Run(AgentTextResult("Rio opens only http and https URLs", true));
        return;
      }
    }
    AskSpace(std::move(call), *space,
             base::BindOnce(&CluAgentController::OnSpaceTool, base::Unretained(this), *space, url));
    return;
  }
  // A tab: the one named, else the one this session used last, else the active one.
  const std::string* tab_id = call.args.FindString("tab");
  if (!tab_id) {
    auto last = last_tab_.find(call.session);
    if (last != last_tab_.end() && sessions.Holds(call.session, last->second)) {
      tab_id = &last->second;
    }
  }
  std::optional<AgentTabRef> tab = FindAgentTab(tab_id);
  // A page with no window is its session's alone.
  if (!tab || (!tab->window && IsWindowlessAgentPage(tab->id) && !sessions.Holds(call.session, tab->id))) {
    std::move(call.done).Run(AgentTextResult("No such tab. tabs and find_tabs list them; Rio's own pages are out of reach.", true));
    return;
  }
  call.tab_id = tab->id;
  AskSpace(std::move(call), tab->space, base::BindOnce(&CluAgentController::OnTab, base::Unretained(this)));
}

void CluAgentController::AskSpace(Call call, const AgentSpaceRef& space, base::OnceCallback<void(Call)> next) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  // A history request is about the space it names.
  std::string plain = space.id;
  if (plain.starts_with(kAgentHistoryPrefix)) {
    plain.erase(0, std::string_view(kAgentHistoryPrefix).size());
  }
  if (!AgentsMayUseSpace(plain)) {
    sessions.Log(call.session, call.tool, space.name, "refused: the space keeps agents out");
    std::move(call.done).Run(AgentTextResult(
        base::StrCat({space.name, " keeps agents out. Only the user can change that, in the space's settings."}), true));
    return;
  }
  call.space_id = space.id;
  const std::string session = call.session;
  const int caller = call.caller;
  sessions.RequestSpace(
      session, space.id, space.name,
      base::BindOnce(
          [](std::string name, base::OnceCallback<void(Call)> next, Call call, bool allowed) {
            if (!allowed) {
              std::move(call.done).Run(AgentTextResult(base::StrCat({name, " was not allowed"}), true));
              return;
            }
            std::move(next).Run(std::move(call));
          },
          space.name, std::move(next), std::move(call)),
      caller);
}

void CluAgentController::RunBatch(std::unique_ptr<Batch> batch) {
  const CluAgentSessions& sessions = CluAgentSessions::Get();
  // What the user stopped goes no further, whatever go_on says and even when they allow the space again.
  const bool stopped = sessions.StopsOf(batch->call.session) != batch->stops;
  const bool ended = stopped || !sessions.ClientOf(batch->call.session);
  if (batch->next >= batch->calls.size() || ended || (batch->failed && !batch->go_on)) {
    if (batch->next < batch->calls.size()) {
      batch->failed = true;
      batch->content.Append(base::DictValue().Set("type", "text").Set(
          "text", base::StrCat({stopped ? "Stopped by the user. " : ended ? "The session ended. " : "Stopped there. ",
                                base::NumberToString(batch->calls.size() - batch->next), " calls did not run."})));
    }
    std::move(batch->call.done)
        .Run(base::Value(
            base::DictValue().Set("content", std::move(batch->content)).Set("isError", batch->failed)));
    return;
  }
  base::DictValue& one = batch->calls[batch->next++].GetDict();
  Call call;
  call.session = batch->call.session;
  call.caller = batch->call.caller;
  call.tool = *one.FindString("tool");
  call.batched = true;
  if (base::DictValue* args = one.FindDict("arguments")) {
    call.args = std::move(*args);
  }
  batch->content.Append(base::DictValue().Set("type", "text").Set(
      "text", base::StrCat({base::NumberToString(batch->next), ". ", TruncateAgentText(call.tool, 64)})));
  const bool nested = call.tool == "batch";
  // The next call starts in its own task, so a batch of quick ones never nests twenty deep.
  call.done = base::BindOnce(
      [](std::unique_ptr<Batch> batch, base::Value result) {
        batch->failed |= IsAgentError(result);
        if (base::ListValue* content = result.is_dict() ? result.GetDict().FindList("content") : nullptr) {
          for (base::Value& part : *content) {
            batch->content.Append(std::move(part));
          }
        }
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(&CluAgentController::RunBatch, base::Unretained(&CluAgentController::Get()),
                                      std::move(batch)));
      },
      std::move(batch));
  if (nested) {
    std::move(call.done).Run(AgentTextResult("A batch holds no batch", true));
    return;
  }
  // Each call is checked as if it came alone: its arguments, its space, its page and its pause card.
  RunTool(std::move(call));
}

void CluAgentController::OnSpaceTool(AgentSpaceRef space, GURL url, Call call) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  // The sheet may have waited: the space's profile could have closed.
  std::optional<AgentSpaceRef> now = FindAgentSpace(space.id);
  if (!now) {
    std::move(call.done).Run(AgentTextResult("That space is gone", true));
    return;
  }
  space = *now;
  if (call.tool == "attach") {
    std::move(call.done).Run(AgentTextResult(base::StrCat({"Attached to ", space.name, "\n", AgentTabsText(space)})));
    return;
  }
  if (call.tool == "tabs") {
    sessions.Log(call.session, call.tool, space.name, "listed");
    std::move(call.done).Run(AgentTextResult(AgentTabsText(space)));
    return;
  }
  if (call.tool == "find_tabs") {
    sessions.Log(call.session, call.tool, space.name, "listed");
    std::move(call.done).Run(AgentTextResult(AgentFindTabsText({space}, *call.args.FindString("query"))));
    return;
  }
  if (call.tool == "folder") {
    const AgentText done = AgentFolder(space, call.args);
    sessions.Log(call.session, call.tool, space.name, done.has_value() ? *done : done.error());
    std::move(call.done).Run(AgentTextResult(done.has_value() ? *done : done.error(), !done.has_value()));
    return;
  }
  Open(space, url, std::move(call));
}

void CluAgentController::Open(const AgentSpaceRef& space, const GURL& url, Call call) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  const bool empty = call.args.FindBool("empty").value_or(false);
  if (empty || call.args.FindBool("windowless").value_or(false)) {
    call.tab_id = OpenWindowlessAgentPage(space, url, empty);
    std::optional<AgentTabRef> tab = FindAgentTab(&call.tab_id);
    if (!tab) {
      std::move(call.done).Run(AgentTextResult("The page did not open", true));
      return;
    }
    CluAgentPage& page = HoldTab(call, tab->contents);
    Working(call);
    page.NoteAct();
    sessions.Log(call.session, "open", url.spec(), empty ? "opened with no data" : "opened without a window");
    ShareWithDialog(call, page);
    AnswerLoaded(std::move(call), empty ? "Opened without a window and with no data" : "Opened without a window",
                 base::TimeTicks::Now() + kOpenWait);
    return;
  }
  CluWindowState* window = AgentWindowFor(space);
  if (!window) {
    std::move(call.done).Run(AgentTextResult("No Rio window is open", true));
    return;
  }
  if (call.args.FindBool("peek").value_or(false)) {
    if (window->space_id() != space.id) {
      std::move(call.done).Run(
          AgentTextResult(base::StrCat({"No window shows ", space.name, ". Open it without peek."}), true));
      return;
    }
    window->multitask().peek().Open(window->ActiveRowId(), url, content::Referrer());
    if (window->multitask().has_peek() && window->multitask().peek().page()) {
      // No session holds a Peek, so a download from it is refused.
      CluAgentDownloadWatch::Note(window->multitask().peek().page(), std::string());
    }
    sessions.Log(call.session, "open", url.spec(), "in Peek");
    std::move(call.done).Run(AgentTextResult("Opened in Peek"));
    return;
  }
  // Behind what the user looks at, unless they asked to see it.
  const bool show = call.args.FindBool("show").value_or(false);
  base::expected<std::string, std::string> row = window->CreateRow(url, space.id, show);
  if (row.has_value() && !show && !window->LoadRowInBackground(*row)) {
    row = base::unexpected(std::string("The tab did not load"));
  }
  std::optional<AgentTabRef> tab = row.has_value() ? FindAgentTab(&*row) : std::nullopt;
  if (!row.has_value() || !tab || !tab->contents) {
    const std::string why = row.has_value() ? "The tab did not load" : row.error();
    sessions.Log(call.session, "open", url.spec(), why);
    std::move(call.done).Run(AgentTextResult(why, true));
    return;
  }
  call.tab_id = *row;
  CluAgentPage& page = HoldTab(call, tab->contents);
  Working(call);
  page.NoteAct();
  sessions.Log(call.session, "open", url.spec(), show ? "opened" : "opened in the background");
  ShareWithDialog(call, page);
  AnswerLoaded(std::move(call), "Opened", base::TimeTicks::Now() + kOpenWait);
}

void CluAgentController::Working(Call& call) {
  const std::string_view doing = AgentToolDoing(call.tool);
  if (doing.empty()) {
    return;
  }
  const int number =
      CluAgentSessions::Get().SetWorking(call.session, call.tab_id, std::string(doing), call.caller);
  call.done = base::BindOnce(
      [](std::string session, int number, Done done, base::Value result) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
            FROM_HERE,
            base::BindOnce([](std::string session,
                              int number) { CluAgentSessions::Get().ClearWorking(session, number); },
                           std::move(session), number),
            kWorkingLinger);
        std::move(done).Run(std::move(result));
      },
      call.session, number, std::move(call.done));
}

void CluAgentController::OnTab(Call call) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  std::optional<AgentTabRef> tab = FindAgentTab(&call.tab_id);
  if (!tab || tab->space.id != call.space_id) {
    std::move(call.done).Run(AgentTextResult(tab ? "That tab moved to another space" : "That tab closed", true));
    return;
  }
  // A picture of the page as it stands touches nothing; one of a ref scrolls to it.
  const bool looks_only = call.tool == "screenshot" && !call.args.FindString("ref") &&
                          !call.args.FindBool("full").value_or(false);
  if (!looks_only && sessions.PauseWaiting(call.tab_id)) {
    // The card names an element of the page as it is now: no new snapshot or action until the user answers.
    sessions.Log(call.session, call.tool, call.tab_id, "refused: waiting for you");
    std::move(call.done).Run(AgentTextResult(
        "Rio is waiting for the user to answer a paused action on this tab. Try again after.", true));
    return;
  }
  if (call.tool == "move") {
    const std::string* key = call.args.FindString("space");
    std::optional<AgentSpaceRef> to = key ? FindAgentSpace(*key) : tab->space;
    if (!to) {
      std::move(call.done).Run(AgentTextResult("No space by that name. spaces lists them.", true));
      return;
    }
    // The other space is asked for like the tab's own.
    AskSpace(std::move(call), *to, base::BindOnce(&CluAgentController::OnMove, base::Unretained(this), *to));
    return;
  }
  if (IsRowTool(call.tool)) {
    AgentText done = call.tool == "pin"    ? AgentPinTab(*tab, call.args.FindBool("pinned").value_or(true))
                     : call.tool == "rename" ? AgentRenameTab(*tab, *call.args.FindString("name"))
                                             : AgentCloseTab(*tab);
    sessions.Log(call.session, call.tool, call.tab_id, done.has_value() ? *done : done.error());
    std::move(call.done).Run(AgentTextResult(done.has_value() ? *done : done.error(), !done.has_value()));
    return;
  }
  if (!tab->contents && LoadsTab(call.tool) && tab->window && tab->window->LoadRowInBackground(call.tab_id)) {
    tab = FindAgentTab(&call.tab_id);
    if (tab && tab->contents && call.tool == "reload") {
      CluAgentPage& page = HoldTab(call, tab->contents);
      Working(call);
      page.NoteAct();
      sessions.Log(call.session, call.tool, call.tab_id, "loaded");
      ShareWithDialog(call, page);
      AnswerLoaded(std::move(call), "Loaded", base::TimeTicks::Now() + kOpenWait);
      return;
    }
  }
  if (!tab || !tab->contents ||
      (!LoadsTab(call.tool) && !tab->contents->GetPrimaryMainFrame()->IsRenderFrameLive())) {
    // Reading or capturing a tab that is asleep would wake it, and the user never asked for that.
    std::move(call.done).Run(
        AgentTextResult("That tab is not loaded. reload loads it behind what the user looks at.", true));
    return;
  }
  CluAgentPage& page = HoldTab(call, tab->contents);
  Working(call);
  OnPage(std::move(call), page);
}

void CluAgentController::OnMove(AgentSpaceRef to, Call call) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  std::optional<AgentTabRef> tab = FindAgentTab(&call.tab_id);
  // The tab's own space was allowed before the other one was asked for: still, both must be now.
  if (!tab || !sessions.Allowed(call.session, tab->space.id)) {
    std::move(call.done).Run(AgentTextResult(tab ? "Stopped by the user" : "That tab closed", true));
    return;
  }
  const AgentText done = AgentMoveTab(*tab, to, call.args);
  if (done.has_value() && tab->space.id != to.id) {
    // Held for the space it left: the next call holds it for the new one.
    sessions.Release(call.tab_id);
  }
  sessions.Log(call.session, call.tool, call.tab_id, done.has_value() ? *done : done.error());
  std::move(call.done).Run(AgentTextResult(done.has_value() ? *done : done.error(), !done.has_value()));
}

void CluAgentController::OnHistory(AgentSpaceRef space, Call call) {
  std::optional<AgentSpaceRef> now = FindAgentSpace(space.id);
  if (now && !AgentsMayReadHistoryOf(now->profile)) {
    std::move(call.done).Run(AgentTextResult(kHistoryKept, true));
    return;
  }
  history::HistoryService* history =
      now ? HistoryServiceFactory::GetForProfile(now->profile, ServiceAccessType::EXPLICIT_ACCESS) : nullptr;
  if (!history) {
    std::move(call.done).Run(AgentTextResult("That profile has no history", true));
    return;
  }
  Working(call);
  const std::string* query = call.args.FindString("query");
  history::QueryOptions options;
  options.SetRecentDayRange(std::clamp(static_cast<int>(call.args.FindDouble("days").value_or(30)), 1, 3650));
  options.max_count = std::clamp(static_cast<int>(call.args.FindDouble("limit").value_or(50)), 1, 200);
  options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
  history->QueryHistory(
      base::UTF8ToUTF16(TruncateAgentText(query ? *query : std::string(), 400)), options,
      base::BindOnce(
          [](std::string space_id, Call call, history::QueryResults results) {
            CluAgentSessions& sessions = CluAgentSessions::Get();
            CluAppSettings* settings = CluAppSettings::Get();
            if (!SwitchOn() || !settings || !settings->GetBool(kBetaAgentHistoryKey) ||
                !sessions.Allowed(call.session, AgentHistorySpace(space_id))) {
              std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
              return;
            }
            // A space of the profile closed to agents while the query ran, or it is gone.
            const std::optional<AgentSpaceRef> now = FindAgentSpace(space_id);
            if (!now || !AgentsMayReadHistoryOf(now->profile)) {
              std::move(call.done).Run(AgentTextResult(kHistoryKept, true));
              return;
            }
            std::string text;
            for (const history::URLResult& row : results) {
              if (!row.url().SchemeIsHTTPOrHTTPS()) {
                continue;
              }
              base::StrAppend(&text, {WhenOf(row.visit_time()), "  ",
                                      TruncateAgentText(base::UTF16ToUTF8(row.title()), 160), "  ",
                                      AgentUrlText(row.url()), "\n"});
            }
            sessions.Log(call.session, "history", "", "read");
            std::move(call.done).Run(AgentTextResult(text.empty() ? "Nothing in the history matches" : text));
          },
          space.id, std::move(call)),
      &history_tracker_);
}

}  // namespace clu
