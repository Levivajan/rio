// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_TABS_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_TABS_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "url/gurl.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace clu {

class CluModelService;
class CluWindowState;

// The windows, spaces and tabs an agent can reach, and the tools that arrange them. Private
// windows are never in any of it. Nothing here asks the user or checks a session: CluAgentController did both.
// Browser process, UI thread.

struct AgentSpaceRef {
  raw_ptr<Profile> profile = nullptr;
  std::string id;
  std::string name;
};

// Every Rio window with spaces, most recently used first: no private and no Blank Window.
std::vector<CluWindowState*> AgentWindows();
// Every space of every profile a window shows. Private windows have no saved spaces, so agents never see them.
std::vector<AgentSpaceRef> AgentSpaces();
// A space by id, or by name ignoring case.
std::optional<AgentSpaceRef> FindAgentSpace(std::string_view key);
std::optional<AgentSpaceRef> AgentSpaceOfWindow(CluWindowState* window);
// The window that shows the space, null for none.
CluWindowState* AgentWindowShowing(const std::string& space_id);
// The window that shows the space, else the most recent one of its profile.
CluWindowState* AgentWindowFor(const AgentSpaceRef& space);
// The space's "Allow agents" (SpacePrivacy::allow_agents): with it off no agent gets in and none is asked for.
bool AgentsMayUseSpace(const std::string& space_id);
// Whether agents may read the profile's history: visits aren't tied to spaces, so one of its spaces that keeps agents
// out keeps all of it.
bool AgentsMayReadHistoryOf(Profile* profile);

// A tab and its space: one with a page, one asleep (`contents` null), or a page with no window (`window` null).
struct AgentTabRef {
  raw_ptr<CluWindowState> window = nullptr;
  raw_ptr<content::WebContents> contents = nullptr;
  std::string id;
  AgentSpaceRef space;
};
// Null for an unknown id and for a page that is not a web page: Rio's own and chrome:// pages are out of reach. With no
// id, the active tab of the most recent window.
std::optional<AgentTabRef> FindAgentTab(const std::string* tab_id);
// "id  title  address", the address as AgentUrlText shows one.
std::string AgentTabLine(content::WebContents* contents);

// ---- pages with no window --------------------------------------------------------------------------------------------
// Opens `url` signed in as the space is, with no tab and no window: popups, file pickers, permission requests and
// dialogs of its own go nowhere. It lives until CloseAgentPage, its profile goes, or the page closes itself. Returns its
// tab id. An `empty` one starts with no cookie and no data, keeps none, and never becomes a tab.
std::string OpenWindowlessAgentPage(const AgentSpaceRef& space, const GURL& url, bool empty = false);
bool IsEmptyAgentPage(const std::string& tab_id);
bool IsWindowlessAgentPage(const std::string& tab_id);
void CloseWindowlessAgentPage(const std::string& tab_id);
// Every windowless page's id.
std::vector<std::string> WindowlessAgentPages();
// Makes the page a tab of its space, behind what the user looks at. Its id stays unless the rows gave another. Null when
// no window of the profile is open, and for an empty page.
std::optional<std::string> ShowWindowlessAgentPage(const std::string& tab_id);

// ---- arranging -------------------------------------------------------------------------------------------------------
// Each answers with the tool's text, or with what is wrong.
using AgentText = base::expected<std::string, std::string>;
// Every tab of the space with a page, and where each one is.
std::string AgentTabsText(const AgentSpaceRef& space);
// The space's tabs, sleeping ones too, whose title or address holds every word of `query`; at most `max`.
std::string AgentFindTabsText(const std::vector<AgentSpaceRef>& spaces, std::string_view query, size_t max = 50);
AgentText AgentCloseTab(const AgentTabRef& tab);
// move's arguments on a tab; `space` is where it goes, the tab's own when it stays.
AgentText AgentMoveTab(const AgentTabRef& tab, const AgentSpaceRef& space, const base::DictValue& args);
AgentText AgentPinTab(const AgentTabRef& tab, bool pinned);
AgentText AgentRenameTab(const AgentTabRef& tab, std::string_view name);
AgentText AgentFolder(const AgentSpaceRef& space, const base::DictValue& args);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_TABS_H_
