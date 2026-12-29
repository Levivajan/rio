// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_FIREFOX_FILES_H_
#define CLU_BROWSER_IMPORTER_CLU_FIREFOX_FILES_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/values.h"
#include "clu/browser/importer/clu_arc_secrets.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_chrome_history.h"
#include "clu/browser/importer/clu_session_file.h"
#include "clu/browser/importer/clu_sidebar_file.h"

// Firefox's profile files, and those of the browsers built on it: profiles.ini, places.sqlite (bookmarks and history),
// the session store (open tabs) and cookies.sqlite. The databases are read from copies under `temp_root` that are gone
// before a function returns; the browser may be running. Saved passwords are sealed with a key only that browser's own
// code opens, so they come over from the CSV file it exports. Blocking.
namespace clu {

struct FirefoxProfile {
  // The folder's own name ("abcd1234.default-release"), unique in the list: what import.run names.
  std::string dir;
  std::string name;
  base::FilePath path;
};

// profiles.ini of `data_dir`: the profile the browser opens first, then the rest in the file's order. Only folders
// that exist; a relative path never leaves `data_dir`.
std::vector<FirefoxProfile> ReadFirefoxProfiles(const base::FilePath& data_dir);
std::vector<FirefoxProfile> ParseFirefoxProfiles(std::string_view ini, const base::FilePath& data_dir);

BookmarksResult ReadFirefoxBookmarks(const base::FilePath& profile,
                                     std::string_view key_profile,
                                     const base::FilePath& temp_root);
// Visible web pages of the last 90 days, newest first, at most 50,000: the rules of ReadChromeHistory().
HistoryReadResult ReadFirefoxHistory(const base::FilePath& profile,
                                     int64_t now_ms,
                                     const base::FilePath& temp_root);
// Kept cookies of the plain jar and of the containers (source_container), without the partitioned ones. Not encrypted.
std::vector<SidebarCookie> ReadFirefoxCookies(const base::FilePath& profile,
                                              int64_t now_ms,
                                              const base::FilePath& temp_root,
                                              SidebarSecretsSkips* skips);

// The containers of containers.json that the user can see. The first four have no name there until the user edits them.
std::vector<SidebarContainerPlan> ReadFirefoxContainers(const base::FilePath& profile);
std::vector<SidebarContainerPlan> ParseFirefoxContainers(const base::ListValue& identities);

// The session store: the running browser's, the one a quit left, or the one before.
std::optional<base::FilePath> FirefoxSessionFile(const base::FilePath& profile);
OpenTabsResult ReadFirefoxTabs(const base::FilePath& profile, std::string_view key_profile);
OpenTabsResult ParseFirefoxSession(base::span<const uint8_t> file, std::string_view key_profile);

// "mozLz40\0", the size as 32 bits, one raw LZ4 block; nullopt when it is anything else, damaged, or past 64 MB.
std::optional<std::string> DecodeMozLz4(base::span<const uint8_t> file);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_FIREFOX_FILES_H_
