// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_TEXT_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_TEXT_H_

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/types/expected.h"
#include "base/values.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "url/gurl.h"

// What Rio's tools answer with, as short text: a snapshot's lines, what an action changed, and
// console messages and addresses with their secrets hidden. Pure, so clu_unittests covers it.
namespace clu {

// ---- secrets ---------------------------------------------------------------------------------------------------------
// A name that holds a secret: a query parameter or a header like access_token, X-Api-Key, sid, code or signature.
bool IsAgentSecretName(std::string_view name);
// `text` with what looks like a secret replaced by [hidden]: a value after a secret's name ("password: x", "token=x"),
// "Bearer x", JWTs, the usual key prefixes (sk-, ghp_, AKIA) and long random runs. It would rather hide too much.
std::string HideAgentSecrets(std::string_view text);
// An address for network and console: no user name, password or fragment, secret parameters and random path parts
// hidden, at most `max` bytes. A data: or blob: address keeps its scheme only.
std::string AgentUrlText(const GURL& url, size_t max = 300);
// What a download's card names: its address, the name the page gives it, and the page's site.
// "download https://files.example/a.zip as \"report.zip\" on news.example". What only the page has shows no address.
std::string AgentDownloadText(const GURL& url, std::string_view name, const GURL& page);
// What the snapshot script says of an element beyond its name, with a link's address ("-> ...", always last) as
// AgentUrlText shows one.
std::string AgentStateText(std::string_view state);

// ---- snapshots -------------------------------------------------------------------------------------------------------
// One control of a page as an answer shows it: e2 button "Save" disabled.
struct AgentLine {
  AgentLine();
  AgentLine(const AgentLine&);
  AgentLine& operator=(const AgentLine&);
  ~AgentLine();

  std::string ref;
  std::string role;
  std::string name;
  std::string state;

  bool operator==(const AgentLine&) const = default;
};
std::string AgentLineText(const AgentLine& line);

struct AgentSnapshotArgs {
  // The ref to stay inside, empty for the page.
  std::string ref;
  std::string query;
  std::string role;
  bool visible = false;
  bool urls = false;
  size_t offset = 0;
  size_t limit = 300;
};
base::expected<AgentSnapshotArgs, std::string> ParseAgentSnapshotArgs(const base::DictValue& args);
// The lines of `shown` (the script's root and visible refs) that `args` asks for, then a note when more are left. `cut`:
// the page has more controls than Rio looks at.
std::string AgentSnapshotAnswer(const std::vector<AgentLine>& lines,
                                const std::set<std::string>& shown,
                                bool cut,
                                const AgentSnapshotArgs& args);

// One frame of the page's own site but another origin, which the page's script can't see into.
struct AgentFrame {
  AgentFrame();
  AgentFrame(AgentFrame&&);
  AgentFrame& operator=(AgentFrame&&);
  ~AgentFrame();

  std::string host;
  // Its address, as AgentUrlText shows one.
  std::string address;
  // The frame's number in its refs ("f1e2"), 0 for one that is only read: it draws in a process of its own, and input
  // goes to the page's.
  int number = 0;
  // Its own snapshot's token, and what its refs are.
  std::string gen;
  std::map<std::string, AgentTargetFacts> targets;
  int blocked = 0;
  // False when it didn't answer in time.
  bool answered = false;
  AgentPageFacts page;
  std::vector<AgentLine> lines;
  std::string text;
  bool cut = false;
};
// What a snapshot says of `frames` after the page's own lines: those of their lines `args` asks for. Nothing for a
// snapshot inside a ref or a later part of one.
std::string AgentFramesSnapshot(const std::vector<AgentFrame>& frames, const AgentSnapshotArgs& args);
// A read's text with each frame's after it, and the page's own mention of the frame pointing there.
std::string AgentTextWithFrames(std::string text, const std::vector<AgentFrame>& frames);

// What an action changed: the lines that are new, that read differently and that are gone, at most `max` of them, or
// "Nothing on the page changed that Rio can see." Both are whole snapshots of one document.
std::string AgentChanges(const std::vector<AgentLine>& before, const std::vector<AgentLine>& after, size_t max = 40);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_TEXT_H_
