// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_LINK_SPACE_MENU_H_
#define CLU_BROWSER_UI_WEBUI_CLU_LINK_SPACE_MENU_H_

#include <string>

#include "base/memory/weak_ptr.h"

class GURL;

// Open Link in Space: the submenu of a page's link menu, whose hooks are declared in
// clu_multitask_hooks.h, and the open both it and the command bar run. The .cc also holds the menu's other Rio items
// (AppendLinkItems, AppendPageItems).
namespace clu {

class CluWindowState;

// `link` opens as a new Today tab of `space_id` and the user lands on it: `source` switches to the space as the
// switcher would, a space of another profile showing in that profile's window of the group. A Mini window, or a
// source that is gone or cannot switch now, leaves the link to the target profile's main window. Only web links open.
void OpenLinkInSpace(base::WeakPtr<CluWindowState> source,
                     const std::string& space_id,
                     const GURL& link);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_LINK_SPACE_MENU_H_
