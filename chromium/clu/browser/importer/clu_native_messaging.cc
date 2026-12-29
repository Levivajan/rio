// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_native_messaging.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "clu/browser/importer/clu_import_detect.h"
#include "clu/browser/importer/clu_import_sources.h"

namespace clu {

namespace {

constexpr char kFolder[] = "NativeMessagingHosts";
constexpr size_t kMaxManifestBytes = 256 * 1024;
constexpr size_t kMaxManifests = 500;

// The Web Store ids of password managers that have a desktop app.
constexpr std::string_view kPasswordManagers[] = {
    "aeblfdkhhhdcdjpifhhbdiojplfjncoa",  // 1Password
    "nngceckbapebfimnlniiiahkandclblb",  // Bitwarden
    "ghmbeldphafepmbegfdlkpapadhbakde",  // Proton Pass
    "oboonakemofpalcgghocfoadofidjkkk",  // KeePassXC
    "kmcfomidfpdkfieipokbalgegidffkal",  // Enpass
    "fdjamakpfbbddfjaooikfcpapjohcfmg",  // Dashlane
    "hdokiejnpimakedhajhdlcegeplioahd",  // LastPass
    "eiaeiblijfjekdanodkjadfinkhbfgcd",  // NordPass
    "bfogiafebfohielmmehodmfbbebbbpei",  // Keeper
    "pnlccmojcmeohlpggmfnbbiapkmbliob",  // RoboForm
    "pejdijmoenmkgeppbflobdenhhabjlaj",  // iCloud Passwords
};

bool IsManifest(const base::FilePath& file) {
  std::string json;
  return base::ReadFileToStringWithMaxSize(file, &json, kMaxManifestBytes) && IsPasswordManagerManifest(json);
}

}  // namespace

bool IsPasswordManagerManifest(std::string_view json) {
  const std::optional<base::Value> data = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::ListValue* origins = data && data->is_dict() ? data->GetDict().FindList("allowed_origins") : nullptr;
  if (!origins) {
    return false;
  }
  return std::ranges::any_of(*origins, [](const base::Value& origin) {
    return origin.is_string() && std::ranges::any_of(kPasswordManagers, [&](std::string_view id) {
             return origin.GetString() == base::StrCat({"chrome-extension://", id, "/"});
           });
  });
}

std::vector<base::FilePath> NativeMessagingFolders(const base::FilePath& root,
                                                   const std::vector<std::string>& imported,
                                                   bool system) {
  std::vector<base::FilePath> out;
  if (system) {
    // Chromium itself reads its own system folder.
    out.emplace_back("/Library/Google/Chrome/NativeMessagingHosts");
    out.emplace_back("/Library/Microsoft/Edge/NativeMessagingHosts");
    out.emplace_back("/Library/Application Support/BraveSoftware/Brave-Browser/NativeMessagingHosts");
  }
  if (root.empty()) {
    return out;
  }
  for (const std::string& key : imported) {
    if (key == "chrome") {
      out.push_back(ChromeDataDir(root).Append(kFolder));
    } else if (key == "arc") {
      out.push_back(SidebarUserDataDir(root).Append(kFolder));
    } else if (const ImportSource* source = FindImportSource(key);
               source && source->engine == ImportEngine::kChromium) {
      out.push_back(ImportSourceDir(root, *source).Append(kFolder));
    }
  }
  return out;
}

int LinkNativeMessagingHosts(const base::FilePath& dest, const std::vector<base::FilePath>& folders) {
  // Name to the manifest it links to.
  std::map<base::FilePath, base::FilePath> wanted;
  for (const base::FilePath& folder : folders) {
    base::FileEnumerator files(folder, /*recursive=*/false, base::FileEnumerator::FILES, "*.json");
    for (base::FilePath file = files.Next(); !file.empty() && wanted.size() < kMaxManifests; file = files.Next()) {
      if (!wanted.contains(file.BaseName()) && IsManifest(file)) {
        wanted.emplace(file.BaseName(), file);
      }
    }
  }
  int linked = 0;
  std::vector<base::FilePath> stale;
  base::FileEnumerator have(dest, /*recursive=*/false,
                            base::FileEnumerator::FILES | base::FileEnumerator::SHOW_SYM_LINKS);
  for (base::FilePath file = have.Next(); !file.empty(); file = have.Next()) {
    base::FilePath target;
    if (!base::ReadSymbolicLink(file, &target)) {
      // The user's own manifest.
      wanted.erase(file.BaseName());
      continue;
    }
    const auto it = wanted.find(file.BaseName());
    if (it != wanted.end() && it->second == target) {
      ++linked;
      wanted.erase(it);
    } else if (target.DirName().BaseName().value() == kFolder) {
      // One of Rio's links: its app is gone, or another folder has the name now.
      stale.push_back(file);
    } else {
      wanted.erase(file.BaseName());
    }
  }
  for (const base::FilePath& file : stale) {
    base::DeleteFile(file);
  }
  if (wanted.empty() || !base::CreateDirectory(dest)) {
    return linked;
  }
  for (const auto& [name, target] : wanted) {
    linked += base::CreateSymbolicLink(target, dest.Append(name)) ? 1 : 0;
  }
  return linked;
}

}  // namespace clu
