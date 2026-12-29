// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_sessions.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"

namespace clu {
namespace {

std::string NewId() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

double Ms(base::Time t) {
  return t.InMillisecondsFSinceUnixEpoch();
}

void Answer(std::vector<CluAgentSessions::Decision> waiting, bool allowed) {
  for (CluAgentSessions::Decision& done : waiting) {
    std::move(done).Run(allowed);
  }
}

// The space a request's space_id is about: itself, or the one a history request came with.
std::string SpaceOf(const std::string& space_id) {
  constexpr std::string_view prefix = kAgentHistoryPrefix;
  return space_id.starts_with(prefix) ? space_id.substr(prefix.size()) : space_id;
}

bool IsHistory(const std::string& space_id) {
  return space_id.starts_with(kAgentHistoryPrefix);
}

}  // namespace

std::string AgentHistorySpace(const std::string& space_id) {
  return base::StrCat({kAgentHistoryPrefix, space_id});
}

AgentStateSnapshot::AgentStateSnapshot() : value(CluAgentSessions::DefaultStateValue()) {}
AgentStateSnapshot::AgentStateSnapshot(base::DictValue value) : value(std::move(value)) {}
AgentStateSnapshot::AgentStateSnapshot(const AgentStateSnapshot& other) : value(other.value.Clone()) {}
AgentStateSnapshot& AgentStateSnapshot::operator=(const AgentStateSnapshot& other) {
  value = other.value.Clone();
  return *this;
}
AgentStateSnapshot::~AgentStateSnapshot() = default;

CluAgentSessions::Session::Session() = default;
CluAgentSessions::Session::Session(Session&&) = default;
CluAgentSessions::Session& CluAgentSessions::Session::operator=(Session&&) = default;
CluAgentSessions::Session::~Session() = default;
CluAgentSessions::Request::Request() = default;
CluAgentSessions::Request::Request(Request&&) = default;
CluAgentSessions::Request& CluAgentSessions::Request::operator=(Request&&) = default;
CluAgentSessions::Request::~Request() = default;
CluAgentSessions::HoldRow::HoldRow() = default;
CluAgentSessions::HoldRow::HoldRow(HoldRow&&) = default;
CluAgentSessions::HoldRow& CluAgentSessions::HoldRow::operator=(HoldRow&&) = default;
CluAgentSessions::HoldRow::~HoldRow() = default;

CluAgentSessions::CluAgentSessions() = default;
CluAgentSessions::~CluAgentSessions() = default;

// static
CluAgentSessions& CluAgentSessions::Get() {
  static base::NoDestructor<CluAgentSessions> instance;
  return *instance;
}

base::CallbackListSubscription CluAgentSessions::AddObserver(base::RepeatingClosure changed) {
  return observers_.Add(std::move(changed));
}

void CluAgentSessions::Changed() {
  observers_.Notify();
}

base::DictValue CluAgentSessions::StateValue() const {
  return Scoped(nullptr, nullptr);
}

base::DictValue CluAgentSessions::StateValue(const std::set<std::string>& spaces,
                                             const std::set<std::string>& asks) const {
  return Scoped(&spaces, &asks);
}

// static
base::DictValue CluAgentSessions::DefaultStateValue() {
  return base::DictValue()
      .Set("request", base::Value())
      .Set("holds", base::DictValue())
      .Set("working", base::ListValue())
      .Set("sessions", base::ListValue())
      .Set("alwaysAllowed", base::ListValue());
}

base::DictValue CluAgentSessions::Scoped(const std::set<std::string>* spaces, const std::set<std::string>* asks) const {
  base::Value request;
  for (const Request& r : requests_) {
    if (asks && !asks->contains(SpaceOf(r.space_id))) {
      continue;
    }
    const Session* session = Find(r.session_id);
    const std::string client = session ? session->client : std::string();
    // Another program was allowed under this name before: the sheet says this one is new. Another run of the same
    // program is not new.
    const bool new_caller = session && std::ranges::any_of(sessions_, [&](const Session& other) {
                              return other.granted && other.client == client && !SameProgram(other, *session);
                            });
    base::DictValue dict = base::DictValue()
                               .Set("id", r.id)
                               .Set("client", client)
                               .Set("from", session ? session->from : std::string())
                               .Set("newCaller", new_caller)
                               .Set("kind", IsHistory(r.space_id) ? "history" : "space")
                               .Set("spaceId", SpaceOf(r.space_id))
                               .Set("spaceName", r.space_name);
    if (!r.icon.empty()) {
      dict.Set("icon", r.icon);
    }
    if (session && session->app && !IsHistory(r.space_id)) {
      dict.Set("alwaysApp", session->app->name);
    }
    request = base::Value(std::move(dict));
    break;
  }
  base::DictValue holds;
  for (const auto& [tab_id, hold] : holds_) {
    const std::string* client = ClientOf(hold.session_id);
    if (!client || (spaces && !spaces->contains(hold.space_id))) {
      continue;
    }
    base::Value paused;
    base::Value pause_id;
    base::Value action;
    base::Value target;
    if (hold.paused != AgentPause::kNone) {
      paused = base::Value(AgentPauseName(hold.paused));
      pause_id = base::Value(hold.pause_id);
      action = base::Value(hold.action);
      target = base::Value(hold.target);
    }
    base::DictValue row = base::DictValue()
                              .Set("client", *client)
                              .Set("paused", std::move(paused))
                              .Set("pauseId", std::move(pause_id))
                              .Set("action", std::move(action))
                              .Set("target", std::move(target));
    if (!hold.icon.empty()) {
      row.Set("icon", hold.icon);
    }
    holds.Set(tab_id, std::move(row));
  }
  // What each agent is doing now, or waiting for the user to do. A session shows in the windows of its spaces' profile.
  base::ListValue working;
  for (const Session& session : sessions_) {
    auto row = working_.find(session.id);
    if (session.ended_at || row == working_.end() ||
        (spaces &&
         std::ranges::none_of(session.asked, [&](const std::string& id) { return spaces->contains(SpaceOf(id)); }))) {
      continue;
    }
    auto hold = holds_.find(row->second.tab_id);
    base::DictValue dict =
        base::DictValue()
            .Set("sessionId", session.id)
            .Set("client", session.client)
            .Set("tabId", row->second.tab_id.empty() ? base::Value() : base::Value(row->second.tab_id))
            .Set("text", row->second.text)
            .Set("paused", hold != holds_.end() && hold->second.paused != AgentPause::kNone);
    if (!row->second.icon.empty()) {
      dict.Set("icon", row->second.icon);
    }
    working.Append(std::move(dict));
  }
  base::ListValue sessions;
  for (auto it = sessions_.rbegin(); it != sessions_.rend(); ++it) {
    if (spaces && !it->asked.empty() &&
        std::ranges::none_of(it->asked, [&](const std::string& id) { return spaces->contains(SpaceOf(id)); })) {
      continue;
    }
    base::ListValue log;
    for (const Entry& e : it->log) {
      log.Append(base::DictValue()
                     .Set("at", Ms(e.at))
                     .Set("action", e.action)
                     .Set("target", e.target)
                     .Set("outcome", e.outcome));
    }
    base::ListValue uses;
    for (const std::string& id : it->spaces) {
      if (!it->ended_at && !IsHistory(id) && (!spaces || spaces->contains(id))) {
        uses.Append(id);
      }
    }
    sessions.Append(base::DictValue()
                        .Set("id", it->id)
                        .Set("spaces", std::move(uses))
                        .Set("client", it->client)
                        .Set("startedAt", Ms(it->started_at))
                        .Set("endedAt", it->ended_at ? base::Value(Ms(*it->ended_at)) : base::Value())
                        .Set("log", std::move(log)));
  }
  return base::DictValue()
      .Set("request", std::move(request))
      .Set("holds", std::move(holds))
      .Set("working", std::move(working))
      .Set("sessions", std::move(sessions))
      .Set("alwaysAllowed", AlwaysRows(spaces));
}

base::ListValue CluAgentSessions::AlwaysRows(const std::set<std::string>* spaces) const {
  base::ListValue rows;
  for (const auto& [key, name] : always_) {
    const auto& [team_id, bundle_id, space_id] = key;
    if (!spaces || spaces->contains(space_id)) {
      rows.Append(base::DictValue()
                      .Set("teamId", team_id)
                      .Set("bundleId", bundle_id)
                      .Set("name", name)
                      .Set("spaceId", space_id));
    }
  }
  return rows;
}

base::ListValue CluAgentSessions::AlwaysValue(const std::set<std::string>& spaces) const {
  return AlwaysRows(&spaces);
}

void CluAgentSessions::LoadAlways(const base::ListValue& rows, const std::set<std::string>& spaces) {
  bool added = false;
  for (const base::Value& row : rows) {
    const base::DictValue* dict = row.GetIfDict();
    const std::string* space_id = dict ? dict->FindString("spaceId") : nullptr;
    const std::optional<AgentVerifiedApp> app = dict ? AgentAlwaysAppFrom(*dict) : std::nullopt;
    if (!app || !space_id || !spaces.contains(*space_id) || always_.size() >= kAgentMaxAlwaysAllowed) {
      continue;
    }
    added |= always_.insert_or_assign(KeyOf(*app, *space_id), app->name).second;
  }
  if (added) {
    Changed();
  }
}

void CluAgentSessions::SetAlwaysChanged(base::RepeatingClosure changed) {
  always_changed_ = std::move(changed);
}

// static
CluAgentSessions::AlwaysKey CluAgentSessions::KeyOf(const AgentVerifiedApp& app, const std::string& space_id) {
  return std::make_tuple(app.team_id, app.bundle_id, space_id);
}

bool CluAgentSessions::AlwaysAllowed(const Session& session, const std::string& space_id) const {
  if (!session.app) {
    return false;
  }
  const AlwaysKey key = KeyOf(*session.app, space_id);
  return always_.contains(key) && !always_stopped_.contains(key);
}

void CluAgentSessions::SetCallerIcon(int caller, std::string icon) {
  if (caller <= 0) {
    return;
  }
  bool changed = false;
  for (Request& r : requests_) {
    if (r.caller == caller && r.icon != icon) {
      r.icon = icon;
      changed = true;
    }
  }
  for (auto& [tab_id, hold] : holds_) {
    if (hold.caller == caller && hold.icon != icon) {
      hold.icon = icon;
      changed = true;
    }
  }
  for (auto& [session_id, row] : working_) {
    if (row.caller == caller && row.icon != icon) {
      row.icon = icon;
      changed = true;
    }
  }
  caller_icons_.insert_or_assign(caller, std::move(icon));
  if (changed) {
    Changed();
  }
}

void CluAgentSessions::ForgetCaller(int caller) {
  caller_icons_.erase(caller);
}

std::string CluAgentSessions::CallerIcon(int caller) const {
  auto it = caller_icons_.find(caller);
  return it != caller_icons_.end() ? it->second : std::string();
}

void CluAgentSessions::CacheAgentIcon(const std::string& client, std::string icon) {
  if (icon.empty() || AgentAppBundleIds(client).empty()) {
    return;
  }
  if (!known_icons_.contains(client)) {
    if (known_icons_.size() >= kAgentMaxIcons) {
      known_icons_.erase(known_order_.front());
      known_order_.pop_front();
    }
    known_order_.push_back(client);
  }
  known_icons_.insert_or_assign(client, std::move(icon));
}

const std::string* CluAgentSessions::CachedAgentIcon(const std::string& client) const {
  auto it = known_icons_.find(client);
  return it != known_icons_.end() ? &it->second : nullptr;
}

CluAgentSessions::Session* CluAgentSessions::Find(const std::string& session_id) {
  for (Session& s : sessions_) {
    if (s.id == session_id && !s.ended_at) {
      return &s;
    }
  }
  return nullptr;
}

const CluAgentSessions::Session* CluAgentSessions::Find(const std::string& session_id) const {
  for (const Session& s : sessions_) {
    if (s.id == session_id && !s.ended_at) {
      return &s;
    }
  }
  return nullptr;
}

const std::string& CluAgentSessions::SessionFor(const std::string& client,
                                                const std::string& identity,
                                                const std::string& from,
                                                const std::string& program,
                                                const std::optional<AgentVerifiedApp>& app) {
  for (Session& s : sessions_) {
    if (s.client == client && s.identity == identity && !s.ended_at) {
      return s.id;
    }
  }
  if (sessions_.size() >= kAgentMaxSessions) {
    auto oldest = std::ranges::find_if(sessions_, [](const Session& s) { return s.ended_at.has_value(); });
    if (oldest != sessions_.end()) {
      sessions_.erase(oldest);
    }
  }
  Session session;
  session.id = NewId();
  session.client = client;
  session.identity = identity;
  session.from = TruncateAgentText(from, 300);
  session.program = program;
  session.app = app;
  session.started_at = base::Time::Now();
  sessions_.push_back(std::move(session));
  Changed();
  return sessions_.back().id;
}

int CluAgentSessions::StopsOf(const std::string& session_id) const {
  for (const Session& s : sessions_) {
    if (s.id == session_id) {
      return s.stops;
    }
  }
  return 0;
}

const std::string* CluAgentSessions::ClientOf(const std::string& session_id) const {
  const Session* s = Find(session_id);
  return s ? &s->client : nullptr;
}

void CluAgentSessions::End(const std::string& session_id) {
  Session* s = Find(session_id);
  if (!s) {
    return;
  }
  s->ended_at = base::Time::Now();
  s->spaces.clear();
  working_.erase(session_id);
  std::vector<Decision> refused;
  for (auto it = requests_.begin(); it != requests_.end();) {
    if (it->session_id == session_id) {
      std::ranges::move(it->waiting, std::back_inserter(refused));
      it = requests_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto it = holds_.begin(); it != holds_.end();) {
    if (it->second.session_id == session_id) {
      if (it->second.resume) {
        refused.push_back(std::move(it->second.resume));
      }
      it = holds_.erase(it);
    } else {
      ++it;
    }
  }
  Changed();
  Answer(std::move(refused), false);
}

void CluAgentSessions::EndClient(const std::string& client, const std::string& identity) {
  for (const Session& s : sessions_) {
    if (s.client == client && s.identity == identity && !s.ended_at) {
      End(std::string(s.id));
      return;
    }
  }
}

void CluAgentSessions::Connected(int connection, const std::string& client, const std::string& identity, bool cli) {
  connections_.insert_or_assign(connection, Link{client, identity, cli});
}

void CluAgentSessions::Disconnected(int connection) {
  auto it = connections_.find(connection);
  if (it == connections_.end()) {
    return;
  }
  const Link gone = std::move(it->second);
  connections_.erase(it);
  // The rio tool's session outlives its one-call connections while the process it relays for runs
  // (EndExitedCallers); with no such process (its caller unknown) it ends with its last connection like any other.
  if (gone.cli && !AgentIdentityProcess(gone.identity).empty()) {
    return;
  }
  for (const auto& [id, link] : connections_) {
    if (link.client == gone.client && link.identity == gone.identity && link.cli == gone.cli) {
      return;
    }
  }
  EndClient(gone.client, gone.identity);
}

void CluAgentSessions::EndExitedCallers(base::FunctionRef<bool(std::string_view process)> running) {
  std::vector<std::string> gone;
  for (const Session& s : sessions_) {
    const std::string process = AgentIdentityProcess(s.identity);
    if (s.ended_at || process.empty() || std::ranges::any_of(connections_, [&](const auto& entry) {
          return entry.second.client == s.client && entry.second.identity == s.identity;
        })) {
      continue;
    }
    if (!running(process)) {
      gone.push_back(s.id);
    }
  }
  for (const std::string& id : gone) {
    End(id);
  }
}

void CluAgentSessions::EndAll() {
  remembered_.clear();
  std::vector<std::string> ids;
  for (const Session& s : sessions_) {
    if (!s.ended_at) {
      ids.push_back(s.id);
    }
  }
  for (const std::string& id : ids) {
    End(id);
  }
}

bool CluAgentSessions::Remembered(const Session& session, const std::string& space_id) const {
  return !session.program.empty() && remembered_.contains(std::make_tuple(session.client, session.program, space_id));
}

// static
bool CluAgentSessions::SameProgram(const Session& a, const Session& b) {
  if (!a.program.empty() && !b.program.empty()) {
    return a.program == b.program;
  }
  return a.identity == b.identity;
}

bool CluAgentSessions::Allowed(const std::string& session_id, const std::string& space_id) const {
  const Session* s = Find(session_id);
  return s && (s->spaces.contains(space_id) || Remembered(*s, space_id) || AlwaysAllowed(*s, space_id));
}

void CluAgentSessions::RequestSpace(const std::string& session_id,
                                    const std::string& space_id,
                                    const std::string& space_name,
                                    Decision done,
                                    int caller) {
  Session* session = Find(session_id);
  if (!session) {
    std::move(done).Run(false);
    return;
  }
  session->asked.insert(space_id);
  if (session->spaces.contains(space_id)) {
    std::move(done).Run(true);
    return;
  }
  // The user allowed this agent from this program the space earlier in the run, or always allows its app: no sheet.
  if (Remembered(*session, space_id) || AlwaysAllowed(*session, space_id)) {
    session->spaces.insert(space_id);
    session->granted = true;
    Log(session_id, "attach", space_name, "allowed before");
    std::move(done).Run(true);
    return;
  }
  // Don't Allow lasts for the session only: its loop is refused quietly, and its next run asks again.
  if (session->refused.contains(space_id)) {
    std::move(done).Run(false);
    return;
  }
  for (Request& r : requests_) {
    if (r.session_id == session_id && r.space_id == space_id) {
      r.waiting.push_back(std::move(done));
      return;
    }
  }
  Request request;
  request.id = NewId();
  request.session_id = session_id;
  request.space_id = space_id;
  request.space_name = space_name;
  request.waiting.push_back(std::move(done));
  request.caller = caller;
  request.icon = CallerIcon(caller);
  requests_.push_back(std::move(request));
  Changed();
}

bool CluAgentSessions::Decide(const std::string& request_id, bool allow, bool always) {
  auto it = std::ranges::find_if(requests_, [&](const Request& r) { return r.id == request_id; });
  if (it == requests_.end()) {
    return false;
  }
  const Session* asking = Find(it->session_id);
  // The sheet offers Always allow only for a verified app, and the browser holds to that whatever the page sends.
  if (always && (!allow || !asking || !asking->app || IsHistory(it->space_id))) {
    return false;
  }
  const std::optional<AgentVerifiedApp> always_app = always ? asking->app : std::nullopt;
  const std::string client = asking ? asking->client : std::string();
  const std::string program = asking ? asking->program : std::string();
  const std::string space_id = it->space_id;
  // The request, and the same agent's other runs from that program waiting on this space: one answer for all of them.
  std::vector<Request> answered;
  answered.push_back(std::move(*it));
  requests_.erase(it);
  for (auto r = requests_.begin(); r != requests_.end();) {
    const Session* other = Find(r->session_id);
    const bool same_agent = other && !program.empty() && other->client == client && other->program == program;
    const bool same_app =
        other && always_app && other->app && KeyOf(*other->app, space_id) == KeyOf(*always_app, space_id);
    if (r->space_id != space_id || (!same_agent && !same_app)) {
      ++r;
      continue;
    }
    answered.push_back(std::move(*r));
    r = requests_.erase(r);
  }
  // Allow is remembered for the agent and its program until Rio quits; Don't Allow for each session only.
  if (allow && !program.empty()) {
    remembered_.insert(std::make_tuple(client, program, space_id));
  }
  if (always_app) {
    const AlwaysKey key = KeyOf(*always_app, space_id);
    always_stopped_.erase(key);
    if (always_.contains(key) || always_.size() < kAgentMaxAlwaysAllowed) {
      always_.insert_or_assign(key, always_app->name);
      if (always_changed_) {
        always_changed_.Run();
      }
    }
  }
  for (const Request& request : answered) {
    if (Session* s = Find(request.session_id)) {
      if (allow) {
        s->spaces.insert(request.space_id);
        s->granted = true;
      } else {
        s->refused.insert(request.space_id);
      }
    }
    Log(request.session_id, "attach", request.space_name, allow ? "allowed" : "not allowed");
  }
  Changed();
  for (Request& request : answered) {
    // A caller whose connection closed while the sheet waited (a rio call) is forgotten: the rows its allowed call
    // holds now still wear the icon the sheet showed.
    const bool lend = request.caller > 0 && !request.icon.empty() && !caller_icons_.contains(request.caller);
    if (lend) {
      caller_icons_.emplace(request.caller, request.icon);
    }
    Answer(std::move(request.waiting), allow);
    if (lend) {
      ForgetCaller(request.caller);
    }
  }
  return true;
}

bool CluAgentSessions::RemoveAlways(const std::string& team_id,
                                     const std::string& bundle_id,
                                     const std::string& space_id) {
  const AlwaysKey key = std::make_tuple(team_id, bundle_id, space_id);
  if (!always_.erase(key)) {
    return false;
  }
  always_stopped_.erase(key);
  auto of_app = [&](const Session& s) { return s.app && s.app->team_id == team_id && s.app->bundle_id == bundle_id; };
  for (Session& s : sessions_) {
    if (of_app(s)) {
      s.spaces.erase(space_id);
      remembered_.erase(std::make_tuple(s.client, s.program, space_id));
    }
  }
  std::vector<std::string> gone;
  for (const auto& [id, hold] : holds_) {
    const Session* holder = Find(hold.session_id);
    if (hold.space_id == space_id && holder && of_app(*holder)) {
      gone.push_back(id);
    }
  }
  if (always_changed_) {
    always_changed_.Run();
  }
  Changed();
  for (const std::string& id : gone) {
    Release(id);
  }
  return true;
}

void CluAgentSessions::ForgetSpace(const std::string& space_id) {
  std::erase_if(remembered_, [&](const auto& entry) { return SpaceOf(std::get<2>(entry)) == space_id; });
  std::erase_if(always_stopped_, [&](const AlwaysKey& key) { return std::get<2>(key) == space_id; });
  if (std::erase_if(always_, [&](const auto& entry) { return std::get<2>(entry.first) == space_id; }) &&
      always_changed_) {
    always_changed_.Run();
  }
  for (Session& s : sessions_) {
    s.spaces.erase(space_id);
    s.refused.erase(space_id);
    s.spaces.erase(AgentHistorySpace(space_id));
    s.refused.erase(AgentHistorySpace(space_id));
  }
  std::vector<Decision> refused;
  for (auto it = requests_.begin(); it != requests_.end();) {
    if (SpaceOf(it->space_id) == space_id) {
      std::ranges::move(it->waiting, std::back_inserter(refused));
      it = requests_.erase(it);
    } else {
      ++it;
    }
  }
  Changed();
  Answer(std::move(refused), false);
}

void CluAgentSessions::CloseSpace(const std::string& space_id) {
  std::vector<Decision> refused;
  for (auto it = requests_.begin(); it != requests_.end();) {
    if (SpaceOf(it->space_id) == space_id) {
      std::ranges::move(it->waiting, std::back_inserter(refused));
      it = requests_.erase(it);
    } else {
      ++it;
    }
  }
  std::vector<std::string> in;
  for (Session& s : sessions_) {
    if (!s.ended_at && (s.spaces.contains(space_id) || s.spaces.contains(AgentHistorySpace(space_id)))) {
      ++s.stops;
      in.push_back(s.id);
    }
  }
  for (const std::string& session_id : in) {
    Log(session_id, "stop", "", "the space keeps agents out now");
    Revoke(session_id, space_id);
  }
  std::erase_if(remembered_, [&](const auto& entry) { return SpaceOf(std::get<2>(entry)) == space_id; });
  Changed();
  Answer(std::move(refused), false);
}

void CluAgentSessions::Hold(const std::string& session_id,
                            const std::string& tab_id,
                            const std::string& space_id,
                            int caller) {
  if (!Find(session_id)) {
    return;
  }
  auto [it, added] = holds_.try_emplace(tab_id);
  if (!added && it->second.session_id == session_id) {
    // The same session from another caller (two "Terminal" calls from two apps): the row wears the newer one's icon.
    // Until that icon lands the row keeps the one it has, so rio's one-call connections never blink it off;
    // SetCallerIcon sets it then, as the row's caller is already the newer one.
    if (caller > 0 && caller != it->second.caller) {
      it->second.caller = caller;
      auto resolved = caller_icons_.find(caller);
      if (resolved != caller_icons_.end() && resolved->second != it->second.icon) {
        it->second.icon = resolved->second;
        Changed();
      }
    }
    return;
  }
  Decision refused = std::move(it->second.resume);
  it->second = HoldRow();
  it->second.session_id = session_id;
  it->second.space_id = space_id;
  it->second.caller = caller;
  it->second.icon = CallerIcon(caller);
  Changed();
  if (refused) {
    std::move(refused).Run(false);
  }
}

bool CluAgentSessions::Holds(const std::string& session_id, const std::string& tab_id) const {
  auto it = holds_.find(tab_id);
  return it != holds_.end() && it->second.session_id == session_id;
}

std::string CluAgentSessions::HolderOf(const std::string& tab_id) const {
  auto it = holds_.find(tab_id);
  return it != holds_.end() ? it->second.session_id : std::string();
}

bool CluAgentSessions::IsHeld(const std::string& tab_id) const {
  return holds_.contains(tab_id);
}

void CluAgentSessions::Release(const std::string& tab_id) {
  auto it = holds_.find(tab_id);
  if (it == holds_.end()) {
    return;
  }
  Decision refused = std::move(it->second.resume);
  holds_.erase(it);
  Changed();
  if (refused) {
    std::move(refused).Run(false);
  }
}

bool CluAgentSessions::Stop(const std::string& tab_id) {
  auto it = holds_.find(tab_id);
  if (it == holds_.end()) {
    return false;
  }
  const std::string session_id = it->second.session_id;
  const std::string space_id = it->second.space_id;
  if (Session* s = Find(session_id)) {
    ++s->stops;
  }
  Log(session_id, "stop", tab_id, "stopped by you");
  Revoke(session_id, space_id);
  return true;
}

bool CluAgentSessions::StopSession(const std::string& session_id) {
  Session* session = Find(session_id);
  if (!session) {
    return false;
  }
  ++session->stops;
  std::set<std::string> spaces;
  for (const std::string& id : session->spaces) {
    spaces.insert(SpaceOf(id));
  }
  for (const auto& [tab_id, hold] : holds_) {
    if (hold.session_id == session_id) {
      spaces.insert(hold.space_id);
    }
  }
  std::vector<Decision> refused;
  for (auto it = requests_.begin(); it != requests_.end();) {
    if (it->session_id == session_id) {
      std::ranges::move(it->waiting, std::back_inserter(refused));
      it = requests_.erase(it);
    } else {
      ++it;
    }
  }
  working_.erase(session_id);
  Log(session_id, "stop", "", "stopped by you");
  for (const std::string& space_id : spaces) {
    Revoke(session_id, space_id);
  }
  Answer(std::move(refused), false);
  return true;
}

void CluAgentSessions::Revoke(const std::string& session_id, const std::string& space_id) {
  const std::string history_id = AgentHistorySpace(space_id);
  std::string client;
  std::string program;
  std::optional<AgentVerifiedApp> always_app;
  if (Session* s = Find(session_id)) {
    s->spaces.erase(space_id);
    s->spaces.erase(history_id);
    client = s->client;
    program = s->program;
    if (s->app && always_.contains(KeyOf(*s->app, space_id))) {
      always_app = s->app;
    }
  }
  // An always-allowed app stays on the list but asks again here, or its next call would undo this Stop.
  if (always_app) {
    always_stopped_.insert(KeyOf(*always_app, space_id));
  }
  // The agent's program loses the space, and so does every program of an always-allowed app: the user is asked again
  // next time, by this run or another.
  auto same_agent = [&](const Session& s) {
    return (!program.empty() && s.client == client && s.program == program) ||
           (always_app && s.app && KeyOf(*s.app, space_id) == KeyOf(*always_app, space_id));
  };
  if (!program.empty()) {
    remembered_.erase(std::make_tuple(client, program, space_id));
    remembered_.erase(std::make_tuple(client, program, history_id));
  }
  for (Session& s : sessions_) {
    if (!s.ended_at && same_agent(s)) {
      s.spaces.erase(space_id);
      s.spaces.erase(history_id);
      remembered_.erase(std::make_tuple(s.client, s.program, space_id));
      remembered_.erase(std::make_tuple(s.client, s.program, history_id));
    }
  }
  // The session, and the agent's other sessions from that program, let go of every tab of that space.
  std::vector<std::string> gone;
  for (const auto& [id, hold] : holds_) {
    const Session* holder = Find(hold.session_id);
    if (hold.space_id == space_id && (hold.session_id == session_id || (holder && same_agent(*holder)))) {
      gone.push_back(id);
    }
  }
  std::erase_if(working_, [&](const auto& entry) {
    return std::ranges::find(gone, entry.second.tab_id) != gone.end();
  });
  Changed();
  for (const std::string& id : gone) {
    Release(id);
  }
}

int CluAgentSessions::SetWorking(const std::string& session_id,
                                 const std::string& tab_id,
                                 const std::string& text,
                                 int caller) {
  if (!Find(session_id)) {
    return 0;
  }
  WorkingRow& row = working_[session_id];
  const std::string icon = CallerIcon(caller);
  const bool same = row.number && row.tab_id == tab_id && row.text == text && (icon.empty() || icon == row.icon);
  row.number = ++last_working_;
  row.tab_id = tab_id;
  row.text = text;
  row.caller = caller;
  if (!icon.empty()) {
    row.icon = icon;
  }
  if (!same) {
    Changed();
  }
  return row.number;
}

void CluAgentSessions::ClearWorking(const std::string& session_id, int number) {
  auto it = working_.find(session_id);
  if (it != working_.end() && it->second.number == number) {
    working_.erase(it);
    Changed();
  }
}

std::string CluAgentSessions::Pause(const std::string& session_id,
                                    const std::string& tab_id,
                                    AgentPause reason,
                                    const std::string& action,
                                    const std::string& target,
                                    Decision done,
                                    const std::string& pause_id) {
  auto it = holds_.find(tab_id);
  if (it == holds_.end() || it->second.session_id != session_id) {
    std::move(done).Run(false);
    return std::string();
  }
  if (reason == AgentPause::kNone) {
    std::move(done).Run(true);
    return std::string();
  }
  // The older pause is refused, never carried over: Continue on its card can't run this one.
  Decision older = std::move(it->second.resume);
  if (older) {
    Log(session_id, "pause", it->second.target, "replaced by a newer action");
  }
  it->second.paused = reason;
  it->second.pause_id = pause_id.empty() ? NewId() : pause_id;
  it->second.action = action;
  it->second.target = TruncateAgentText(target, 400);
  it->second.resume = std::move(done);
  const std::string id = it->second.pause_id;
  Changed();
  if (older) {
    std::move(older).Run(false);
  }
  return id;
}

bool CluAgentSessions::PauseWaiting(const std::string& tab_id) const {
  auto it = holds_.find(tab_id);
  return it != holds_.end() && !!it->second.resume;
}

bool CluAgentSessions::Resume(const std::string& tab_id, const std::string& pause_id, bool allow) {
  auto it = holds_.find(tab_id);
  if (it == holds_.end() || !it->second.resume || pause_id.empty() || it->second.pause_id != pause_id) {
    return false;
  }
  Decision done = std::move(it->second.resume);
  const std::string target = std::move(it->second.target);
  it->second.paused = AgentPause::kNone;
  it->second.pause_id.clear();
  it->second.action.clear();
  it->second.target.clear();
  if (Session* s = allow ? nullptr : Find(it->second.session_id)) {
    ++s->stops;
  }
  Log(it->second.session_id, "pause", target, allow ? "continued by you" : "stopped by you");
  Changed();
  std::move(done).Run(allow);
  return true;
}

void CluAgentSessions::Log(const std::string& session_id,
                           const std::string& action,
                           const std::string& target,
                           const std::string& outcome) {
  Session* s = Find(session_id);
  if (!s) {
    return;
  }
  s->log.push_back({base::Time::Now(), action, TruncateAgentText(target, 300), TruncateAgentText(outcome, 300)});
  while (s->log.size() > kAgentMaxLogEntries) {
    s->log.pop_front();
  }
  Changed();
}

std::optional<std::u16string> CluAgentSessions::LogText(const std::string& session_id) const {
  for (const Session& s : sessions_) {
    if (s.id != session_id) {
      continue;
    }
    std::string text = base::StrCat({s.client, "\n"});
    for (const Entry& e : s.log) {
      base::StrAppend(&text, {e.action, " ", e.target, ": ", e.outcome, "\n"});
    }
    return base::UTF8ToUTF16(text);
  }
  return std::nullopt;
}

void CluAgentSessions::ClearLog() {
  std::erase_if(sessions_, [](const Session& s) { return s.ended_at.has_value(); });
  for (Session& s : sessions_) {
    s.log.clear();
  }
  Changed();
}

void CluAgentSessions::ResetForTest() {
  EndAll();
  always_.clear();
  always_stopped_.clear();
  sessions_.clear();
  requests_.clear();
  holds_.clear();
  working_.clear();
  connections_.clear();
  caller_icons_.clear();
  known_icons_.clear();
  known_order_.clear();
}

}  // namespace clu
