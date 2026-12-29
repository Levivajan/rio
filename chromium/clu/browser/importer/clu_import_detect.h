// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_IMPORT_DETECT_H_
#define CLU_BROWSER_IMPORTER_CLU_IMPORT_DETECT_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"

// Import detection.
// Detection only checks that files exist and reads profile names from Chrome's Local State; nothing else is read
// until the user imports. Every path resolves under an import root (the home directory, or the fixture root in
// tests), and a profile directory comes from a validated name, never a payload path. Blocking.
namespace clu {

// Google Chrome's release channels on macOS. Each keeps its own data folder (Chrome's CrProductDirName in
// chrome/common/chrome_paths_mac.mm) and app bundle id.
enum class ChromeChannel { kStable, kBeta, kDev, kCanary };

struct ChromeChannelInfo {
  ChromeChannel channel;
  // The import.detect and import.run key: "stable", "beta", "dev", "canary".
  const char* key;
  // The app's name: "Google Chrome", "Google Chrome Beta"...
  const char* name;
  // The data folder under Application Support/Google: "Chrome", "Chrome Beta"...
  const char* folder;
  // The app's bundle id, for LaunchServices.
  const char* bundle_id;
};

// Stable, Beta, Dev, Canary, in that order.
const std::vector<ChromeChannelInfo>& ChromeChannels();
const ChromeChannelInfo& ChromeChannelOf(ChromeChannel channel);
// The profile part of the Chrome import's bookmark and history import-map keys: the folder for stable, so keys from
// before channels existed still dedupe, and "<channel>:<folder>" for Beta, Dev and Canary, so their profiles never
// take another channel's keys. The folder has '%' and ':' percent-encoded, so a stable folder named "beta:Default"
// is "beta%3ADefault", never Beta's Default.
std::string ChromeImportKeyProfile(ChromeChannel channel, std::string_view dir);
// The folder with '%' and ':' percent-encoded, so no stable folder ("beta:Default") spells a channel's key and no two
// folders share one.
std::string EscapeImportKeyDir(std::string_view dir);

struct ChromeProfileInfo {
  ChromeChannel channel = ChromeChannel::kStable;
  std::string dir;
  std::string name;
  bool has_bookmarks = false;
  bool has_history = false;

  bool operator==(const ChromeProfileInfo&) const = default;
};

struct ChromeDetection {
  // Profiles with data, by channel (stable first), then Default, then by profile number, then by folder name.
  std::vector<ChromeProfileInfo> profiles;
  // The channels that are installed: LaunchServices found the app, or its data folder exists.
  std::vector<ChromeChannel> installed;

  bool operator==(const ChromeDetection&) const = default;
};

// Any folder name Chrome can give a profile: Default and Profile N, and any name --profile-directory created (one
// path component of at most 255 bytes, the macOS name limit; valid UTF-8, no control characters, not starting with a
// dot), except Chrome's own System Profile and Guest Profile, which hold no user data.
bool IsChromeProfileDir(std::string_view dir);

// <root>/Library/Application Support/Google/<the channel's folder>.
base::FilePath ChromeDataDir(const base::FilePath& root,
                             ChromeChannel channel = ChromeChannel::kStable);
// The profiles with data in any Chromium user data folder, by the same rules as DetectChrome(), each marked `channel`.
std::vector<ChromeProfileInfo> DetectProfilesIn(const base::FilePath& data_dir,
                                                ChromeChannel channel = ChromeChannel::kStable);
// The profile folder in `data_dir` for a valid name, when one is spelled exactly like it.
std::optional<base::FilePath> ProfilePathIn(const base::FilePath& data_dir, std::string_view dir);
// Every channel's profiles that hold data: a History, Bookmarks, Login Data, Cookies (or Network/Cookies) or Web Data
// file. The list of profiles is Local State's profile.info_cache; a missing, huge or malformed Local State, or one
// that lists no valid folder, gives the profile folders on disk. Names come from profile.info_cache, else the
// folder name. `installed_apps` are the channels LaunchServices found (none in tests).
ChromeDetection DetectChrome(const base::FilePath& root,
                             const std::vector<ChromeChannel>& installed_apps = {});
// The profile directory for a valid name in the channel's folder, when it exists.
std::optional<base::FilePath> ChromeProfilePath(const base::FilePath& root,
                                                std::string_view dir,
                                                ChromeChannel channel = ChromeChannel::kStable);
// The channels whose app LaunchServices finds on this Mac (by bundle id). Blocking.
std::vector<ChromeChannel> InstalledChromeApps();

// The other browser's sidebar file under `root` (with the two below, the one place Clu names that browser's on-disk
// folder), and whether it is a regular file.
base::FilePath SidebarFilePath(const base::FilePath& root);
bool HasSidebarFile(const base::FilePath& root);
// That browser's Chromium profiles: <root>/Library/Application Support/Arc/User Data.
base::FilePath SidebarUserDataDir(const base::FilePath& root);
// The directory of the sidebar file's source profile `profile_key` (the rule below), whether or not it exists.
std::optional<base::FilePath> SidebarProfileDir(const base::FilePath& root,
                                                std::string_view profile_key);
// The Chromium-format History file of the sidebar file's source profile `profile_key` ("default" is Default,
// "custom:<dir>" the profile directory <dir>, which must be a Chromium profile directory name), when it is a regular
// file.
std::optional<base::FilePath> SidebarHistoryPath(const base::FilePath& root,
                                                 std::string_view profile_key);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_IMPORT_DETECT_H_
