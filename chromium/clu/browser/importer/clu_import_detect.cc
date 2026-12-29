// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_detect.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <map>

#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "clu/browser/importer/clu_import_rules.h"

namespace clu {

namespace {

constexpr char kProfilePrefix[] = "Profile ";
constexpr size_t kMaxProfileName = 100;
constexpr size_t kMaxProfileDirBytes = 255;
// Folders past this count in one channel are not looked at.
constexpr size_t kMaxProfiles = 500;

bool IsFile(const base::FilePath& path) {
  base::File::Info info;
  return base::GetFileInfo(path, &info) && !info.is_directory;
}

// True when `parent` holds a folder spelled exactly `name`: APFS ignores case, so "default" would open Default, and a
// profile key names one folder only.
bool HasFolderNamed(const base::FilePath& parent, std::string_view name) {
  base::FileEnumerator entries(parent, /*recursive=*/false,
                               base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES);
  for (base::FilePath entry = entries.Next(); !entry.empty(); entry = entries.Next()) {
    if (entry.BaseName().value() == name) {
      return base::DirectoryExists(entry);
    }
  }
  return false;
}

// Default sorts first (0), then Profile N by N, then every other name (after them, by name).
int ProfileNumber(std::string_view dir) {
  if (dir == "Default") {
    return 0;
  }
  int n = 0;
  return dir.starts_with(kProfilePrefix) &&
                 base::StringToInt(dir.substr(sizeof(kProfilePrefix) - 1), &n) &&
                 n >= 0
             ? n
             : std::numeric_limits<int>::max();
}

// profile.info_cache: each valid profile folder it lists, with its cleaned name (empty when missing or junk).
std::map<std::string, std::string> ProfileNames(const base::FilePath& dir) {
  std::map<std::string, std::string> names;
  std::string text;
  if (!base::ReadFileToStringWithMaxSize(dir.Append("Local State"), &text,
                                         kMaxLocalStateBytes)) {
    return names;
  }
  std::optional<base::Value> data =
      base::JSONReader::Read(text, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::DictValue* profile =
      data && data->is_dict() ? data->GetDict().FindDict("profile") : nullptr;
  const base::DictValue* cache = profile ? profile->FindDict("info_cache") : nullptr;
  if (!cache) {
    return names;
  }
  for (const auto [key, value] : *cache) {
    if (!IsChromeProfileDir(key) || names.size() >= kMaxProfiles) {
      continue;
    }
    const base::DictValue* entry = value.GetIfDict();
    const std::string* name = entry ? entry->FindString("name") : nullptr;
    std::string clean = name ? ImportTitle(*name) : std::string();
    if (clean.size() > kMaxProfileName) {
      base::TruncateUTF8ToByteSize(clean, kMaxProfileName, &clean);
    }
    names.emplace(key, std::move(clean));
  }
  return names;
}

// The profile folders on disk (symlinked ones too), with no names.
std::map<std::string, std::string> ProfileFolders(const base::FilePath& dir) {
  std::map<std::string, std::string> folders;
  base::FileEnumerator entries(dir, /*recursive=*/false,
                               base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = entries.Next();
       !path.empty() && folders.size() < kMaxProfiles; path = entries.Next()) {
    const std::string name = path.BaseName().AsUTF8Unsafe();
    if (IsChromeProfileDir(name)) {
      folders.emplace(name, std::string());
    }
  }
  return folders;
}

// The listed profiles that hold data: a History, Bookmarks, Login Data, Cookies or Web Data file. A key counts only
// when a folder is spelled exactly like it (HasFolderNamed, the rule ChromeProfilePath and so import.run use), so
// "profile 1" in Local State next to the folder "Profile 1" is never offered and then refused.
std::vector<ChromeProfileInfo> WithData(
    const base::FilePath& dir,
    ChromeChannel channel,
    const std::map<std::string, std::string>& listed) {
  std::vector<ChromeProfileInfo> found;
  for (const auto& [folder, name] : listed) {
    if (!HasFolderNamed(dir, folder)) {
      continue;
    }
    const base::FilePath path = dir.Append(folder);
    ChromeProfileInfo info;
    info.channel = channel;
    info.dir = folder;
    info.name = name.empty() ? folder : name;
    info.has_bookmarks = IsFile(path.Append("Bookmarks"));
    info.has_history = IsFile(path.Append("History"));
    if (info.has_bookmarks || info.has_history ||
        IsFile(path.Append("Login Data")) || IsFile(path.Append("Cookies")) ||
        IsFile(path.Append("Network").Append("Cookies")) ||
        IsFile(path.Append("Web Data"))) {
      found.push_back(std::move(info));
    }
  }
  return found;
}

void DetectChannel(const base::FilePath& root,
                   ChromeChannel channel,
                   std::vector<ChromeProfileInfo>& out) {
  std::vector<ChromeProfileInfo> found =
      DetectProfilesIn(ChromeDataDir(root, channel), channel);
  std::move(found.begin(), found.end(), std::back_inserter(out));
}

}  // namespace

const std::vector<ChromeChannelInfo>& ChromeChannels() {
  static const base::NoDestructor<std::vector<ChromeChannelInfo>> kChannels({
      {ChromeChannel::kStable, "stable", "Google Chrome", "Chrome",
       "com.google.Chrome"},
      {ChromeChannel::kBeta, "beta", "Google Chrome Beta", "Chrome Beta",
       "com.google.Chrome.beta"},
      {ChromeChannel::kDev, "dev", "Google Chrome Dev", "Chrome Dev",
       "com.google.Chrome.dev"},
      {ChromeChannel::kCanary, "canary", "Google Chrome Canary",
       "Chrome Canary", "com.google.Chrome.canary"},
  });
  return *kChannels;
}

const ChromeChannelInfo& ChromeChannelOf(ChromeChannel channel) {
  return ChromeChannels()[static_cast<size_t>(channel)];
}

std::string EscapeImportKeyDir(std::string_view dir) {
  std::string out;
  out.reserve(dir.size());
  for (const char c : dir) {
    if (c == '%') {
      out += "%25";
    } else if (c == ':') {
      out += "%3A";
    } else {
      out += c;
    }
  }
  return out;
}

std::string ChromeImportKeyProfile(ChromeChannel channel, std::string_view dir) {
  const std::string escaped = EscapeImportKeyDir(dir);
  return channel == ChromeChannel::kStable
             ? escaped
             : base::StrCat({ChromeChannelOf(channel).key, ":", escaped});
}

bool IsChromeProfileDir(std::string_view dir) {
  if (dir.empty() || dir.size() > kMaxProfileDirBytes || dir.front() == '.' ||
      dir == "System Profile" || dir == "Guest Profile" ||
      !base::IsStringUTF8(dir)) {
    return false;
  }
  return std::none_of(dir.begin(), dir.end(), [](char c) {
    return c == '/' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f;
  });
}

base::FilePath ChromeDataDir(const base::FilePath& root,
                             ChromeChannel channel) {
  return root.Append("Library")
      .Append("Application Support")
      .Append("Google")
      .Append(ChromeChannelOf(channel).folder);
}

std::vector<ChromeProfileInfo> DetectProfilesIn(const base::FilePath& data_dir,
                                                ChromeChannel channel) {
  // Local State's list first; the folders on disk when it lists none, or none of its profiles has data (a stale or
  // copied Local State).
  std::vector<ChromeProfileInfo> found =
      WithData(data_dir, channel, ProfileNames(data_dir));
  if (found.empty()) {
    found = WithData(data_dir, channel, ProfileFolders(data_dir));
  }
  std::sort(found.begin(), found.end(),
            [](const ChromeProfileInfo& a, const ChromeProfileInfo& b) {
              const int na = ProfileNumber(a.dir);
              const int nb = ProfileNumber(b.dir);
              return na != nb ? na < nb : a.dir < b.dir;
            });
  return found;
}

std::optional<base::FilePath> ProfilePathIn(const base::FilePath& data_dir,
                                            std::string_view dir) {
  return IsChromeProfileDir(dir) && HasFolderNamed(data_dir, dir)
             ? std::optional<base::FilePath>(data_dir.Append(dir))
             : std::nullopt;
}

ChromeDetection DetectChrome(const base::FilePath& root,
                             const std::vector<ChromeChannel>& installed_apps) {
  ChromeDetection out;
  if (root.empty()) {
    return out;
  }
  for (const ChromeChannelInfo& c : ChromeChannels()) {
    const bool folder = base::DirectoryExists(ChromeDataDir(root, c.channel));
    if (folder) {
      DetectChannel(root, c.channel, out.profiles);
    }
    if (folder || std::ranges::contains(installed_apps, c.channel)) {
      out.installed.push_back(c.channel);
    }
  }
  return out;
}

std::optional<base::FilePath> ChromeProfilePath(const base::FilePath& root,
                                                std::string_view dir,
                                                ChromeChannel channel) {
  return root.empty() ? std::nullopt
                      : ProfilePathIn(ChromeDataDir(root, channel), dir);
}

base::FilePath SidebarFilePath(const base::FilePath& root) {
  return root.Append("Library")
      .Append("Application Support")
      .Append("Arc")
      .Append("StorableSidebar.json");
}

bool HasSidebarFile(const base::FilePath& root) {
  return !root.empty() && IsFile(SidebarFilePath(root));
}

base::FilePath SidebarUserDataDir(const base::FilePath& root) {
  return root.Append("Library")
      .Append("Application Support")
      .Append("Arc")
      .Append("User Data");
}

std::optional<base::FilePath> SidebarProfileDir(const base::FilePath& root,
                                                std::string_view profile_key) {
  constexpr std::string_view kCustom = "custom:";
  std::string_view dir;
  if (profile_key == "default") {
    dir = "Default";
  } else if (profile_key.starts_with(kCustom)) {
    dir = profile_key.substr(kCustom.size());
  }
  if (root.empty() || !IsChromeProfileDir(dir)) {
    return std::nullopt;
  }
  return SidebarUserDataDir(root).Append(dir);
}

std::optional<base::FilePath> SidebarHistoryPath(const base::FilePath& root,
                                                 std::string_view profile_key) {
  const std::optional<base::FilePath> dir = SidebarProfileDir(root, profile_key);
  if (!dir || !HasFolderNamed(dir->DirName(), dir->BaseName().value())) {
    return std::nullopt;
  }
  const base::FilePath path = dir->Append("History");
  return IsFile(path) ? std::optional<base::FilePath>(path) : std::nullopt;
}

}  // namespace clu
