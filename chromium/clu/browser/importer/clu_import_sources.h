// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_IMPORT_SOURCES_H_
#define CLU_BROWSER_IMPORTER_CLU_IMPORT_SOURCES_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "clu/browser/importer/clu_import_detect.h"

// The browsers `import.run` with source "browser" reads, one row each: where its data is, how it is laid out and which
// keychain item holds its key. One reader serves every Chromium-based one (Google Chrome and the sidebar file keep
// their own commands), one serves Firefox and the browsers built on it. The keys name a browser in the contract and in
// code only; the interface never shows one. Paths resolve under the import root.
// Detection checks that folders and files exist and reads the profile lists; nothing else is read before an import.
// Blocking.
namespace clu {

enum class ImportEngine { kChromium, kFirefox };

struct ImportSource {
  // The import.detect and import.run key.
  const char* key;
  ImportEngine engine;
  // The data folder under Library/Application Support.
  const char* folder;
  // The keychain item its passwords and cookies are sealed with; null for Firefox, whose passwords have a key of
  // their own (clu_firefox_logins.h).
  const char* keychain_service;
  const char* keychain_account;
};

struct ImportSourceProfile {
  std::string dir;
  std::string name;
  bool has_bookmarks = false;
  bool has_history = false;
  // A saved session, so its open tabs can come over.
  bool has_tabs = false;
  // Saved passwords that can be read directly.
  bool has_passwords = false;
  // Spaces of the browser's own (clu_space_files.h).
  bool has_spaces = false;

  bool operator==(const ImportSourceProfile&) const = default;
};

struct ImportSourceDetection {
  std::string key;
  ImportEngine engine = ImportEngine::kChromium;
  std::vector<ImportSourceProfile> profiles;
  // When its history or profile list last changed, epoch ms; 0 when nothing says.
  int64_t last_used_at = 0;

  bool operator==(const ImportSourceDetection&) const = default;
};

const std::vector<ImportSource>& ImportSources();
// Null for a key no source has.
const ImportSource* FindImportSource(std::string_view key);

base::FilePath ImportSourceDir(const base::FilePath& root, const ImportSource& source);

// The keys of the sources whose data folder is there; looks at nothing inside them.
std::vector<std::string> ImportSourcesSeen(const base::FilePath& root);

// The sources with a profile that holds data, the one used last first.
std::vector<ImportSourceDetection> DetectImportSources(const base::FilePath& root);

// The folder of the source's profile `dir`, when the source has one spelled exactly so. A browser that keeps its one
// profile right in the data folder (an older Opera) has it as "Default".
std::optional<base::FilePath> ImportSourceProfilePath(const base::FilePath& root,
                                                      const ImportSource& source,
                                                      std::string_view dir);

// The profile part of this source's import-map keys, so no two browsers' profiles share one.
std::string ImportSourceKeyProfile(const ImportSource& source, std::string_view dir);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_IMPORT_SOURCES_H_
