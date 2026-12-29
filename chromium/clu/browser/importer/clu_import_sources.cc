// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_sources.h"

#include <algorithm>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "clu/browser/importer/clu_firefox_files.h"
#include "clu/browser/importer/clu_firefox_logins.h"
#include "clu/browser/importer/clu_session_file.h"
#include "clu/browser/importer/clu_space_files.h"

namespace clu {

namespace {

bool IsFile(const base::FilePath& path) {
  base::File::Info info;
  return base::GetFileInfo(path, &info) && !info.is_directory;
}

int64_t ModifiedMs(const base::FilePath& path) {
  base::File::Info info;
  return base::GetFileInfo(path, &info) ? info.last_modified.InMillisecondsSinceUnixEpoch() : 0;
}

bool HasData(const base::FilePath& profile) {
  return IsFile(profile.Append("Bookmarks")) || IsFile(profile.Append("History")) ||
         IsFile(profile.Append("Login Data")) || IsFile(profile.Append("Cookies")) ||
         IsFile(profile.Append("Network").Append("Cookies"));
}

ImportSourceProfile Describe(const base::FilePath& path, std::string dir, std::string name) {
  ImportSourceProfile profile;
  profile.dir = std::move(dir);
  profile.name = std::move(name);
  profile.has_bookmarks = IsFile(path.Append("Bookmarks")) || IsFile(path.Append("AccountBookmarks"));
  profile.has_history = IsFile(path.Append("History"));
  profile.has_tabs = LastSessionFile(path).has_value();
  profile.has_passwords = true;
  return profile;
}

ImportSourceDetection DetectChromium(const base::FilePath& root, const base::FilePath& data, const ImportSource& source) {
  ImportSourceDetection found{.key = source.key, .engine = source.engine};
  found.last_used_at = ModifiedMs(data.Append("Local State"));
  for (const ChromeProfileInfo& info : DetectProfilesIn(data)) {
    const base::FilePath path = data.Append(info.dir);
    found.profiles.push_back(Describe(path, info.dir, info.name));
    found.profiles.back().has_spaces = HasBrowserSpaces(root, source, path);
    found.last_used_at = std::max(found.last_used_at, ModifiedMs(path.Append("History")));
  }
  if (found.profiles.empty() && HasData(data)) {
    found.profiles.push_back(Describe(data, "Default", "Default"));
    found.last_used_at = std::max(found.last_used_at, ModifiedMs(data.Append("History")));
  }
  return found;
}

ImportSourceDetection DetectFirefox(const base::FilePath& root, const base::FilePath& data, const ImportSource& source) {
  ImportSourceDetection found{.key = source.key, .engine = source.engine};
  for (const FirefoxProfile& p : ReadFirefoxProfiles(data)) {
    const base::FilePath places = p.path.Append("places.sqlite");
    ImportSourceProfile profile{.dir = p.dir, .name = p.name};
    profile.has_bookmarks = profile.has_history = IsFile(places);
    profile.has_tabs = FirefoxSessionFile(p.path).has_value();
    profile.has_passwords = HasFirefoxLogins(p.path);
    profile.has_spaces = HasBrowserSpaces(root, source, p.path);
    if (profile.has_bookmarks || profile.has_tabs) {
      found.last_used_at = std::max(found.last_used_at, ModifiedMs(places));
      found.profiles.push_back(std::move(profile));
    }
  }
  return found;
}

}  // namespace

const std::vector<ImportSource>& ImportSources() {
  using enum ImportEngine;
  static const base::NoDestructor<std::vector<ImportSource>> kSources({
      {"brave", kChromium, "BraveSoftware/Brave-Browser", "Brave Safe Storage", "Brave"},
      {"braveBeta", kChromium, "BraveSoftware/Brave-Browser-Beta", "Brave Safe Storage", "Brave"},
      {"braveNightly", kChromium, "BraveSoftware/Brave-Browser-Nightly", "Brave Safe Storage", "Brave"},
      {"edge", kChromium, "Microsoft Edge", "Microsoft Edge Safe Storage", "Microsoft Edge"},
      {"vivaldi", kChromium, "Vivaldi", "Vivaldi Safe Storage", "Vivaldi"},
      {"opera", kChromium, "com.operasoftware.Opera", "Opera Safe Storage", "Opera"},
      {"operaGx", kChromium, "com.operasoftware.OperaGX", "Opera GX Safe Storage", "Opera GX"},
      {"chromium", kChromium, "Chromium", "Chromium Safe Storage", "Chromium"},
      {"dia", kChromium, "Dia/User Data", "Dia Safe Storage", "Dia"},
      // Its keychain item isn't "<name> Safe Storage".
      {"helium", kChromium, "net.imput.helium", "Helium Storage Key", "Helium"},
      {"yab", kChromium, "Yab/Chromium", "Yab Safe Storage", "Yab"},
      {"ardia", kChromium, "com.ardia.browser/Chromium", "Ardia Safe Storage", "Ardia"},
      {"phi", kChromium, "com.phibrowser.Mac", "Phi Safe Storage", "Phi"},
      {"crest", kChromium, "Crest/Chromium", "Crest Safe Storage", "com.pauldavis.crest"},
      {"firefox", kFirefox, "Firefox", nullptr, nullptr},
      {"zen", kFirefox, "zen", nullptr, nullptr},
  });
  return *kSources;
}

const ImportSource* FindImportSource(std::string_view key) {
  const std::vector<ImportSource>& sources = ImportSources();
  const auto it = std::ranges::find_if(sources, [&](const ImportSource& s) { return key == s.key; });
  return it == sources.end() ? nullptr : &*it;
}

base::FilePath ImportSourceDir(const base::FilePath& root, const ImportSource& source) {
  return root.Append("Library").Append("Application Support").Append(source.folder);
}

std::vector<std::string> ImportSourcesSeen(const base::FilePath& root) {
  std::vector<std::string> out;
  for (const ImportSource& source : ImportSources()) {
    if (!root.empty() && base::DirectoryExists(ImportSourceDir(root, source))) {
      out.push_back(source.key);
    }
  }
  return out;
}

std::vector<ImportSourceDetection> DetectImportSources(const base::FilePath& root) {
  std::vector<ImportSourceDetection> out;
  if (root.empty()) {
    return out;
  }
  for (const ImportSource& source : ImportSources()) {
    const base::FilePath data = ImportSourceDir(root, source);
    if (!base::DirectoryExists(data)) {
      continue;
    }
    ImportSourceDetection found = source.engine == ImportEngine::kFirefox ? DetectFirefox(root, data, source)
                                                                          : DetectChromium(root, data, source);
    if (!found.profiles.empty()) {
      out.push_back(std::move(found));
    }
  }
  std::ranges::stable_sort(out, [](const ImportSourceDetection& a, const ImportSourceDetection& b) {
    return a.last_used_at > b.last_used_at;
  });
  return out;
}

std::optional<base::FilePath> ImportSourceProfilePath(const base::FilePath& root,
                                                      const ImportSource& source,
                                                      std::string_view dir) {
  if (root.empty()) {
    return std::nullopt;
  }
  const base::FilePath data = ImportSourceDir(root, source);
  if (source.engine == ImportEngine::kFirefox) {
    // Only a profile the browser's own list names, never a path made from the payload.
    for (const FirefoxProfile& p : ReadFirefoxProfiles(data)) {
      if (p.dir == dir) {
        return p.path;
      }
    }
    return std::nullopt;
  }
  if (std::optional<base::FilePath> path = ProfilePathIn(data, dir)) {
    return path;
  }
  return dir == "Default" && HasData(data) ? std::optional<base::FilePath>(data) : std::nullopt;
}

std::string ImportSourceKeyProfile(const ImportSource& source, std::string_view dir) {
  // A channel's key is "<channel>:<folder>" (ChromeImportKeyProfile); two colons are never one of those.
  return base::StrCat({source.key, "::", EscapeImportKeyDir(dir)});
}

}  // namespace clu
