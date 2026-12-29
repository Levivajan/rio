// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_SIDEBAR_ICON_FILE_H_
#define CLU_BROWSER_IMPORTER_CLU_SIDEBAR_ICON_FILE_H_

#include <string>
#include <string_view>

#include "base/files/file_path.h"

// The icons the source browser kept for its sidebar's tabs: one small PNG per item beside the sidebar file, named by the
// item id's MD5, in one folder for the sidebar's items and one for the archive's. Pure but for the read.
namespace clu {

// `text`'s MD5 in lowercase hex. A name, never a check of anything.
std::string Md5Name(std::string_view text);

// The icon file of the plan key "item:<id>" or "archive:<id>" under the import root; empty for any other key.
base::FilePath SidebarIconPath(const base::FilePath& root, std::string_view key);

// That file's bytes when it is a regular PNG file of at most 256 KB, else empty. Blocks.
std::string ReadSidebarIcon(const base::FilePath& root, std::string_view key);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_SIDEBAR_ICON_FILE_H_
