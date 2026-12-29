// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MULTITASK_CLU_MULTITASK_HOOKS_H_
#define CLU_BROWSER_MULTITASK_CLU_MULTITASK_HOOKS_H_

#include <string>
#include <vector>

class GURL;
struct NavigateParams;

namespace content {
class NavigationThrottleRegistry;
class WebContents;
struct ContextMenuParams;
}  // namespace content

namespace ui {
class MenuModel;
class SimpleMenuModel;
}  // namespace ui

// The one-line hooks the multitask upstream patches call. This header has its own GN target with no dependencies, so
// the navigator, the throttle list and the app controller reach no Clu code; the implementations live in
// //clu/browser/ui/webui (clu_peek.cc, clu_mini_windows.cc, clu_link_space_menu.cc). Each answers false, or adds
// nothing, outside a Clu window.
namespace clu {

// chrome::Navigate(), before it picks a window: a Shift-click, or a
// target=_blank or window.open from a pinned tab or a favorite to another host,
// opens in the source window's Peek; a new page asked for from a
// Mini window opens in another Mini window. True when Clu took the request;
// `params->navigated_or_inserted_contents` then names the WebContents that
// shows it.
bool InterceptNavigate(NavigateParams* params);

// CreateAndAddChromeThrottlesForNavigation(): a plain cross-host link click in
// a pinned tab or favorite is cancelled and opens in the window's Peek instead
// (CluPeekThrottle).
void MaybeAddPeekThrottle(content::NavigationThrottleRegistry& registry);

// AppController's openStartupTabsReplacingNTP: links from other apps (open-url,
// Handoff, a cold launch's queue) open in Mini windows. True when
// Clu took every URL; false leaves all of them to Chromium.
bool OpenUrlsFromOtherApp(const std::vector<GURL>& urls);

// RenderViewContextMenu::AppendLinkItems(): the rows of Open Link in Space for
// a link in the page `contents`, or null when the item does not show (not a Clu
// window's page, a private window, not a web link, no other space). The menu
// `owner` keeps them until ReleaseOpenLinkInSpaceMenu(owner), from its
// destructor.
inline constexpr int kOpenLinkInSpaceCommandId = 62000;
ui::MenuModel* OpenLinkInSpaceMenu(const void* owner,
                                   content::WebContents* contents,
                                   const GURL& link);
void ReleaseOpenLinkInSpaceMenu(const void* owner);

// RenderViewContextMenu::AppendLinkItems(), under Open Link in Space: Open Link
// in Peek (a tab of a window that keeps rows, or its Peek, which then goes to
// the link) and Open Link in Mini Window. Only for web links. Open Link in
// Split View is Chromium's own item; the window's model takes its split.
inline constexpr int kOpenLinkInPeekCommandId = 62001;
inline constexpr int kOpenLinkInMiniWindowCommandId = 62002;
void AppendLinkItems(content::WebContents* contents,
                     const GURL& link,
                     ui::SimpleMenuModel* menu);

// RenderViewContextMenu::InitMenu(), after the page's own items: Add Split View
// and Open Page in Mini Window, for a tab of a window that keeps rows.
inline constexpr int kAddSplitViewCommandId = 62003;
inline constexpr int kOpenPageInMiniWindowCommandId = 62004;

// RenderViewContextMenu::AppendCopyLinkLocationItem(), under Copy Link Address:
// Copy Link as Markdown, `[link text](url)`, for a web link in any Clu window.
inline constexpr int kCopyLinkAsMarkdownCommandId = 62005;
void AppendCopyLinkItems(content::WebContents* contents,
                         const GURL& link,
                         ui::SimpleMenuModel* menu);

void AppendPageItems(content::WebContents* contents, ui::SimpleMenuModel* menu);

// RenderViewContextMenu::InitMenu(), last: "Search <engine> for …" stands before Copy for selected text, and Capture
// Image follows Save Image As.
inline constexpr int kCaptureImageCommandId = 62006;
void ArrangePageMenu(content::WebContents* contents,
                     const content::ContextMenuParams& params,
                     ui::SimpleMenuModel* menu);

// True for the ids above: they show only where they run, so they are on.
constexpr bool IsPageMenuCommand(int command_id) {
  return command_id >= kOpenLinkInSpaceCommandId &&
         command_id <= kCaptureImageCommandId;
}

// RenderViewContextMenu::ExecuteCommand(): runs one of the items above once the
// menu's own loop has returned. False for every other id.
bool RunPageMenuCommand(int command_id,
                        content::WebContents* contents,
                        const content::ContextMenuParams& params);

}  // namespace clu

#endif  // CLU_BROWSER_MULTITASK_CLU_MULTITASK_HOOKS_H_
