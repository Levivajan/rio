// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_NATIVE_MESSAGING_H_
#define CLU_BROWSER_IMPORTER_CLU_NATIVE_MESSAGING_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"

// A password manager's extension reaches its desktop app through a native messaging host manifest, which the app puts
// into the browsers it knows and never into Rio's folder. Rio links those manifests into its own: from the folders all
// users share and from the browsers the user imported from, never from one they didn't. Links, not copies, so an app that
// rewrites its manifest on update is followed. Only a manifest that names a known password manager's extension is
// linked; an app that drives a browser through its extension is not. Blocking.
namespace clu {

// Whether a manifest's "allowed_origins" name a known password manager's extension.
bool IsPasswordManagerManifest(std::string_view json);

// The NativeMessagingHosts folders of the imported sources ("chrome", "arc", or an ImportSource key), in that order;
// `system` adds the ones all users share, first.
std::vector<base::FilePath> NativeMessagingFolders(const base::FilePath& root,
                                                   const std::vector<std::string>& imported,
                                                   bool system);

// Makes `dest` hold a link to each password manager's manifest in `folders` (the first folder that has a name wins) and
// drops the links an earlier run made that aren't wanted now. A file or a link the user put there stays. The number of
// links in place.
int LinkNativeMessagingHosts(const base::FilePath& dest, const std::vector<base::FilePath>& folders);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_NATIVE_MESSAGING_H_
