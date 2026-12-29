// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_SPACE_FILES_H_
#define CLU_BROWSER_IMPORTER_CLU_SPACE_FILES_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/values.h"
#include "clu/browser/importer/clu_import_sources.h"
#include "clu/browser/importer/clu_sidebar_file.h"

// The spaces of the browsers that have a sidebar of spaces and keep it in a file of their own, as a SidebarPlan of one
// profile: the spaces that sign in with the picked profile folder, each with its name, icon, theme, pinned tree and
// Today tabs, and the favorites of all of them. The formats:
//
// - zen: <profile>/zen-sessions.jsonlz4 {spaces, tabs, folders}, older ones the same fields in Firefox's session store
//   with the spaces in places.sqlite (zen_workspaces). Its containers are Firefox's, in containers.json.
// - yab: spaces.json and one session file per space in the folder above its Chromium data.
// - ardia: session.json there, with profiles that are the spaces.
// - crest: ControlPlane/session.sqlite there, whose `core` part is JSON.
// - phi: Phi/users/<account>/localDB/LocalStore.sqlite in its data folder, Core Data's tables.
//
// Files are only read, databases from copies under `temp_root`. A tab that was pinned keeps the page it was pinned
// with. Blocking, except the Parse functions, which are pure.
namespace clu {

// Whether the source keeps spaces for this profile; checks that files exist, reads nothing.
bool HasBrowserSpaces(const base::FilePath& root, const ImportSource& source, const base::FilePath& profile);

// `error` is set when the source has no such file or it doesn't read. Keys start with `key_profile`.
SidebarPlan ReadBrowserSpaces(const base::FilePath& root,
                              const ImportSource& source,
                              const base::FilePath& profile,
                              std::string_view key_profile,
                              const base::FilePath& temp_root);

// Whether the Today tabs of the plan are the browser's open tabs, so its last session would bring them twice.
bool SpacesHoldOpenTabs(const ImportSource& source);

// `session` is the decoded zen-sessions file, or the session store with `spaces` from the older table.
// The plan has those of `containers` that a space or a tab uses.
SidebarPlan ParseZenSpaces(const base::DictValue& session,
                           std::string_view key_profile,
                           std::vector<SidebarContainerPlan> containers = {});
// `sessions`: each space's session file by its upper-case id. `folder_of`: the Chromium folder of each space id.
SidebarPlan ParseYabSpaces(const base::ListValue& spaces,
                           const std::map<std::string, base::DictValue>& sessions,
                           const std::map<std::string, std::string>& folder_of,
                           std::string_view profile_dir,
                           std::string_view key_profile);
SidebarPlan ParseArdiaSpaces(const base::DictValue& session, std::string_view profile_dir, std::string_view key_profile);
SidebarPlan ParseCrestSpaces(const base::DictValue& core, std::string_view profile_dir, std::string_view key_profile);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_SPACE_FILES_H_
