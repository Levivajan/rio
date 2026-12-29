// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_service.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>

#include "base/barrier_callback.h"
#include "base/command_line.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/default_clock.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/chrome_paths.h"
#include "clu/browser/importer/clu_arc_keychain.h"
#include "clu/browser/importer/clu_bookmark_tree.h"
#include "clu/browser/importer/clu_browser_export.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_chrome_history.h"
#include "clu/browser/importer/clu_firefox_files.h"
#include "clu/browser/importer/clu_firefox_logins.h"
#include "clu/browser/importer/clu_import_plan.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "clu/browser/importer/clu_import_sources.h"
#include "clu/browser/importer/clu_native_messaging.h"
#include "clu/browser/importer/clu_session_file.h"
#include "clu/browser/importer/clu_site_data.h"
#include "clu/browser/importer/clu_site_storage.h"
#include "clu/browser/importer/clu_sidebar_tweaks.h"
#include "clu/browser/importer/clu_space_files.h"
#include "clu/browser/model/clu_archive_rules.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_store.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_prefs.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/site/clu_site_profile.h"
#include "clu/browser/site/clu_site_service.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/url_row.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_switches.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_constants.h"
#include "net/cookies/cookie_inclusion_status.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_partition_key.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "third_party/boringssl/src/include/openssl/mem.h"
#include "url/gurl.h"
#include "url/third_party/mozilla/url_parse.h"

namespace clu {

namespace {

// Import map sources in each profile's clu.db, and the key prefix of Local State's map.
constexpr char kChromeSource[] = "chrome";
constexpr char kChromeHistorySource[] = "chrome-history";
constexpr char kSidebarSource[] = "sidebar";
// The spaces of the other browsers with one (clu_space_files.h): apart from the sidebar file's, so replacing that import
// forgets none of them.
constexpr char kBrowserSpacesSource[] = "browser-spaces";
constexpr char kSidebarHistorySource[] = "sidebar-history";
constexpr char kNoProfile[] = "no such Chrome profile";
constexpr char kCannotFinish[] = "The import couldn’t finish.";
constexpr char kTooManySpaces[] =
    "Rio can’t hold that many spaces. Delete some spaces and try again.";
constexpr char kTooManyProfiles[] =
    "Rio can’t hold that many profiles. Delete a profile and try again.";

// Hidden checks point the import at the fixture folder with this switch; the keychain is then never asked.
constexpr char kImportRootSwitch[] = "rio-import-root";
// Extensions past this count are not listed.
constexpr size_t kMaxExtensions = 500;

constexpr base::TaskTraits kBlocking = {
    base::MayBlock(), base::TaskPriority::USER_VISIBLE,
    base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};

std::string NewId() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

std::vector<std::string> KeysOf(const std::vector<ImportNode>& nodes) {
  std::vector<std::string> keys;
  keys.reserve(nodes.size());
  for (const ImportNode& node : nodes) {
    keys.push_back(node.key);
  }
  return keys;
}

// Local State's import map: {"sidebar|profile:<key>": profile id, "sidebar|space:<key>": space id}.
std::string MapKey(std::string_view key, std::string_view source = kSidebarSource) {
  return base::StrCat({source, "|", key});
}

std::optional<std::string> MappedId(std::string_view key, std::string_view source = kSidebarSource) {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  const std::string* id =
      local_state ? local_state->GetDict(kCluImportMapPref).FindString(MapKey(key, source))
                  : nullptr;
  return id ? std::optional<std::string>(*id) : std::nullopt;
}

void Remember(std::string_view key, const std::string& id, std::string_view source = kSidebarSource) {
  if (PrefService* local_state =
          g_browser_process ? g_browser_process->local_state() : nullptr) {
    ScopedDictPrefUpdate update(local_state, kCluImportMapPref);
    update->Set(MapKey(key, source), id);
  }
}

// A Chromium profile's bookmarks: the ones on this Mac, then the account's ("AccountBookmarks", which a browser signed in
// without sync keeps apart), in one folder. An error only when neither file reads.
BookmarksResult ReadChromiumBookmarks(const base::FilePath& profile, const std::string& key_profile) {
  BookmarksResult all;
  all.error = kBookmarksDamaged;
  for (const char* name : {"Bookmarks", "AccountBookmarks"}) {
    const base::FilePath file = profile.Append(name);
    std::string text;
    if (!base::PathExists(file) || base::IsLink(file) ||
        !base::ReadFileToStringWithMaxSize(file, &text, kMaxBookmarksBytes)) {
      continue;
    }
    // Both files give their roots the same names, so the account's get keys of their own.
    const bool account = !all.error;
    BookmarksResult read = ParseChromeBookmarks(
        text, name == std::string_view("Bookmarks") ? key_profile : base::StrCat({key_profile, "/account"}));
    if (read.error) {
      continue;
    }
    if (!account || all.nodes.empty()) {
      read.skipped += all.skipped;
      AppendSkippedItems(read.skipped_items, std::move(all.skipped_items));
      all = std::move(read);
      continue;
    }
    if (read.nodes.empty()) {
      continue;
    }
    // Its folders join the first file's top folder.
    const std::string top = all.nodes.front().key;
    const std::string own = read.nodes.front().key;
    for (size_t i = 1; i < read.nodes.size(); ++i) {
      if (read.nodes[i].parent_key == own) {
        read.nodes[i].parent_key = top;
      }
      all.nodes.push_back(std::move(read.nodes[i]));
    }
    all.bookmarks += read.bookmarks;
    all.folders += read.folders;
    all.skipped += read.skipped;
    AppendSkippedItems(all.skipped_items, std::move(read.skipped_items));
  }
  return all;
}

// How a source's profile files are laid out.
enum class ProfileLayout { kChromium, kFirefox, kSystem, kFile };

ProfileLayout LayoutOf(const ChromeImportRequest& request) {
  switch (request.origin) {
    case ImportOrigin::kChrome:
      return ProfileLayout::kChromium;
    case ImportOrigin::kBrowser:
      return FindImportSource(request.browser)->engine == ImportEngine::kFirefox ? ProfileLayout::kFirefox
                                                                                 : ProfileLayout::kChromium;
    case ImportOrigin::kFile:
      return ProfileLayout::kFile;
    case ImportOrigin::kSystem:
      return ProfileLayout::kSystem;
  }
}

// The profile part of the import's map keys.
std::string KeyProfileOf(const ChromeImportRequest& request) {
  switch (request.origin) {
    case ImportOrigin::kChrome:
      return ChromeImportKeyProfile(request.channel, request.profile_dir);
    case ImportOrigin::kBrowser:
      return ImportSourceKeyProfile(*FindImportSource(request.browser), request.profile_dir);
    case ImportOrigin::kFile:
      return "file::";
    case ImportOrigin::kSystem:
      return "system::";
  }
}

struct ProfileRead {
  bool found = false;
  base::FilePath dir;
  BookmarksResult bookmarks;
  OpenTabsResult tabs;
  // kFile: everything the file holds.
  BrowserExport exported;
  // The browser's own spaces, when they were asked for.
  SidebarPlan spaces;
  // The containers `tabs` uses; those of `spaces` are in there.
  std::vector<SidebarContainerPlan> containers;
};

ProfileRead ReadProfile(base::FilePath root,
                        ChromeImportRequest request,
                        int64_t now_ms,
                        base::FilePath temp_root) {
  ProfileRead read;
  const std::string key_profile = KeyProfileOf(request);
  const ProfileLayout layout = LayoutOf(request);
  if (layout == ProfileLayout::kFile) {
    read.found = true;
    read.exported = ReadBrowserExport(request.file, key_profile, now_ms);
    read.bookmarks = std::move(read.exported.bookmarks);
    return read;
  }
  if (layout == ProfileLayout::kSystem) {
    read.found = CheckSystemBrowser(root) == SystemBrowserAccess::kReadable;
    read.dir = SystemBrowserDir(root);
    if (read.found && request.bookmarks) {
      read.bookmarks = ReadSystemBrowserBookmarks(read.dir, key_profile);
    }
    return read;
  }
  const std::optional<base::FilePath> dir =
      request.origin == ImportOrigin::kChrome
          ? ChromeProfilePath(root, request.profile_dir, request.channel)
          : ImportSourceProfilePath(root, *FindImportSource(request.browser), request.profile_dir);
  if (!dir) {
    return read;
  }
  read.found = true;
  read.dir = *dir;
  const bool firefox = layout == ProfileLayout::kFirefox;
  if (request.bookmarks) {
    read.bookmarks = firefox ? ReadFirefoxBookmarks(*dir, key_profile, temp_root) : ReadChromiumBookmarks(*dir, key_profile);
    if (request.origin != ImportOrigin::kChrome && !read.bookmarks.nodes.empty()) {
      read.bookmarks.nodes.front().title = kImportedBookmarksTitle;
    }
  }
  bool holds_tabs = false;
  if (request.spaces) {
    const ImportSource& source = *FindImportSource(request.browser);
    read.spaces = ReadBrowserSpaces(root, source, *dir, key_profile, temp_root);
    LimitArchive(read.spaces.archive, now_ms, kArchiveRetentionMs, kArchiveMaxRows, read.spaces.skipped.archive,
                 read.spaces.skipped_items);
    holds_tabs = !read.spaces.error && SpacesHoldOpenTabs(source);
  }
  // The open tabs are the spaces' Today tabs already.
  if (request.tabs && !holds_tabs) {
    read.tabs = firefox ? ReadFirefoxTabs(*dir, key_profile) : ReadOpenTabs(*dir, key_profile);
    if (firefox && !read.tabs.tabs.empty()) {
      read.containers = ReadFirefoxContainers(*dir);
      std::erase_if(read.containers, [&](const SidebarContainerPlan& c) {
        return !std::ranges::contains(read.tabs.tabs, c.id, &ImportNode::source_container);
      });
    }
  }
  return read;
}

HistoryReadResult ReadProfileHistory(ProfileLayout layout,
                                     base::FilePath dir,
                                     int64_t now_ms,
                                     base::FilePath temp_root) {
  switch (layout) {
    case ProfileLayout::kFirefox:
      return ReadFirefoxHistory(dir, now_ms, temp_root);
    case ProfileLayout::kSystem:
      return ReadSystemBrowserHistory(dir, now_ms, temp_root);
    case ProfileLayout::kChromium:
    case ProfileLayout::kFile:
      return ReadChromeHistory(dir.Append("History"), now_ms, temp_root);
  }
}

// Firefox keeps its cookies in the open; its passwords open with a key of the profile's own.
struct FirefoxSecrets {
  ProfileSecrets secrets;
  bool locked = false;
};

FirefoxSecrets ReadFirefoxSecrets(base::FilePath dir,
                                  bool passwords,
                                  bool cookies,
                                  int64_t now_ms,
                                  base::FilePath temp_root) {
  FirefoxSecrets read;
  if (passwords) {
    FirefoxLogins found = ReadFirefoxLogins(dir, temp_root, &read.secrets.skips);
    read.secrets.logins = std::move(found.logins);
    read.locked = found.locked;
  }
  if (cookies) {
    read.secrets.cookies = ReadFirefoxCookies(dir, now_ms, temp_root, &read.secrets.skips);
  }
  return read;
}

struct SidebarRead {
  bool found = false;
  SidebarPlan plan;
  SidebarArchive archive;
  SidebarSettings settings;
};

// Local State in the other browser's User Data keeps each profile folder's name (profile.info_cache.<dir>.name):
// the names its spaces' profiles have there become the Rio profiles' names. Missing or junk names stay
// empty.
constexpr size_t kMaxSourceLocalStateBytes = 4 * 1024 * 1024;

void ReadSourceProfileNames(const base::FilePath& root, SidebarPlan& plan) {
  std::string text;
  if (!base::ReadFileToStringWithMaxSize(
          SidebarUserDataDir(root).Append("Local State"), &text,
          kMaxSourceLocalStateBytes)) {
    return;
  }
  const std::optional<base::Value> state =
      base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  const base::DictValue* cache =
      state && state->is_dict()
          ? state->GetDict().FindDictByDottedPath("profile.info_cache")
          : nullptr;
  if (!cache) {
    return;
  }
  for (SidebarProfilePlan& p : plan.profiles) {
    const std::optional<base::FilePath> dir = SidebarProfileDir(root, p.key);
    const base::DictValue* info =
        dir ? cache->FindDict(dir->BaseName().AsUTF8Unsafe()) : nullptr;
    if (info) {
      p.name = ImportTitle(info->Find("name"));
    }
  }
}

// StorableArchiveItems.json beside the sidebar file; a browser that never archived a tab has none.
SidebarArchive ReadArchive(const base::FilePath& root, int64_t now_ms) {
  SidebarArchive archive;
  const base::FilePath file = SidebarFilePath(root).DirName().Append("StorableArchiveItems.json");
  if (!base::PathExists(file) || base::IsLink(file)) {
    return archive;
  }
  std::string text;
  if (!base::ReadFileToStringWithMaxSize(file, &text, kMaxSidebarBytes)) {
    archive.unreadable = true;
    return archive;
  }
  return ParseSidebarArchive(text, now_ms, kArchiveRetentionMs, kArchiveMaxRows);
}

// The source's own settings that Rio has too: its preferences in the home folder's Library, and StorableWindows.json
// beside the sidebar file. A missing or odd file gives none.
SidebarSettings ReadSidebarSettings(const base::FilePath& root) {
  constexpr size_t kMaxPreferences = 8 * 1024 * 1024;
  std::string preferences;
  const base::FilePath plist =
      root.Append("Library").Append("Preferences").Append("company.thebrowser.Browser.plist");
  if (base::IsLink(plist) || !base::ReadFileToStringWithMaxSize(plist, &preferences, kMaxPreferences)) {
    preferences.clear();
  }
  std::string windows;
  const base::FilePath file = SidebarFilePath(root).DirName().Append("StorableWindows.json");
  if (base::IsLink(file) || !base::ReadFileToStringWithMaxSize(file, &windows, kMaxSidebarBytes)) {
    windows.clear();
  }
  return ParseSidebarSettings(base::as_byte_span(preferences), windows);
}

SidebarRead ReadSidebar(base::FilePath root, bool archive, int64_t now_ms) {
  SidebarRead read;
  if (!HasSidebarFile(root)) {
    return read;
  }
  read.found = true;
  const base::FilePath file = SidebarFilePath(root);
  base::File::Info info;
  if (!base::GetFileInfo(file, &info)) {
    read.plan.error = kSidebarUnreadable;
    return read;
  }
  // Refused without reading it.
  if (info.size > static_cast<int64_t>(kMaxSidebarBytes)) {
    read.plan.error = kSidebarTooLarge;
    return read;
  }
  std::string text;
  if (!base::ReadFileToStringWithMaxSize(file, &text, kMaxSidebarBytes)) {
    read.plan.error = kSidebarUnreadable;
    return read;
  }
  read.plan = ParseSidebarFile(text);
  if (!read.plan.error) {
    ReadSourceProfileNames(root, read.plan);
    read.settings = ReadSidebarSettings(root);
    if (archive) {
      read.archive = ReadArchive(root, now_ms);
    }
  }
  return read;
}

// The first rows of a list as the sidebar shows them; what is in a closed folder stays out of sight.
std::vector<SidebarSpacePreview::Row> PreviewRows(const std::vector<ImportNode>& nodes) {
  constexpr size_t kMaxRows = 40;
  std::vector<SidebarSpacePreview::Row> rows;
  // An open folder's depth, by its key.
  std::map<std::string, int> open;
  for (const ImportNode& n : nodes) {
    int depth = 0;
    if (!n.parent_key.empty()) {
      const auto it = open.find(n.parent_key);
      if (it == open.end()) {
        continue;
      }
      depth = it->second + 1;
    }
    if (rows.size() >= kMaxRows) {
      break;
    }
    if (n.folder && !n.collapsed) {
      open.emplace(n.key, depth);
    }
    rows.push_back({.title = n.title_override.value_or(n.title), .folder = n.folder, .depth = depth, .icon = n.icon});
  }
  return rows;
}

SidebarPreview ReadPreview(base::FilePath root) {
  SidebarPreview preview;
  const SidebarRead read = ReadSidebar(root, /*archive=*/false, /*now_ms=*/0);
  if (!read.found) {
    preview.error = kSidebarUnreadable;
    return preview;
  }
  preview.error = read.plan.error;
  for (const SidebarSpacePlan& s : read.plan.spaces) {
    SidebarSpacePreview space;
    space.key = s.key;
    space.name = s.name;
    space.emoji = s.emoji;
    space.pinned = static_cast<int>(std::ranges::count_if(s.pinned, [](const ImportNode& n) { return !n.folder; }));
    space.today = static_cast<int>(s.today.size());
    space.profile_key = s.profile_key;
    space.theme = s.theme;
    space.pinned_rows = PreviewRows(s.pinned);
    space.today_rows = PreviewRows(s.today);
    preview.spaces.push_back(std::move(space));
  }
  for (const SidebarProfilePlan& p : read.plan.profiles) {
    SidebarProfilePreview profile{.key = p.key, .name = p.name};
    for (const ImportNode& n : p.favorites) {
      if (profile.favorites.size() < static_cast<size_t>(kMaxFavorites)) {
        profile.favorites.push_back(n.title_override.value_or(n.title));
      }
    }
    preview.profiles.push_back(std::move(profile));
  }
  return preview;
}

// `ask_apps`: LaunchServices is asked which Chrome channels are installed (only against the real home folder).
ImportDetection DetectAll(base::FilePath root, bool ask_apps) {
  ImportDetection detection;
  detection.chrome = DetectChrome(
      root, ask_apps ? InstalledChromeApps() : std::vector<ChromeChannel>());
  detection.sources = DetectImportSources(root);
  detection.system = CheckSystemBrowser(root);
  detection.sidebar = HasSidebarFile(root);
  detection.chrome_seen = !detection.chrome.profiles.empty();
  for (const ImportSourceDetection& source : detection.sources) {
    detection.browsers_seen.push_back(source.key);
  }
  detection.system_seen = detection.system != SystemBrowserAccess::kNone;
  detection.other_seen = !detection.browsers_seen.empty() || detection.system_seen;
  return detection;
}

// Opens nothing in another browser's folder: only whether the folders, and the sidebar file, are there.
ImportDetection DetectFolders(base::FilePath root) {
  ImportDetection detection;
  if (root.empty()) {
    return detection;
  }
  detection.sidebar = HasSidebarFile(root);
  detection.chrome_seen = base::DirectoryExists(ChromeDataDir(root));
  detection.browsers_seen = ImportSourcesSeen(root);
  detection.system_seen = base::DirectoryExists(SystemBrowserDir(root));
  detection.other_seen = !detection.browsers_seen.empty() || detection.system_seen;
  return detection;
}

// History copies go under Rio's own data folder, never the system temp folder, so a copy a quit left behind is
// within what Rio owns and is swept at the next start.
base::FilePath TempRoot() {
  base::FilePath dir;
  return base::PathService::Get(chrome::DIR_USER_DATA, &dir)
             ? dir.Append(kImportTempDirName)
             : base::FilePath();
}

// Reads of Chrome's History run here, in order after the sweep. Shutdown waits for a read that started, so its copy
// is always removed.
scoped_refptr<base::SequencedTaskRunner> HistoryRunner() {
  return ImportFileRunner();
}

// A sidebar profile's History, found and read off the UI thread; nullopt when the profile has no History file.
std::optional<HistoryReadResult> ReadSidebarHistory(const base::FilePath& root,
                                                    const std::string& key,
                                                    int64_t now_ms,
                                                    const base::FilePath& temp_root) {
  const std::optional<base::FilePath> path = SidebarHistoryPath(root, key);
  if (!path) {
    return std::nullopt;
  }
  return ReadChromeHistory(*path, now_ms, temp_root);
}

// A source profile's bookmarks, default search engine and Web Store extensions, read off the UI thread.
using SidebarSearchEngine = ImportedSearchEngine;

struct SidebarExtrasRead {
  BookmarksResult bookmarks;
  std::optional<SidebarSearchEngine> search_engine;
  std::vector<SidebarExtension> extensions;
  std::vector<SiteTweak> tweaks;
};

// A Web Store id: 32 letters a to p.
bool IsExtensionId(std::string_view id) {
  return id.size() == 32 &&
         std::all_of(id.begin(), id.end(), [](char c) { return c >= 'a' && c <= 'p'; });
}

// "__MSG_appName__" from the extension's default locale (or English); the raw name otherwise.
std::string ExtensionName(const base::FilePath& dir, const base::DictValue& manifest) {
  const std::string* name = manifest.FindString("name");
  if (!name) {
    return std::string();
  }
  if (!name->starts_with("__MSG_") || !name->ends_with("__") || name->size() <= 8) {
    return *name;
  }
  const std::string key = base::ToLowerASCII(name->substr(6, name->size() - 8));
  const std::string* locale = manifest.FindString("default_locale");
  for (const std::string& l : {locale ? *locale : std::string("en"), std::string("en")}) {
    if (l.empty() || l.find_first_of("/\\.") != std::string::npos) {
      continue;
    }
    std::optional<base::DictValue> messages =
        ReadJsonDict(dir.Append("_locales").AppendASCII(l).Append("messages.json"));
    if (!messages) {
      continue;
    }
    for (const auto [k, v] : *messages) {
      const std::string* text = v.is_dict() ? v.GetDict().FindString("message") : nullptr;
      if (text && base::ToLowerASCII(k) == key) {
        return *text;
      }
    }
  }
  return std::string();
}

// The newest installed version folder of an extension: <profile>/Extensions/<id>/<version>.
std::optional<base::FilePath> ExtensionDir(const base::FilePath& profile, const std::string& id) {
  base::FileEnumerator versions(profile.Append("Extensions").AppendASCII(id), false,
                                base::FileEnumerator::DIRECTORIES);
  std::optional<base::FilePath> last;
  for (base::FilePath p = versions.Next(); !p.empty(); p = versions.Next()) {
    if (!last || p.BaseName().value() > last->BaseName().value()) {
      last = p;
    }
  }
  return last;
}

void ReadExtensions(const base::FilePath& profile, const base::DictValue& prefs,
                    std::vector<SidebarExtension>& out) {
  const base::DictValue* settings = prefs.FindDictByDottedPath("extensions.settings");
  if (!settings) {
    return;
  }
  for (const auto [id, entry] : *settings) {
    if (out.size() >= kMaxExtensions || !IsExtensionId(id) || !entry.is_dict()) {
      continue;
    }
    const base::DictValue& e = entry.GetDict();
    // Web Store installs only: location 1 is an internal (store) install; component and policy ones stay behind.
    if (!e.FindBool("from_webstore").value_or(false) && e.FindInt("location").value_or(0) != 1) {
      continue;
    }
    if (std::any_of(out.begin(), out.end(), [&](const SidebarExtension& x) { return x.id == id; })) {
      continue;
    }
    std::string name;
    const std::optional<base::FilePath> dir = ExtensionDir(profile, id);
    if (const base::DictValue* manifest = e.FindDict("manifest")) {
      name = ExtensionName(dir.value_or(base::FilePath()), *manifest);
    }
    if (name.empty() && dir) {
      if (std::optional<base::DictValue> manifest = ReadJsonDict(dir->Append("manifest.json"))) {
        name = ExtensionName(*dir, *manifest);
      }
    }
    // Junk names are cut to a row's worth.
    out.push_back({.id = id, .name = name.empty() ? id : name.substr(0, 200)});
  }
}

SidebarExtrasRead ReadSidebarExtras(const base::FilePath& root,
                                    const std::string& key,
                                    SidebarImportOptions options,
                                    const base::FilePath& temp_root) {
  SidebarExtrasRead read;
  if (options.tweaks) {
    read.tweaks = ReadSidebarTweaks(root, temp_root);
  }
  const std::optional<base::FilePath> dir = SidebarProfileDir(root, key);
  if (!dir || !base::DirectoryExists(*dir)) {
    return read;
  }
  if (options.bookmarks) {
    // A profile with no bookmarks file has none to bring, and no error.
    if (BookmarksResult found = ReadChromiumBookmarks(*dir, "sidebar-bookmarks:" + key); !found.error) {
      read.bookmarks = std::move(found);
      if (!read.bookmarks.nodes.empty()) {
        read.bookmarks.nodes.front().title = kImportedBookmarksTitle;
      }
    }
  }
  if (!options.search_engine && !options.extensions) {
    return read;
  }
  std::optional<base::DictValue> prefs = ReadJsonDict(dir->Append("Preferences"));
  if (options.search_engine && prefs) {
    read.search_engine = ReadDefaultSearchEngine(*prefs);
  }
  if (options.extensions) {
    // Chromium keeps extension settings in Secure Preferences on macOS, in Preferences elsewhere.
    for (const char* file : {"Secure Preferences", "Preferences"}) {
      std::optional<base::DictValue> p =
          file == std::string_view("Preferences") ? std::move(prefs) : ReadJsonDict(dir->Append(file));
      if (p) {
        ReadExtensions(*dir, *p, read.extensions);
      }
    }
  }
  return read;
}

// A source profile's Login Data and Cookies, read from copies (the other browser may be running and hold them open;
// its files are only read).
ProfileSecrets ReadSidebarSecrets(const base::FilePath& root,
                                  const std::string& key,
                                  const SafeStorageKey& aes_key,
                                  SidebarImportOptions options,
                                  int64_t now_ms,
                                  const base::FilePath& temp_root) {
  const std::optional<base::FilePath> profile = SidebarProfileDir(root, key);
  if (!profile) {
    return ProfileSecrets();
  }
  return ReadProfileSecrets(*profile, aes_key, options.passwords, options.cookies, ToChromeTime(now_ms), temp_root);
}

base::Time FromChromeUs(int64_t us) {
  return us > 0 ? base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(us)) : base::Time();
}

net::CookieSameSite SameSiteOf(int v) {
  switch (v) {
    case 0:
      return net::CookieSameSite::NO_RESTRICTION;
    case 1:
      return net::CookieSameSite::LAX_MODE;
    case 2:
      return net::CookieSameSite::STRICT_MODE;
    default:
      return net::CookieSameSite::UNSPECIFIED;
  }
}

net::CookiePriority PriorityOf(int v) {
  return v == 0 ? net::COOKIE_PRIORITY_LOW : v == 2 ? net::COOKIE_PRIORITY_HIGH : net::COOKIE_PRIORITY_MEDIUM;
}

password_manager::StoredCredential ToCredential(SidebarLogin& login) {
  password_manager::StoredCredential form;
  form.scheme = password_manager::PasswordForm::Scheme::kHtml;
  form.signon_realm = login.signon_realm;
  form.url = GURL(login.origin_url);
  form.action = GURL(login.action_url);
  form.username_element = base::UTF8ToUTF16(login.username_element);
  form.password_element = base::UTF8ToUTF16(login.password_element);
  // PasswordStore::AddLogins CHECKs that a never-save form has no username or password.
  if (!login.blocked_by_user) {
    form.username_value = base::UTF8ToUTF16(login.username);
    form.password_value = password_manager::PasswordString(base::UTF8ToUTF16(login.password));
  }
  OPENSSL_cleanse(login.password.data(), login.password.size());
  login.password.clear();
  form.date_created = FromChromeUs(login.date_created);
  form.date_password_modified = form.date_created;
  form.blocked_by_user = login.blocked_by_user;
  form.type = password_manager::PasswordForm::Type::kImported;
  form.in_store = password_manager::PasswordForm::Store::kProfileStore;
  return form;
}

password_manager::PasswordStoreInterface* g_password_store_for_testing = nullptr;

// What AddLogins did with the logins it was given.
struct AddedLogins {
  int added = 0;
  // The store couldn't say what it holds, so these didn't go in.
  int dropped = 0;
  // The profile is going away before the store answered; the import can't go on.
  bool profile_gone = false;
};

// Adds the forms whose primary key (realm, url, username and fields) the store doesn't hold yet. LoginDatabase
// replaces a login it already has, so adding those would put the other browser's older password over Rio's. A store
// that shuts down never answers, so the profile going away answers instead. `done` is posted, never run inside the
// store's reply or the profile's notification, so its owner may delete the adder from it.
class LoginsAdder : public password_manager::PasswordStoreConsumer, public ProfileObserver {
 public:
  LoginsAdder(Profile* profile,
              scoped_refptr<password_manager::PasswordStoreInterface> store,
              std::vector<password_manager::StoredCredential> forms,
              base::OnceCallback<void(AddedLogins)> done)
      : store_(std::move(store)), forms_(std::move(forms)), done_(std::move(done)) {
    profile_observation_.Observe(profile);
  }
  LoginsAdder(const LoginsAdder&) = delete;
  LoginsAdder& operator=(const LoginsAdder&) = delete;
  ~LoginsAdder() override = default;

  void Start() { store_->GetAllLogins(weak_factory_.GetWeakPtr()); }

  // password_manager::PasswordStoreConsumer:
  void OnGetPasswordStoreResultsOrErrorFrom(
      password_manager::PasswordStoreInterface* store,
      base::expected<std::vector<password_manager::StoredCredential>, password_manager::PasswordStoreBackendError>
          results_or_error) override {
    using Key = std::tuple<std::string, GURL, std::u16string, std::u16string, std::u16string>;
    const auto key_of = [](const password_manager::StoredCredential& form) {
      return Key(form.signon_realm, form.url, form.username_element, form.username_value, form.password_element);
    };
    // A store that can't say what it holds gets nothing, so none of the user's logins is overwritten; they count as
    // dropped.
    if (!results_or_error.has_value()) {
      Answer(AddedLogins{.dropped = static_cast<int>(forms_.size())});
      return;
    }
    std::vector<password_manager::StoredCredential> add;
    std::set<Key> have;
    for (const password_manager::StoredCredential& form : *results_or_error) {
      have.insert(key_of(form));
    }
    for (password_manager::StoredCredential& form : forms_) {
      if (have.insert(key_of(form)).second) {
        add.push_back(std::move(form));
      }
    }
    const int added = static_cast<int>(add.size());
    if (!add.empty()) {
      store_->AddLogins(std::move(add));
    }
    Answer(AddedLogins{.added = added});
  }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override { Answer(AddedLogins{.profile_gone = true}); }

 private:
  void Answer(AddedLogins added) {
    if (!done_) {
      return;
    }
    // A late reply from the store or the profile finds nothing to do.
    weak_factory_.InvalidateWeakPtrs();
    profile_observation_.Reset();
    forms_.clear();
    store_.reset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                             base::BindOnce(std::move(done_), added));
  }

  scoped_refptr<password_manager::PasswordStoreInterface> store_;
  std::vector<password_manager::StoredCredential> forms_;
  base::OnceCallback<void(AddedLogins)> done_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::WeakPtrFactory<LoginsAdder> weak_factory_{this};
};

// Writes the logins the profile's password store doesn't have yet and clears their plaintext; `done` gets how many
// went in. A login the store already has keeps Rio's copy, so a re-import adds nothing. `done` is always posted. The
// caller holds the adder (null when there is nothing to add) until `done` runs; dropping it drops `done`.
std::unique_ptr<LoginsAdder> AddLogins(Profile* profile,
                                       std::vector<SidebarLogin>& logins,
                                       base::OnceCallback<void(AddedLogins)> done) {
  std::vector<password_manager::StoredCredential> forms;
  forms.reserve(logins.size());
  for (SidebarLogin& login : logins) {
    forms.push_back(ToCredential(login));
  }
  scoped_refptr<password_manager::PasswordStoreInterface> store =
      forms.empty() ? nullptr
      : g_password_store_for_testing
          ? base::WrapRefCounted(g_password_store_for_testing)
          : ProfilePasswordStoreFactory::GetForProfile(profile, ServiceAccessType::EXPLICIT_ACCESS);
  if (!store) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                             base::BindOnce(std::move(done), AddedLogins{}));
    return nullptr;
  }
  auto adder = std::make_unique<LoginsAdder>(profile, std::move(store), std::move(forms), std::move(done));
  adder->Start();
  return adder;
}

network::mojom::CookieManager* g_cookie_manager_for_testing = nullptr;

// Sets the cookies in the cookie jar of `container_id`, or the profile's own for an empty one; `done` gets how many were
// set and how many were junk or refused.
void SetCookies(Profile* profile,
                const std::string& container_id,
                const std::vector<SidebarCookie>& rows,
                base::OnceCallback<void(int set, int bad)> done) {
  int bad = 0;
  std::vector<std::pair<std::unique_ptr<net::CanonicalCookie>, GURL>> valid;
  for (const SidebarCookie& c : rows) {
    // A partitioned cookie keeps its partition; a partition that doesn't parse is junk.
    std::optional<net::CookiePartitionKey> partition;
    if (!c.top_frame_site_key.empty()) {
      base::expected<std::optional<net::CookiePartitionKey>, std::string> key =
          net::CookiePartitionKey::FromStorage(c.top_frame_site_key, c.has_cross_site_ancestor);
      if (!key.has_value() || !key->has_value()) {
        ++bad;
        continue;
      }
      partition = std::move(key).value();
    }
    std::unique_ptr<net::CanonicalCookie> cookie = net::CanonicalCookie::FromStorage(
        c.name, c.value, c.host_key, c.path.empty() ? "/" : c.path, FromChromeUs(c.creation_utc),
        c.persistent ? FromChromeUs(c.expires_utc) : base::Time(), FromChromeUs(c.last_access_utc),
        FromChromeUs(c.creation_utc), c.secure, c.httponly, SameSiteOf(c.samesite), PriorityOf(c.priority),
        std::move(partition),
        c.secure ? net::CookieSourceScheme::kSecure : net::CookieSourceScheme::kNonSecure,
        url::PORT_UNSPECIFIED, net::CookieSourceType::kOther,
        net::CanonicalCookieFromStorageCallSite::kCookieManager);
    if (!cookie) {
      ++bad;
      continue;
    }
    // The URL the cookie is set for: its host without the domain dot, on the scheme it needs.
    GURL source(base::StrCat({c.secure ? "https://" : "http://",
                              base::TrimString(c.host_key, ".", base::TRIM_LEADING), cookie->Path()}));
    valid.emplace_back(std::move(cookie), std::move(source));
  }
  base::RepeatingCallback<void(bool)> each = base::BarrierCallback<bool>(
      valid.size(), base::BindOnce(
                        [](base::OnceCallback<void(int, int)> done, int bad, std::vector<bool> results) {
                          const int set = static_cast<int>(std::count(results.begin(), results.end(), true));
                          std::move(done).Run(set, bad + static_cast<int>(results.size()) - set);
                        },
                        std::move(done), bad));
  if (valid.empty()) {
    return;
  }
  network::mojom::CookieManager* cookies =
      g_cookie_manager_for_testing
          ? g_cookie_manager_for_testing
          : profile->GetStoragePartition(ContainerPartitionConfig(profile, container_id))
                ->GetCookieManagerForBrowserProcess();
  const net::CookieOptions options = net::CookieOptions::MakeAllInclusive();
  // A reply the pipe drops (the network service restarting) counts as refused, so the barrier always finishes.
  net::CookieInclusionStatus dropped;
  dropped.AddExclusionReason(net::CookieInclusionStatus::ExclusionReason::EXCLUDE_UNKNOWN_ERROR);
  for (const auto& [cookie, source] : valid) {
    cookies->SetCanonicalCookie(
        *cookie, source, options,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce([](base::RepeatingCallback<void(bool)> each,
                              net::CookieAccessResult access) { each.Run(access.status.IsInclude()); },
                           each),
            net::CookieAccessResult(dropped)));
  }
}

struct ArchiveRows {
  std::vector<CluModelService::ImportedArchive> rows;
  std::vector<std::pair<std::string, std::string>> mapped;
};

// Archived tabs for the archive of a space. One an earlier run brought is never brought again, so one the user deleted
// stays deleted.
ArchiveRows PlanArchiveRows(std::vector<SidebarArchiveItem> items,
                            const std::string& space_id,
                            const std::map<std::string, std::string>& import_map) {
  ArchiveRows out;
  for (SidebarArchiveItem& item : items) {
    if (import_map.contains(item.key)) {
      continue;
    }
    CluModelService::ImportedArchive row;
    row.snapshot.archive_id = NewId();
    row.snapshot.space_id = space_id;
    row.snapshot.title = std::move(item.title);
    row.snapshot.url = std::move(item.url);
    row.reason = item.automatic ? ArchiveReason::kAuto : ArchiveReason::kClose;
    row.archived_at = item.archived_at;
    out.mapped.emplace_back(std::move(item.key), row.snapshot.archive_id);
    out.rows.push_back(std::move(row));
  }
  return out;
}

// A Rio space on `profile_id` for an imported one: the one an earlier import made while it is still in that profile,
// else a new one with its name, icon and theme.
struct MadeSpace {
  std::string id;
  bool created = false;
};
base::expected<MadeSpace, SpacesError> MakeSpace(const SidebarSpacePlan& s,
                                                 const std::string& profile_id,
                                                 std::string_view source) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const std::optional<std::string> mapped = MappedId(s.key, source);
  const SpaceEntry* kept = mapped ? spaces->list().FindSpace(*mapped) : nullptr;
  if (kept && kept->profile_id == profile_id) {
    return MadeSpace{.id = kept->id};
  }
  const std::optional<std::string> name = s.name.empty() ? std::nullopt : std::optional<std::string>(s.name);
  const std::optional<std::string> color(ImportSpaceColor(spaces->list().spaces().size()));
  std::optional<SpaceIconInput> icon;
  if (s.emoji) {
    icon = SpaceIconInput{.emoji = true, .value = *s.emoji};
  } else if (s.symbol) {
    icon = SpaceIconInput{.value = *s.symbol, .symbol = true};
  }
  base::expected<std::string, SpacesError> created = spaces->CreateSpace(name, icon, color, profile_id);
  if (!created.has_value() && icon) {
    // An emoji or symbol Clu's rules refuse becomes the letter icon.
    created = spaces->CreateSpace(name, std::nullopt, color, profile_id);
  }
  if (!created.has_value()) {
    return base::unexpected(created.error());
  }
  Remember(s.key, created.value(), source);
  if (s.theme) {
    if (CluAppSettings* settings = CluAppSettings::Get()) {
      settings->SetSpaceTheme(created.value(), *s.theme);
    }
  }
  return MadeSpace{.id = created.value(), .created = true};
}

}  // namespace

// Progress tiles ---------------------------------------------------------------

std::vector<ImportStep> SidebarImportSteps(const SidebarImportOptions& options,
                                           const SidebarImportResult& result,
                                           std::string_view phase,
                                           size_t profile,
                                           size_t profiles) {
  // Every profile goes through the phases in this order; "keychain" waits for "secrets".
  constexpr std::string_view kPhases[] = {"reading", "writing", "history", "extras", "secrets", "site data"};
  const auto rank = [&](std::string_view p) {
    return std::ranges::find(kPhases, p == "keychain" ? "secrets" : p) - std::begin(kPhases);
  };
  std::vector<ImportStep> steps;
  const auto add = [&](bool wanted, const char* id, std::string_view in, int count, bool failed = false) {
    if (!wanted) {
      return;
    }
    using State = ImportStep::State;
    const auto now = rank(phase);
    const auto own = rank(in);
    const bool last = profile + 1 >= profiles;
    const State state = failed                       ? State::kFailed
                        : now > own && last          ? State::kDone
                        : now >= own || profile > 0 ? State::kWorking
                                                     : State::kWaiting;
    steps.push_back({.id = id, .state = state, .count = count});
  };
  add(!options.secrets_only, "spaces", "writing", result.spaces);
  add(options.pinned, "pinned", "writing", result.pinned);
  add(options.favorites, "favorites", "writing", result.favorites);
  add(options.today, "today", "writing", result.today);
  add(options.archive, "archive", "writing", result.archived);
  add(options.history, "history", "history", result.history);
  add(options.bookmarks, "bookmarks", "extras", result.bookmarks);
  add(options.extensions, "extensions", "extras", static_cast<int>(result.extensions.size()));
  add(options.tweaks, "tweaks", "extras", result.tweaks);
  add(options.passwords, "passwords", "secrets", result.passwords, result.secrets_denied);
  add(options.cookies, "cookies", "secrets", result.cookies, result.secrets_denied);
  add(options.autofill, "autofill", "site data", result.addresses);
  return steps;
}

std::vector<ImportStep> ProfileImportSteps(const ChromeImportRequest& request,
                                           const ChromeImportResult& result,
                                           std::string_view phase) {
  constexpr std::string_view kPhases[] = {"bookmarks", "spaces", "history", "secrets", "site data"};
  const auto rank = [&](std::string_view p) {
    return std::ranges::find(kPhases, p == "keychain" ? "secrets" : p) - std::begin(kPhases);
  };
  std::vector<ImportStep> steps;
  const auto add = [&](bool wanted, const char* id, std::string_view in, int count, bool failed = false) {
    if (!wanted) {
      return;
    }
    using State = ImportStep::State;
    const auto now = rank(phase);
    const auto own = rank(in);
    steps.push_back({.id = id,
                     .state = failed       ? State::kFailed
                              : now > own  ? State::kDone
                              : now == own ? State::kWorking
                                           : State::kWaiting,
                     .count = count});
  };
  add(request.bookmarks, "bookmarks", "bookmarks", result.bookmarks);
  add(request.tabs, "tabs", "bookmarks", result.tabs);
  add(request.spaces, "spaces", "spaces", result.spaces);
  add(request.history, "history", "history", result.history);
  add(request.passwords, "passwords", "secrets", result.passwords, result.secrets_denied || result.passwords_locked);
  add(request.cookies, "cookies", "secrets", result.cookies, result.secrets_denied);
  add(request.autofill, "autofill", "site data", result.addresses);
  return steps;
}

// ChromeJob --------------------------------------------------------------------

// A source profile's site data, read off the UI thread: Chrome's and each sidebar profile's folder.
SiteDataRead ReadSidebarSiteData(const base::FilePath& root,
                                 const std::string& key,
                                 const base::FilePath& target_profile,
                                 SiteDataOptions options,
                                 const base::FilePath& temp_root) {
  const std::optional<base::FilePath> profile = SidebarProfileDir(root, key);
  return profile ? ReadSiteData(*profile, target_profile, options, temp_root) : SiteDataRead();
}

std::optional<ContentSettingsType> PermissionType(std::string_view name) {
  if (name == "notifications") {
    return ContentSettingsType::NOTIFICATIONS;
  }
  if (name == "media_stream_camera") {
    return ContentSettingsType::MEDIASTREAM_CAMERA;
  }
  if (name == "media_stream_mic") {
    return ContentSettingsType::MEDIASTREAM_MIC;
  }
  if (name == "geolocation") {
    return ContentSettingsType::GEOLOCATION;
  }
  return std::nullopt;
}

// The source's allowed and blocked sites become the Rio profile's; a site Rio already decided for keeps Rio's choice.
int SetPermissions(Profile* profile, const std::vector<ImportedPermission>& rows, int* skipped) {
  HostContentSettingsMap* map = HostContentSettingsMapFactory::GetForProfile(profile);
  if (!map) {
    return 0;
  }
  int set = 0;
  for (const ImportedPermission& row : rows) {
    const std::optional<ContentSettingsType> type = PermissionType(row.type);
    const ContentSettingsPattern pattern = ContentSettingsPattern::FromString(row.pattern);
    if (!type || !pattern.IsValid() || pattern == ContentSettingsPattern::Wildcard()) {
      ++*skipped;
      continue;
    }
    const GURL site = GURL(row.pattern);
    if (site.is_valid() && map->GetContentSetting(site, site, *type) != map->GetDefaultContentSetting(*type)) {
      continue;
    }
    map->SetContentSettingCustomScope(pattern, ContentSettingsPattern::Wildcard(), *type,
                                      row.setting == 1 ? CONTENT_SETTING_ALLOW : CONTENT_SETTING_BLOCK);
    ++set;
  }
  return set;
}

// Saved addresses into the Rio profile's Autofill; an address Rio already has (same fields) isn't added twice.
int AddAddresses(Profile* profile, const std::vector<ImportedAddress>& rows) {
  autofill::PersonalDataManager* pdm = autofill::PersonalDataManagerFactory::GetForBrowserContext(profile);
  if (!pdm) {
    return 0;
  }
  autofill::AddressDataManager& addresses = pdm->address_data_manager();
  int added = 0;
  for (const ImportedAddress& row : rows) {
    autofill::AutofillProfile address{autofill::AddressCountryCode(row.country)};
    for (const auto& [type, value] : row.fields) {
      address.SetRawInfoWithVerificationStatus(static_cast<autofill::FieldType>(type), base::UTF8ToUTF16(value),
                                               autofill::VerificationStatus::kUserVerified);
    }
    address.FinalizeAfterImport();
    const bool known = std::ranges::any_of(addresses.GetProfiles(), [&](const autofill::AutofillProfile* p) {
      return p->Compare(address) == 0;
    });
    if (!known) {
      addresses.AddProfile(address);
      ++added;
    }
  }
  return added;
}

// The source's engine becomes the Rio profile's default: the matching engine Rio already has, or a new one. Its name,
// or nullopt when Rio can't make it the default. `urls` is loaded.
std::optional<std::string> ApplySearchEngine(TemplateURLService* urls, const ImportedSearchEngine& engine) {
  TemplateURL* url = urls->GetTemplateURLForKeyword(base::UTF8ToUTF16(engine.keyword));
  if (!url) {
    TemplateURLData data;
    data.SetShortName(base::UTF8ToUTF16(engine.name));
    data.SetKeyword(base::UTF8ToUTF16(engine.keyword));
    data.SetURL(engine.url);
    url = urls->Add(std::make_unique<TemplateURL>(data));
  }
  if (!url || !urls->CanMakeDefault(url)) {
    return std::nullopt;
  }
  urls->SetUserSelectedDefaultSearchProvider(url);
  return engine.name;
}

// One profile import (Chrome, another browser, a file one exported): resolve what to read, load the target space's
// profile, then bookmarks, open tabs, history, and the saved passwords and cookies.
class CluImportService::ChromeJob {
 public:
  ChromeJob(CluImportService* service,
            ChromeImportRequest request,
            std::string profile_id,
            ChromeCallback done)
      : service_(service),
        request_(std::move(request)),
        profile_id_(std::move(profile_id)),
        done_(std::move(done)) {}
  ChromeJob(const ChromeJob&) = delete;
  ChromeJob& operator=(const ChromeJob&) = delete;
  ~ChromeJob() = default;

  void Start() {
    // After the sweep of old copies, since some sources are read from one.
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadProfile, service_->Root(), request_, service_->NowMs(), TempRoot()),
        base::BindOnce(&ChromeJob::OnRead, weak_factory_.GetWeakPtr()));
  }

 private:
  // The contract's progress source.
  const char* progress_source() const { return request_.origin == ImportOrigin::kChrome ? "chrome" : "browser"; }

  void Report(const char* phase, int done = 0) {
    service_->SetProgress(ImportProgress{.source = progress_source(),
                                         .phase = phase,
                                         .done = done,
                                         .total = done,
                                         .skipped = result_.skipped,
                                         .steps = ProfileImportSteps(request_, result_, phase)});
  }

  void OnRead(ProfileRead read) {
    if (!read.found) {
      LOG(WARNING) << "clu: import " << kNoProfile;
      Answer(base::unexpected(ImportStartError::kNotFound));
      return;
    }
    if (read.exported.error) {
      // Nothing is written.
      Stop(*read.exported.error);
      return;
    }
    dir_ = read.dir;
    bookmarks_ = std::move(read.bookmarks);
    tabs_ = std::move(read.tabs);
    exported_ = std::move(read.exported);
    spaces_ = std::move(read.spaces);
    tab_containers_ = std::move(read.containers);
    Report("bookmarks");
    CluSpacesService::Get()->LoadProfile(
        profile_id_,
        base::BindOnce(&ChromeJob::OnProfile, weak_factory_.GetWeakPtr()));
  }

  void OnProfile(Profile* profile) {
    CluModelService* model = profile ? CluModelService::Get(profile) : nullptr;
    if (!model) {
      Stop(kCannotFinish);
      return;
    }
    profile_ = profile->GetWeakPtr();
    model_ = model->GetWeakPtr();
    model->WhenLoaded(
        base::BindOnce(&ChromeJob::ImportBookmarks, weak_factory_.GetWeakPtr()));
  }

  void ImportBookmarks() {
    if (!request_.bookmarks) {
      ImportTabs();
      return;
    }
    if (bookmarks_.error) {
      // A Bookmarks file that doesn't read counts as skipped; the steps after it still run, as in the sidebar import.
      LOG(WARNING) << "clu: chrome import skipped bookmarks: " << *bookmarks_.error;
      ++result_.skipped;
      ImportTabs();
      return;
    }
    result_.skipped += bookmarks_.skipped;
    AppendSkippedItems(result_.skipped_items, std::move(bookmarks_.skipped_items));
    if (bookmarks_.nodes.empty() || !model_) {
      ImportTabs();
      return;
    }
    model_->GetImportMap(
        kChromeSource, KeysOf(bookmarks_.nodes),
        base::BindOnce(&ChromeJob::OnBookmarkMap, weak_factory_.GetWeakPtr()));
  }

  void OnBookmarkMap(std::map<std::string, std::string> import_map) {
    if (!model_ || !model_->FindSpace(request_.target_space_id)) {
      Stop(kCannotFinish);
      return;
    }
    // Chrome's folder comes over open, as it always did; the others' as one closed folder without the pages the space
    // already pins.
    ImportRows rows = (request_.origin == ImportOrigin::kChrome ? &PlanPinnedRows : &PlanBookmarkRows)(
        bookmarks_.nodes, request_.target_space_id, import_map, model_->tree(),
        base::BindRepeating(&NewId), service_->NowMs());
    model_->AddImportedRows(std::move(rows.rows));
    model_->PutImportMap(kChromeSource, std::move(rows.mapped));
    result_.bookmarks = rows.tabs;
    result_.skipped += rows.duplicates + rows.over_cap;
    Report("bookmarks", static_cast<int>(bookmarks_.nodes.size()));
    ImportTabs();
  }

  // The last session's open tabs, at the end of the space's Today tabs.
  void ImportTabs() {
    if (tabs_.unreadable) {
      LOG(WARNING) << "clu: import skipped an unreadable session file";
      ++result_.skipped;
    }
    result_.skipped += tabs_.skipped;
    AppendSkippedItems(result_.skipped_items, std::move(tabs_.skipped_items));
    if (tabs_.tabs.empty() || !model_) {
      ImportSpaces();
      return;
    }
    MakeContainers(tab_containers_);
    PutInContainers(tabs_.tabs);
    model_->GetImportMap(kChromeSource, KeysOf(tabs_.tabs),
                         base::BindOnce(&ChromeJob::OnTabsMap, weak_factory_.GetWeakPtr()));
  }

  void OnTabsMap(std::map<std::string, std::string> import_map) {
    if (!model_ || !model_->FindSpace(request_.target_space_id)) {
      Stop(kCannotFinish);
      return;
    }
    ImportRows rows = PlanTodayRows(tabs_.tabs, request_.target_space_id, import_map, model_->tree(),
                                    base::BindRepeating(&NewId), service_->NowMs());
    model_->AddImportedRows(std::move(rows.rows));
    model_->PutImportMap(kChromeSource, std::move(rows.mapped));
    result_.tabs = rows.tabs;
    ImportSpaces();
  }

  // The browser's own spaces for this profile, after the favorites they share.
  void ImportSpaces() {
    if (!request_.spaces) {
      ReadHistory();
      return;
    }
    if (spaces_.error || !model_) {
      LOG(WARNING) << "clu: import skipped the spaces";
      ++result_.skipped;
      AddSkippedItem(result_.skipped_items, "Spaces", std::string_view(), ImportSkipReason::kUnreadable);
      ReadHistory();
      return;
    }
    result_.skipped += spaces_.skipped.total();
    AppendSkippedItems(result_.skipped_items, std::move(spaces_.skipped_items));
    Report("spaces");
    MakeContainers(spaces_.containers);
    PutInContainers(spaces_.profiles.front().favorites);
    for (SidebarSpacePlan& s : spaces_.spaces) {
      PutInContainers(s.pinned);
      PutInContainers(s.today);
    }
    model_->GetImportMap(kChromeSource, KeysOf(spaces_.profiles.front().favorites),
                         base::BindOnce(&ChromeJob::OnFavoritesMap, weak_factory_.GetWeakPtr()));
  }

  // The Rio container of each: the one an earlier import of this source profile made in this Rio profile, else a new
  // one. Never one that only has the same name: its sign-ins are another profile's, or the user's own.
  void MakeContainers(const std::vector<SidebarContainerPlan>& wanted) {
    for (const SidebarContainerPlan& c : wanted) {
      const std::string key =
          base::StrCat({"container:", profile_id_, "/", KeyProfileOf(request_), "/", base::NumberToString(c.id)});
      std::string id = model_->containers().Known(MappedId(key, kBrowserSpacesSource).value_or(std::string()));
      if (id.empty()) {
        id = model_->CreateContainer(model_->containers().FreeName(c.name), c.color);
        if (id.empty()) {
          // Rio is full: its tabs come without a container, and its cookies stay behind.
          ++result_.skipped;
          AddSkippedItem(result_.skipped_items, c.name, "Container", ImportSkipReason::kLimit);
          continue;
        }
        Remember(key, id, kBrowserSpacesSource);
      }
      containers_[c.id] = id;
    }
  }

  void PutInContainers(std::vector<ImportNode>& nodes) {
    for (ImportNode& n : nodes) {
      n.container_id = ContainerFor(n.source_container);
    }
  }

  std::string ContainerFor(int source_container) const {
    const auto it = containers_.find(source_container);
    return it == containers_.end() ? std::string() : it->second;
  }

  void OnFavoritesMap(std::map<std::string, std::string> import_map) {
    if (!model_) {
      Stop(kCannotFinish);
      return;
    }
    ImportRows rows = PlanFavoriteRows(spaces_.profiles.front().favorites, import_map, model_->tree(),
                                       base::BindRepeating(&NewId), service_->NowMs());
    model_->AddImportedRows(std::move(rows.rows));
    model_->PutImportMap(kChromeSource, std::move(rows.mapped));
    result_.favorites = rows.tabs;
    result_.skipped += rows.duplicates + rows.over_cap;
    NextSpace();
  }

  void NextSpace() {
    if (space_index_ >= spaces_.spaces.size()) {
      ReadHistory();
      return;
    }
    const SidebarSpacePlan& s = spaces_.spaces[space_index_];
    const base::expected<MadeSpace, SpacesError> made = MakeSpace(s, profile_id_, kBrowserSpacesSource);
    if (!made.has_value() || !model_) {
      if (made.has_value() || made.error() != SpacesError::kMaxSpaces) {
        Stop(kCannotFinish);
        return;
      }
      // Rio is full: the spaces that don't fit are named, and the rest of the profile still comes over.
      for (; space_index_ < spaces_.spaces.size(); ++space_index_) {
        ++result_.skipped;
        AddSkippedItem(result_.skipped_items, spaces_.spaces[space_index_].name, "Space", ImportSkipReason::kLimit);
      }
      ReadHistory();
      return;
    }
    result_.spaces += made->created ? 1 : 0;
    Report("spaces");
    std::vector<std::string> keys = KeysOf(s.pinned);
    std::ranges::move(KeysOf(s.today), std::back_inserter(keys));
    for (const SidebarArchiveItem& item : spaces_.archive) {
      if (item.space_key == s.key) {
        keys.push_back(item.key);
      }
    }
    model_->GetImportMap(kChromeSource, std::move(keys),
                         base::BindOnce(&ChromeJob::OnSpaceMap, weak_factory_.GetWeakPtr(), *made));
  }

  void OnSpaceMap(MadeSpace made, std::map<std::string, std::string> import_map) {
    const std::string& space_id = made.id;
    if (!model_ || !model_->FindSpace(space_id)) {
      Stop(kCannotFinish);
      return;
    }
    // A space an earlier import made keeps what the user chose for it since.
    if (const std::string container = ContainerFor(spaces_.spaces[space_index_].source_container);
        made.created && !container.empty()) {
      model_->SetSpaceContainer(space_id, container);
    }
    const SidebarSpacePlan& s = spaces_.spaces[space_index_];
    for (const auto& [plan, nodes] : {std::pair(&PlanPinnedRows, &s.pinned), std::pair(&PlanTodayRows, &s.today)}) {
      ImportRows rows = plan(*nodes, space_id, import_map, model_->tree(), base::BindRepeating(&NewId), service_->NowMs());
      model_->AddImportedRows(std::move(rows.rows));
      model_->PutImportMap(kChromeSource, std::move(rows.mapped));
      result_.space_tabs += rows.tabs;
    }
    std::vector<SidebarArchiveItem> archived;
    std::ranges::copy_if(spaces_.archive, std::back_inserter(archived),
                         [&](const SidebarArchiveItem& item) { return item.space_key == s.key; });
    ArchiveRows rows = PlanArchiveRows(std::move(archived), space_id, import_map);
    result_.archived += static_cast<int>(rows.rows.size());
    model_->AddImportedArchive(std::move(rows.rows));
    model_->PutImportMap(kChromeSource, std::move(rows.mapped));
    ++space_index_;
    NextSpace();
  }

  void ReadHistory() {
    if (!request_.history) {
      AskKeychain();
      return;
    }
    Report("history");
    if (LayoutOf(request_) == ProfileLayout::kFile) {
      OnHistory(std::move(exported_.history));
      return;
    }
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadProfileHistory, LayoutOf(request_), dir_,
                       service_->NowMs(), TempRoot()),
        base::BindOnce(&ChromeJob::OnHistory, weak_factory_.GetWeakPtr()));
  }

  void OnHistory(HistoryReadResult read) {
    if (read.error) {
      // A History file that doesn't read (Chrome kept writing it) counts as skipped; the sign-ins still come over.
      LOG(WARNING) << "clu: chrome import skipped history: " << *read.error;
      ++result_.skipped;
      AskKeychain();
      return;
    }
    if (!model_) {
      Stop(kCannotFinish);
      return;
    }
    result_.skipped += read.skipped;
    const std::string key_profile = KeyProfileOf(request_);
    std::vector<std::string> keys;
    keys.reserve(read.rows.size());
    for (const ImportedVisit& row : read.rows) {
      keys.push_back(base::StrCat({key_profile, "|", row.url, "|",
                                   base::NumberToString(row.last_visit_at)}));
    }
    visits_ = std::move(read.rows);
    model_->GetImportMap(
        kChromeHistorySource, keys,
        base::BindOnce(&ChromeJob::OnHistoryMap, weak_factory_.GetWeakPtr(),
                       keys));
  }

  void OnHistoryMap(std::vector<std::string> keys,
                    std::map<std::string, std::string> import_map) {
    history::HistoryService* history =
        profile_ ? HistoryServiceFactory::GetForProfile(
                       profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
                 : nullptr;
    if (!history || !model_) {
      Stop(kCannotFinish);
      return;
    }
    history::URLRows rows;
    std::vector<std::pair<std::string, std::string>> mapped;
    for (size_t i = 0; i < visits_.size(); ++i) {
      if (import_map.contains(keys[i])) {
        continue;
      }
      const ImportedVisit& v = visits_[i];
      history::URLRow row{GURL(v.url)};
      row.set_title(base::UTF8ToUTF16(v.title));
      row.set_visit_count(v.visit_count);
      row.set_typed_count(v.typed_count);
      row.set_last_visit(base::Time::FromMillisecondsSinceUnixEpoch(v.last_visit_at));
      row.set_hidden(false);
      rows.push_back(std::move(row));
      mapped.emplace_back(keys[i], v.url);
    }
    if (!rows.empty()) {
      // Chromium has no "imported from Chrome" source; OS_MIGRATION_IMPORTED is the one for visits brought over from
      // another installation, so imported visits never count as browsed (sync, typed scores).
      history->AddPagesWithDetails(rows, history::SOURCE_OS_MIGRATION_IMPORTED);
    }
    result_.history = static_cast<int>(rows.size());
    model_->PutImportMap(kChromeHistorySource, std::move(mapped));
    AskKeychain();
  }

  // The keychain secret for the passwords and cookies; macOS shows its own Allow prompt, which blocks this read.
  void AskKeychain() {
    if (!request_.passwords && !request_.cookies) {
      ReadSite();
      return;
    }
    const ProfileLayout layout = LayoutOf(request_);
    if (layout == ProfileLayout::kFile) {
      // The file's passwords are in the open: no key to ask for.
      ProfileSecrets read;
      read.logins = std::move(exported_.logins);
      read.skips.bad_rows = exported_.bad_logins;
      OnSecrets(std::move(read));
      return;
    }
    if (layout == ProfileLayout::kSystem) {
      ReadSite();
      return;
    }
    if (layout == ProfileLayout::kFirefox) {
      Report("secrets");
      HistoryRunner()->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&ReadFirefoxSecrets, dir_, request_.passwords, request_.cookies, service_->NowMs(), TempRoot()),
          base::BindOnce(&ChromeJob::OnFirefoxSecrets, weak_factory_.GetWeakPtr()));
      return;
    }
    const ImportSource* source =
        request_.origin == ImportOrigin::kBrowser ? FindImportSource(request_.browser) : nullptr;
    Report("keychain");
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, kBlocking,
        service_->SecretSource(source ? source->keychain_service : kChromeSafeStorageService,
                               source ? source->keychain_account : kChromeSafeStorageAccount),
        base::BindOnce(&ChromeJob::OnSecret, weak_factory_.GetWeakPtr()));
  }

  void OnFirefoxSecrets(FirefoxSecrets read) {
    result_.passwords_locked = read.locked;
    OnSecrets(std::move(read.secrets));
  }

  void OnSecret(std::optional<std::string> secret) {
    const std::optional<SafeStorageKey> key =
        secret ? DeriveSafeStorageKey(*secret) : std::nullopt;
    if (secret) {
      OPENSSL_cleanse(secret->data(), secret->size());
    }
    if (!key) {
      // Denied (or no key): what came over stays, and the result says the passwords and sign-ins were skipped. Site
      // storage, permissions and addresses aren't encrypted, so they still come over.
      result_.secrets_denied = true;
      ReadSite();
      return;
    }
    Report("secrets");
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadProfileSecrets, dir_, *key, request_.passwords,
                       request_.cookies, ToChromeTime(service_->NowMs()),
                       TempRoot()),
        base::BindOnce(&ChromeJob::OnSecrets, weak_factory_.GetWeakPtr()));
  }

  void OnSecrets(ProfileSecrets read) {
    if (!profile_) {
      Stop(kCannotFinish);
      return;
    }
    result_.skipped +=
        read.skips.undecryptable + read.skips.bad_rows + read.skips.over_cap;
    cookies_ = std::move(read.cookies);
    logins_adder_ = AddLogins(profile_.get(), read.logins,
                              base::BindOnce(&ChromeJob::OnLoginsAdded, weak_factory_.GetWeakPtr()));
  }

  void OnLoginsAdded(AddedLogins added) {
    logins_adder_.reset();
    result_.passwords = added.added;
    result_.skipped += added.dropped;
    if (added.profile_gone || !profile_) {
      Stop(kCannotFinish);
      return;
    }
    // Every cookie goes into the jar it came from. One of a container that isn't here is left out: in the profile's own
    // jar it would sign the user in where they never did.
    for (SidebarCookie& c : std::exchange(cookies_, {})) {
      const std::string container = ContainerFor(c.source_container);
      if (c.source_container == 0 || !container.empty()) {
        jars_[container].push_back(std::move(c));
      }
    }
    NextJar();
  }

  void NextJar() {
    if (jars_.empty() || !profile_ || !model_) {
      ReadSite();
      return;
    }
    const auto jar = jars_.extract(jars_.begin());
    // The user may have removed the container meanwhile.
    if (model_->containers().Known(jar.key()) != jar.key()) {
      NextJar();
      return;
    }
    SetCookies(profile_.get(), jar.key(), jar.mapped(),
               base::BindOnce(&ChromeJob::OnCookiesSet, weak_factory_.GetWeakPtr()));
  }

  void OnCookiesSet(int set, int bad) {
    result_.cookies += set;
    result_.skipped += bad;
    NextJar();
  }

  // Site storage and permissions come with the sign-ins (the cookies checkbox); addresses and the default search
  // engine with their own checkboxes.
  void ReadSite() {
    if (!profile_) {
      Stop(kCannotFinish);
      return;
    }
    if (LayoutOf(request_) != ProfileLayout::kChromium) {
      // Only a Chromium profile keeps these the way Rio does.
      Answer(result_);
      return;
    }
    Report("site data");
    const SiteDataOptions options{.storage = request_.cookies,
                                  .permissions = request_.cookies,
                                  .addresses = request_.autofill,
                                  .search_engine = request_.search_engine};
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadSiteData, dir_, profile_->GetPath(), options,
                       TempRoot()),
        base::BindOnce(&ChromeJob::OnSiteData, weak_factory_.GetWeakPtr()));
  }

  void OnSiteData(SiteDataRead read) {
    if (!profile_) {
      Stop(kCannotFinish);
      return;
    }
    result_.skipped += read.skipped;
    result_.site_storage = read.storage.sites();
    result_.permissions =
        SetPermissions(profile_.get(), read.permissions, &result_.skipped);
    result_.addresses = AddAddresses(profile_.get(), read.addresses);
    TemplateURLService* urls =
        read.search_engine
            ? TemplateURLServiceFactory::GetForProfile(profile_.get())
            : nullptr;
    if (!urls) {
      Answer(result_);
      return;
    }
    search_engine_ = std::move(read.search_engine);
    if (urls->loaded()) {
      OnSearchEnginesLoaded();
      return;
    }
    search_loaded_ = urls->RegisterOnLoadedCallback(base::BindOnce(
        &ChromeJob::OnSearchEnginesLoaded, weak_factory_.GetWeakPtr()));
    urls->Load();
  }

  void OnSearchEnginesLoaded() {
    TemplateURLService* urls =
        profile_ ? TemplateURLServiceFactory::GetForProfile(profile_.get())
                 : nullptr;
    if (urls && urls->loaded() && search_engine_) {
      result_.search_engine = ApplySearchEngine(urls, *search_engine_);
    }
    search_engine_.reset();
    Answer(result_);
  }

  void Stop(const std::string& error) {
    LOG(WARNING) << "clu: import stopped: " << error;
    result_.error = error;
    Answer(result_);
  }

  void Answer(base::expected<ChromeImportResult, ImportStartError> result) {
    ChromeCallback done = std::move(done_);
    CluImportService* service = service_;
    if (result.has_value() && !result->error && request_.origin != ImportOrigin::kFile &&
        request_.origin != ImportOrigin::kSystem) {
      service->RecordSource(request_.origin == ImportOrigin::kChrome ? "chrome" : request_.browser);
    }
    // Deletes this job.
    service->Finish();
    std::move(done).Run(std::move(result));
  }

  const raw_ptr<CluImportService> service_;
  const ChromeImportRequest request_;
  const std::string profile_id_;
  ChromeCallback done_;
  base::FilePath dir_;
  BookmarksResult bookmarks_;
  OpenTabsResult tabs_;
  BrowserExport exported_;
  SidebarPlan spaces_;
  size_t space_index_ = 0;
  std::vector<ImportedVisit> visits_;
  // The cookies read with the logins, held while the password store answers.
  std::vector<SidebarCookie> cookies_;
  // The Rio container of each of the source's (SidebarContainerPlan::id), and the cookies left to set per container.
  std::vector<SidebarContainerPlan> tab_containers_;
  std::map<int, std::string> containers_;
  std::map<std::string, std::vector<SidebarCookie>> jars_;
  std::unique_ptr<LoginsAdder> logins_adder_;
  base::WeakPtr<Profile> profile_;
  base::WeakPtr<CluModelService> model_;
  std::optional<ImportedSearchEngine> search_engine_;
  base::CallbackListSubscription search_loaded_;
  ChromeImportResult result_;
  base::WeakPtrFactory<ChromeJob> weak_factory_{this};
};

// SidebarJob -------------------------------------------------------------------

// One sidebar-file import: read and check the plan, then for each source profile make or find its Clu profile, load
// it, add its favorites, then make or find each of its spaces with their themes, pinned trees and Today tabs, then
// bring the source profile's history over from its Chromium History file.
class CluImportService::SidebarJob {
 public:
  SidebarJob(CluImportService* service, SidebarImportOptions options, SidebarReplacer replace, SidebarCallback done)
      : service_(service), options_(options), replace_(std::move(replace)), done_(std::move(done)) {}
  SidebarJob(const SidebarJob&) = delete;
  SidebarJob& operator=(const SidebarJob&) = delete;
  ~SidebarJob() = default;

  void Start() {
    service_->SetProgress(ImportProgress{.source = "arc", .phase = "reading"});
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, kBlocking,
        base::BindOnce(&ReadSidebar, service_->Root(), options_.archive, service_->NowMs()),
        base::BindOnce(&SidebarJob::OnRead, weak_factory_.GetWeakPtr()));
  }

 private:
  void OnRead(SidebarRead read) {
    if (!read.found) {
      Answer(base::unexpected(ImportStartError::kNotFound));
      return;
    }
    plan_ = std::move(read.plan);
    if (plan_.error) {
      // Nothing is written; the counts stay 0.
      result_.error = plan_.error;
      Answer(result_);
      return;
    }
    CluSpacesService* spaces = CluSpacesService::Get();
    const CluSpaceList& list = spaces->list();
    if (options_.secrets_only) {
      // Only the profiles an earlier import made and the user kept.
      std::erase_if(plan_.profiles, [&](const SidebarProfilePlan& p) {
        const std::optional<std::string> id = MappedId("profile:" + p.key);
        return !id || !list.FindProfile(*id);
      });
      plan_.spaces.clear();
      for (SidebarProfilePlan& p : plan_.profiles) {
        p.favorites.clear();
      }
      NextProfile();
      return;
    }
    result_.skipped = plan_.skipped;
    result_.skipped_items = std::move(plan_.skipped_items);
    settings_ = read.settings;
    TakeArchive(std::move(read.archive));
    if (options_.spaces) {
      KeepSpaces(plan_, *options_.spaces);
    }
    // The caps first, so a file too big for Clu writes and removes nothing. After a Replace no key is mapped.
    // A file without spaces has nothing to put in the earlier import's place.
    const bool replaces = replace_ && options_.Replaces() && !plan_.spaces.empty();
    std::vector<std::string> previous =
        replaces ? service_->PreviousSidebarProfiles() : std::vector<std::string>();
    switch (RoomForSidebar(plan_, list, std::set<std::string>(previous.begin(), previous.end()),
                           [&](std::string_view key) { return replaces ? std::nullopt : MappedId(key); })) {
      case SidebarRoom::kTooManySpaces:
        Stop(kTooManySpaces);
        return;
      case SidebarRoom::kTooManyProfiles:
        Stop(kTooManyProfiles);
        return;
      case SidebarRoom::kFits:
        break;
    }
    for (const SidebarSpacePlan& s : plan_.spaces) {
      total_ += static_cast<int>(s.pinned.size() + s.today.size());
    }
    for (const SidebarProfilePlan& p : plan_.profiles) {
      total_ += static_cast<int>(p.favorites.size());
    }
    Progress();
    if (replaces) {
      // The file is good and fits: only now does the earlier import go, and the map that found it is forgotten.
      service_->ForgetSidebarImport();
      std::move(replace_).Run(std::move(previous),
                              base::BindOnce(&SidebarJob::NextProfile, weak_factory_.GetWeakPtr()));
      return;
    }
    NextProfile();
  }

  // The archived tabs by the space they were in. One whose space is gone goes with the first space that comes over; one
  // of a space the user left out stays behind with it.
  void TakeArchive(SidebarArchive archive) {
    if (archive.unreadable) {
      ++result_.skipped.archive;
      AddSkippedItem(result_.skipped_items, "Archived tabs", std::string_view(), ImportSkipReason::kUnreadable);
    }
    result_.skipped.archive += archive.skipped;
    AppendSkippedItems(result_.skipped_items, std::move(archive.skipped_items));
    std::set<std::string> known;
    for (const SidebarSpacePlan& s : plan_.spaces) {
      known.insert(s.key);
    }
    for (SidebarArchiveItem& item : archive.items) {
      archive_[known.contains(item.space_key) ? item.space_key : std::string()].push_back(std::move(item));
    }
  }

  void NextProfile() {
    if (profile_index_ >= plan_.profiles.size()) {
      Answer(result_);
      return;
    }
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    CluSpacesService* spaces = CluSpacesService::Get();
    const std::optional<std::string> mapped = MappedId("profile:" + p.key);
    if (mapped && spaces->list().FindProfile(*mapped)) {
      OnProfileId(*mapped, /*created=*/false);
      return;
    }
    spaces->CreateProfile(
        SourceProfileName(p), base::BindOnce(
                  [](base::WeakPtr<SidebarJob> job,
                     base::expected<std::string, SpacesError> id) {
                    if (!job) {
                      return;
                    }
                    if (!id.has_value()) {
                      job->Stop(id.error() == SpacesError::kMaxProfiles
                                    ? kTooManyProfiles
                                    : kCannotFinish);
                      return;
                    }
                    job->OnProfileId(id.value(), /*created=*/true);
                  },
                  weak_factory_.GetWeakPtr()));
  }

  // The source profile's own name, else its first space's name (never "Imported N"); none gives Clu's
  // default.
  std::optional<std::string> SourceProfileName(const SidebarProfilePlan& p) const {
    if (!p.name.empty()) {
      return p.name;
    }
    for (const SidebarSpacePlan& s : plan_.spaces) {
      if (s.profile_key == p.key && !s.name.empty()) {
        return s.name;
      }
    }
    return std::nullopt;
  }

  void OnProfileId(const std::string& profile_id, bool created) {
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    if (created) {
      Remember("profile:" + p.key, profile_id);
      ++result_.profiles;
      TakeSettings();
    }
    profile_id_ = profile_id;
    profile_created_ = created;
    CluSpacesService::Get()->LoadProfile(
        profile_id, base::BindOnce(&SidebarJob::OnProfile,
                                   weak_factory_.GetWeakPtr()));
  }

  // The source's sidebar width and full addresses, once, and only over Rio's own defaults: what the user already set in
  // Rio stays.
  void TakeSettings() {
    CluAppSettings* app = CluAppSettings::Get();
    if (!app) {
      return;
    }
    if (settings_.sidebar_width && !app->HasGlobal(kLastSidebarWidthKey)) {
      app->SetGlobal(kLastSidebarWidthKey, base::Value(*settings_.sidebar_width));
    }
    if (settings_.full_url && !app->HasGlobal(kToolbarFullUrlKey)) {
      app->SetGlobal(kToolbarFullUrlKey, base::Value(*settings_.full_url));
    }
    settings_.sidebar_width.reset();
    settings_.full_url.reset();
  }

  void OnProfile(Profile* profile) {
    CluModelService* model = profile ? CluModelService::Get(profile) : nullptr;
    if (!model) {
      Stop(kCannotFinish);
      return;
    }
    profile_ = profile->GetWeakPtr();
    model_ = model->GetWeakPtr();
    model->WhenLoaded(
        base::BindOnce(&SidebarJob::ImportFavorites, weak_factory_.GetWeakPtr()));
  }

  void ImportFavorites() {
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    if (!model_) {
      Stop(kCannotFinish);
      return;
    }
    // Before any Today tab arrives, so the first sweep already uses it. A profile from an earlier run keeps its own.
    if (profile_created_ && settings_.archive_after_hours) {
      model_->SetArchiveAfterHours(*settings_.archive_after_hours);
    }
    model_->GetImportMap(
        kSidebarSource, KeysOf(p.favorites),
        base::BindOnce(&SidebarJob::OnFavoritesMap, weak_factory_.GetWeakPtr()));
  }

  void OnFavoritesMap(std::map<std::string, std::string> import_map) {
    if (!model_) {
      Stop(kCannotFinish);
      return;
    }
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    if (options_.favorites) {
      KeepIcons(p.favorites);
      ImportRows rows =
          PlanFavoriteRows(p.favorites, import_map, model_->tree(),
                           base::BindRepeating(&NewId), service_->NowMs());
      model_->AddImportedRows(std::move(rows.rows));
      model_->PutImportMap(kSidebarSource, std::move(rows.mapped));
      result_.favorites += rows.tabs;
      result_.skipped.duplicates += rows.duplicates;
      result_.skipped.over_cap += rows.over_cap;
    }
    done_count_ += static_cast<int>(p.favorites.size());
    Progress();
    space_index_ = 0;
    first_space_id_.clear();
    NextSpace();
  }

  void NextSpace() {
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    while (space_index_ < plan_.spaces.size() &&
           plan_.spaces[space_index_].profile_key != p.key) {
      ++space_index_;
    }
    if (space_index_ >= plan_.spaces.size()) {
      ReadHistory();
      return;
    }
    const SidebarSpacePlan& s = plan_.spaces[space_index_];
    const base::expected<MadeSpace, SpacesError> made = MakeSpace(s, profile_id_, kSidebarSource);
    if (!made.has_value()) {
      Stop(made.error() == SpacesError::kMaxSpaces ? kTooManySpaces : kCannotFinish);
      return;
    }
    const std::string space_id = made->id;
    result_.spaces += made->created ? 1 : 0;
    if (first_space_id_.empty()) {
      first_space_id_ = space_id;
    }
    if (result_.main_space_id.empty()) {
      result_.main_space_id = space_id;
    }
    if (!model_) {
      Stop(kCannotFinish);
      return;
    }
    model_->GetImportMap(
        kSidebarSource, KeysOf(s.pinned),
        base::BindOnce(&SidebarJob::OnPinnedMap, weak_factory_.GetWeakPtr(),
                       space_id));
  }

  void OnPinnedMap(std::string space_id,
                   std::map<std::string, std::string> import_map) {
    if (!model_ || !model_->FindSpace(space_id)) {
      Stop(kCannotFinish);
      return;
    }
    const SidebarSpacePlan& s = plan_.spaces[space_index_];
    if (options_.pinned) {
      KeepIcons(s.pinned);
      ImportRows rows = PlanPinnedRows(s.pinned, space_id, import_map,
                                       model_->tree(), base::BindRepeating(&NewId),
                                       service_->NowMs());
      KeepSpaceRows(import_map, rows.mapped);
      model_->AddImportedRows(std::move(rows.rows));
      model_->PutImportMap(kSidebarSource, std::move(rows.mapped));
      result_.pinned += rows.tabs;
    }
    done_count_ += static_cast<int>(s.pinned.size());
    Progress();
    model_->GetImportMap(
        kSidebarSource, KeysOf(s.today),
        base::BindOnce(&SidebarJob::OnTodayMap, weak_factory_.GetWeakPtr(),
                       std::move(space_id)));
  }

  void OnTodayMap(std::string space_id,
                  std::map<std::string, std::string> import_map) {
    if (!model_ || !model_->FindSpace(space_id)) {
      Stop(kCannotFinish);
      return;
    }
    const SidebarSpacePlan& s = plan_.spaces[space_index_];
    if (options_.today) {
      KeepIcons(s.today);
      ImportRows rows = PlanTodayRows(s.today, space_id, import_map,
                                      model_->tree(), base::BindRepeating(&NewId),
                                      service_->NowMs());
      KeepSpaceRows(import_map, rows.mapped);
      model_->AddImportedRows(std::move(rows.rows));
      model_->PutImportMap(kSidebarSource, std::move(rows.mapped));
      result_.today += rows.tabs;
    }
    ImportSplits(s);
    done_count_ += static_cast<int>(s.today.size());
    Progress();
    archive_rows_ = std::move(archive_[s.key]);
    if (std::vector<SidebarArchiveItem>& homeless = archive_[std::string()]; !homeless.empty()) {
      std::ranges::move(homeless, std::back_inserter(archive_rows_));
      homeless.clear();
    }
    if (archive_rows_.empty()) {
      ++space_index_;
      NextSpace();
      return;
    }
    std::vector<std::string> keys;
    for (const SidebarArchiveItem& item : archive_rows_) {
      keys.push_back(item.key);
    }
    model_->GetImportMap(kSidebarSource, std::move(keys),
                         base::BindOnce(&SidebarJob::OnArchiveMap, weak_factory_.GetWeakPtr(), std::move(space_id)));
  }

  void OnArchiveMap(std::string space_id, std::map<std::string, std::string> import_map) {
    if (!model_ || !model_->FindSpace(space_id)) {
      Stop(kCannotFinish);
      return;
    }
    for (const SidebarArchiveItem& item : archive_rows_) {
      if (!import_map.contains(item.key)) {
        icons_.push_back({item.key, item.url});
      }
    }
    ArchiveRows rows = PlanArchiveRows(std::exchange(archive_rows_, {}), space_id, import_map);
    result_.archived += static_cast<int>(rows.rows.size());
    model_->AddImportedArchive(std::move(rows.rows));
    model_->PutImportMap(kSidebarSource, std::move(rows.mapped));
    ++space_index_;
    NextSpace();
  }

  void KeepIcons(const std::vector<ImportNode>& nodes) {
    for (const ImportNode& n : nodes) {
      if (!n.folder) {
        icons_.push_back({n.key, n.url});
      }
    }
  }

  // The rows the space's pinned and Today keys stand for, old (a run before) and new.
  void KeepSpaceRows(const std::map<std::string, std::string>& import_map,
                     const std::vector<std::pair<std::string, std::string>>& added) {
    space_rows_.insert(import_map.begin(), import_map.end());
    space_rows_.insert(added.begin(), added.end());
  }

  // The space's split views become Clu splits of their rows (a split in a folder
  // would otherwise arrive as flat tabs). A pane that didn't come over, or is in a split already (a run before made it), leaves that split out.
  void ImportSplits(const SidebarSpacePlan& s) {
    for (const SidebarSplitPlan& split : s.splits) {
      std::vector<std::string> ids;
      for (const std::string& key : split.keys) {
        const auto it = space_rows_.find(key);
        if (it == space_rows_.end() || model_->SplitOf(it->second)) {
          ids.clear();
          break;
        }
        ids.push_back(it->second);
      }
      if (ids.size() < 2) {
        continue;
      }
      std::string focused = ids[0];
      for (size_t i = 0; i < std::min(ids.size(), kMaxSplitPanes); ++i) {
        if (split.keys[i] == split.focused_key) {
          focused = ids[i];
        }
      }
      // More panes than Rio's splits hold: the shares are of a split that isn't there.
      const bool sized = split.sizes.size() == ids.size() && ids.size() <= kMaxSplitPanes;
      ids.resize(std::min(ids.size(), kMaxSplitPanes));
      const base::expected<std::string, std::string> id =
          model_->CreateSplit(ids, split.stacked ? SplitDir::kCol : SplitDir::kRow, focused);
      if (id.has_value() && sized) {
        if (ids.size() == 2) {
          model_->SetSplitRatio(id.value(), split.sizes[0]);
        } else {
          model_->SetSplitSizes(id.value(), split.sizes);
        }
      }
    }
    space_rows_.clear();
  }

  // The source profile's History file, read with Chrome's reader (it is the same Chromium format). A profile with no
  // file has no history to bring; a file that can't be read is counted and the import goes on.
  void ReadHistory() {
    // The profile's rows are all in: their icons follow on their own.
    service_->sidebar_icons_.Add(profile_, service_->Root(), std::exchange(icons_, {}));
    if (!options_.history) {
      NextProfileAfterHistory();
      return;
    }
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    Report("history");
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadSidebarHistory, service_->Root(), p.key,
                       service_->NowMs(), TempRoot()),
        base::BindOnce(&SidebarJob::OnHistory, weak_factory_.GetWeakPtr()));
  }

  void OnHistory(std::optional<HistoryReadResult> found) {
    if (!found) {
      NextProfileAfterHistory();
      return;
    }
    HistoryReadResult read = std::move(*found);
    if (read.error) {
      ++result_.skipped.history_files;
      NextProfileAfterHistory();
      return;
    }
    if (!model_) {
      Stop(kCannotFinish);
      return;
    }
    result_.skipped.bad_urls += read.skipped;
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    std::vector<std::string> keys;
    keys.reserve(read.rows.size());
    for (const ImportedVisit& row : read.rows) {
      keys.push_back(base::StrCat({p.key, "|", row.url, "|",
                                   base::NumberToString(row.last_visit_at)}));
    }
    visits_ = std::move(read.rows);
    model_->GetImportMap(
        kSidebarHistorySource, keys,
        base::BindOnce(&SidebarJob::OnHistoryMap, weak_factory_.GetWeakPtr(),
                       keys));
  }

  void OnHistoryMap(std::vector<std::string> keys,
                    std::map<std::string, std::string> import_map) {
    history::HistoryService* history =
        profile_ ? HistoryServiceFactory::GetForProfile(
                       profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
                 : nullptr;
    if (!history || !model_) {
      Stop(kCannotFinish);
      return;
    }
    history::URLRows rows;
    std::vector<std::pair<std::string, std::string>> mapped;
    for (size_t i = 0; i < visits_.size(); ++i) {
      if (import_map.contains(keys[i])) {
        continue;
      }
      const ImportedVisit& v = visits_[i];
      history::URLRow row{GURL(v.url)};
      row.set_title(base::UTF8ToUTF16(v.title));
      row.set_visit_count(v.visit_count);
      row.set_typed_count(v.typed_count);
      row.set_last_visit(
          base::Time::FromMillisecondsSinceUnixEpoch(v.last_visit_at));
      row.set_hidden(false);
      rows.push_back(std::move(row));
      mapped.emplace_back(keys[i], v.url);
    }
    if (!rows.empty()) {
      // As for Chrome's history: visits brought over from another installation never count as browsed here.
      history->AddPagesWithDetails(rows, history::SOURCE_OS_MIGRATION_IMPORTED);
    }
    result_.history += static_cast<int>(rows.size());
    model_->PutImportMap(kSidebarHistorySource, std::move(mapped));
    visits_.clear();
    NextProfileAfterHistory();
  }

  // Bookmarks, the default search engine and the extension list, between history and the keychain.
  void NextProfileAfterHistory() {
    if (!options_.bookmarks && !options_.search_engine && !options_.extensions && !options_.tweaks) {
      NextProfileAfterExtras();
      return;
    }
    Report("extras");
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, kBlocking,
        base::BindOnce(&ReadSidebarExtras, service_->Root(),
                       plan_.profiles[profile_index_].key, options_, TempRoot()),
        base::BindOnce(&SidebarJob::OnExtras, weak_factory_.GetWeakPtr()));
  }

  void OnExtras(SidebarExtrasRead read) {
    for (SidebarExtension& e : read.extensions) {
      if (result_.extensions.size() < kMaxExtensions &&
          std::none_of(result_.extensions.begin(), result_.extensions.end(),
                       [&](const SidebarExtension& x) { return x.id == e.id; })) {
        e.profile_id = profile_id_;
        result_.extensions.push_back(std::move(e));
      }
    }
    tweaks_ = std::move(read.tweaks);
    result_.skipped.bad_urls += read.bookmarks.skipped;
    AppendSkippedItems(result_.skipped_items, std::move(read.bookmarks.skipped_items));
    bookmarks_ = std::move(read.bookmarks.nodes);
    TemplateURLService* urls =
        read.search_engine && profile_
            ? TemplateURLServiceFactory::GetForProfile(profile_.get())
            : nullptr;
    if (urls && !urls->loaded()) {
      // The engine is set once the profile's search engines load, before the import goes on.
      search_engine_ = std::move(read.search_engine);
      search_loaded_ = urls->RegisterOnLoadedCallback(base::BindOnce(
          &SidebarJob::OnSearchEnginesLoaded, weak_factory_.GetWeakPtr()));
      urls->Load();
      return;
    }
    if (urls) {
      search_engine_ = std::move(read.search_engine);
    }
    OnSearchEnginesLoaded();
  }

  void OnSearchEnginesLoaded() {
    SetSearchEngine();
    if (bookmarks_.empty() || first_space_id_.empty() || !model_) {
      bookmarks_.clear();
      NextProfileAfterExtras();
      return;
    }
    model_->GetImportMap(
        kSidebarSource, KeysOf(bookmarks_),
        base::BindOnce(&SidebarJob::OnBookmarkMap, weak_factory_.GetWeakPtr()));
  }

  // The source's engine becomes the Rio profile's default: the matching engine Rio already has, or a new one.
  void SetSearchEngine() {
    TemplateURLService* urls =
        profile_ ? TemplateURLServiceFactory::GetForProfile(profile_.get()) : nullptr;
    if (!search_engine_ || !urls || !urls->loaded()) {
      return;
    }
    const SidebarSearchEngine engine = std::move(*search_engine_);
    search_engine_.reset();
    if (std::optional<std::string> name = ApplySearchEngine(urls, engine)) {
      result_.search_engine = std::move(name);
    }
  }

  void OnBookmarkMap(std::map<std::string, std::string> import_map) {
    if (!model_ || !model_->FindSpace(first_space_id_)) {
      Stop(kCannotFinish);
      return;
    }
    ImportRows rows = PlanBookmarkRows(bookmarks_, first_space_id_, import_map,
                                       model_->tree(), base::BindRepeating(&NewId),
                                       service_->NowMs());
    model_->AddImportedRows(std::move(rows.rows));
    model_->PutImportMap(kSidebarSource, std::move(rows.mapped));
    result_.bookmarks += rows.tabs;
    result_.skipped.duplicates += rows.duplicates;
    result_.skipped.over_cap += rows.over_cap;
    bookmarks_.clear();
    NextProfileAfterExtras();
  }

  // The tweaks go to every profile that came over: the other browser has one set for all of its own.
  void AddTweaks() {
    CluSiteService* sites = profile_ ? GetCluSiteService(profile_.get()) : nullptr;
    int added = 0;
    for (SiteTweak& tweak : std::exchange(tweaks_, {})) {
      added += sites && sites->AddImportedTweak(std::move(tweak)) ? 1 : 0;
    }
    result_.tweaks = std::max(result_.tweaks, added);
    NextProfileAfterExtras();
  }

  void NextProfileAfterExtras() {
    CluSiteService* sites = tweaks_.empty() || !profile_ ? nullptr : GetCluSiteService(profile_.get());
    if (sites) {
      sites->WhenLoaded(base::BindOnce(&SidebarJob::AddTweaks, weak_factory_.GetWeakPtr()));
      return;
    }
    if (!WantsSecrets()) {
      NextProfileAfterSecrets();
      return;
    }
    if (aes_key_) {
      ReadSecrets();
      return;
    }
    if (result_.secrets_denied) {
      NextProfileAfterSecrets();
      return;
    }
    // The keychain is asked once per import; macOS shows its own Allow prompt, which blocks this read.
    Report("keychain");
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, kBlocking, service_->SecretSource(kSidebarSafeStorageService, kSidebarSafeStorageAccount),
        base::BindOnce(&SidebarJob::OnSecret, weak_factory_.GetWeakPtr()));
  }

  void OnSecret(std::optional<std::string> secret) {
    aes_key_ = secret ? DeriveSafeStorageKey(*secret) : std::nullopt;
    if (secret) {
      OPENSSL_cleanse(secret->data(), secret->size());
    }
    if (!aes_key_) {
      result_.secrets_denied = true;
      NextProfileAfterSecrets();
      return;
    }
    ReadSecrets();
  }

  void ReadSecrets() {
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    Report("secrets");
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadSidebarSecrets, service_->Root(), p.key, *aes_key_,
                       options_, service_->NowMs(), TempRoot()),
        base::BindOnce(&SidebarJob::OnSecrets, weak_factory_.GetWeakPtr()));
  }

  void OnSecrets(ProfileSecrets read) {
    if (!profile_) {
      Stop(kCannotFinish);
      return;
    }
    result_.secrets_skipped.undecryptable += read.skips.undecryptable;
    result_.secrets_skipped.bad_rows += read.skips.bad_rows;
    result_.secrets_skipped.over_cap += read.skips.over_cap;
    cookies_ = std::move(read.cookies);
    logins_adder_ = AddLogins(profile_.get(), read.logins,
                              base::BindOnce(&SidebarJob::OnLoginsAdded, weak_factory_.GetWeakPtr()));
  }

  void OnLoginsAdded(AddedLogins added) {
    logins_adder_.reset();
    result_.passwords += added.added;
    result_.secrets_skipped.bad_rows += added.dropped;
    if (added.profile_gone || !profile_) {
      Stop(kCannotFinish);
      return;
    }
    const std::vector<SidebarCookie> cookies = std::move(cookies_);
    cookies_.clear();
    SetCookies(profile_.get(), std::string(), cookies,
               base::BindOnce(&SidebarJob::OnCookiesSet, weak_factory_.GetWeakPtr()));
  }

  void OnCookiesSet(int set, int bad) {
    result_.cookies += set;
    result_.secrets_skipped.bad_rows += bad;
    NextProfileAfterSecrets();
  }

  // Site storage and permissions come with the sign-ins (the cookies checkbox), addresses with their own.
  void NextProfileAfterSecrets() {
    if (!profile_) {
      NextProfileAfterSite();
      return;
    }
    const SidebarProfilePlan& p = plan_.profiles[profile_index_];
    Report("site data");
    const SiteDataOptions options{
        .storage = options_.cookies && WantsSecrets(),
        .permissions = options_.cookies && WantsSecrets(),
        .addresses = options_.autofill};
    HistoryRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ReadSidebarSiteData, service_->Root(), p.key, profile_->GetPath(),
                       options, TempRoot()),
        base::BindOnce(&SidebarJob::OnSiteData, weak_factory_.GetWeakPtr()));
  }

  void OnSiteData(SiteDataRead read) {
    if (profile_) {
      int skipped = read.skipped;
      result_.site_storage += read.storage.sites();
      result_.permissions += SetPermissions(profile_.get(), read.permissions, &skipped);
      result_.addresses += AddAddresses(profile_.get(), read.addresses);
      result_.secrets_skipped.bad_rows += skipped;
    }
    NextProfileAfterSite();
  }

  void NextProfileAfterSite() {
    ++profile_index_;
    NextProfile();
  }

  void Progress() { Report("writing"); }

  void Report(const char* phase) {
    service_->SetProgress(
        ImportProgress{.source = "arc",
                       .phase = phase,
                       .done = done_count_,
                       .total = total_,
                       .skipped = result_.skipped.total(),
                       .steps = SidebarImportSteps(options_, result_, phase, profile_index_, plan_.profiles.size())});
  }

  // Whether this profile's passwords and sign-ins come over; the user can leave one out.
  bool WantsSecrets() const {
    return (options_.passwords || options_.cookies) &&
           (!options_.secret_profiles ||
            std::ranges::contains(*options_.secret_profiles, plan_.profiles[profile_index_].key));
  }

  void Stop(const std::string& error) {
    LOG(WARNING) << "clu: sidebar import stopped: " << error;
    result_.error = error;
    Answer(result_);
  }

  void Answer(base::expected<SidebarImportResult, ImportStartError> result) {
    aes_key_.reset();
    SidebarCallback done = std::move(done_);
    CluImportService* service = service_;
    // A second try at the passwords lists no extensions; the first run's stay on offer.
    if (result.has_value() && !options_.secrets_only) {
      service->imported_extensions_ = result.value().extensions;
    }
    if (result.has_value() && !result->error) {
      service->RecordSource("arc");
    }
    service->Finish();
    std::move(done).Run(std::move(result));
  }

  const raw_ptr<CluImportService> service_;
  const SidebarImportOptions options_;
  SidebarReplacer replace_;
  SidebarCallback done_;
  // Set once the keychain answered with a usable secret; wiped once the last profile's secrets are read.
  std::optional<SafeStorageKey> aes_key_;
  // The cookies read with a profile's logins, held while the password store answers.
  std::vector<SidebarCookie> cookies_;
  std::unique_ptr<LoginsAdder> logins_adder_;
  SidebarPlan plan_;
  std::vector<SiteTweak> tweaks_;
  SidebarImportResult result_;
  SidebarSettings settings_;
  // Whether this run made the current profile.
  bool profile_created_ = false;
  size_t profile_index_ = 0;
  size_t space_index_ = 0;
  std::string profile_id_;
  int total_ = 0;
  int done_count_ = 0;
  std::vector<ImportedVisit> visits_;
  // The current source profile's first space, where its bookmarks land, and its bookmarks while they are written.
  std::string first_space_id_;
  std::vector<ImportNode> bookmarks_;
  // Archived tabs by space key ("" for a space the file no longer has), and the ones being written.
  std::map<std::string, std::vector<SidebarArchiveItem>> archive_;
  std::vector<SidebarArchiveItem> archive_rows_;
  // The current profile's tabs whose icons come along.
  std::vector<CluSidebarIcons::Item> icons_;
  // The current space's {source key, row id}, for its splits.
  std::map<std::string, std::string> space_rows_;
  std::optional<SidebarSearchEngine> search_engine_;
  base::CallbackListSubscription search_loaded_;
  base::WeakPtr<Profile> profile_;
  base::WeakPtr<CluModelService> model_;
  base::WeakPtrFactory<SidebarJob> weak_factory_{this};
};

// CluImportService -------------------------------------------------------------

// static
CluImportService* CluImportService::Get() {
  if (!g_browser_process || !CluSpacesService::Get()) {
    return nullptr;
  }
  static base::NoDestructor<CluImportService> instance;
  return instance.get();
}

CluImportService::CluImportService()
    : clock_(base::DefaultClock::GetInstance()) {
  // What an import a quit cut short left behind.
  if (const base::FilePath root = TempRoot(); !root.empty()) {
    HistoryRunner()->PostTask(
        FROM_HERE, base::BindOnce(base::IgnoreResult(&base::DeletePathRecursively),
                                  root));
  }
  // The links follow apps installed or removed since the last launch.
  LinkNativeHosts();
}

CluImportService::~CluImportService() = default;

void CluImportService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void CluImportService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

base::FilePath CluImportService::Root() const {
  if (root_for_testing_) {
    return *root_for_testing_;
  }
  // Hidden checks against the fixture folder (an absolute path).
  const base::CommandLine& command_line = *base::CommandLine::ForCurrentProcess();
  if (command_line.HasSwitch(kImportRootSwitch)) {
    const base::FilePath root = command_line.GetSwitchValuePath(kImportRootSwitch);
    return root.IsAbsolute() && !root.ReferencesParent() ? root : base::FilePath();
  }
  // Every Chromium test binary runs with --test-type: no root, so a test that forgot to set one reads nothing real.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kTestType)) {
    return base::FilePath();
  }
  base::FilePath home;
  return base::PathService::Get(base::DIR_HOME, &home) ? home
                                                       : base::FilePath();
}

bool CluImportService::UsesHomeRoot() const {
  const base::CommandLine& command_line = *base::CommandLine::ForCurrentProcess();
  return !root_for_testing_ && !command_line.HasSwitch(kImportRootSwitch) &&
         !command_line.HasSwitch(switches::kTestType);
}

int64_t CluImportService::NowMs() const {
  return clock_->Now().InMillisecondsSinceUnixEpoch();
}

void CluImportService::Detect(
    bool quick,
    base::OnceCallback<void(ImportDetection)> done) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kBlocking,
      quick ? base::BindOnce(&DetectFolders, Root())
            : base::BindOnce(&DetectAll, Root(), UsesHomeRoot()),
      base::BindOnce(
          [](base::WeakPtr<CluImportService> service,
             base::OnceCallback<void(ImportDetection)> done,
             ImportDetection detection) {
            if (service) {
              detection.previous =
                  static_cast<int>(service->PreviousSidebarProfiles().size());
            }
            std::move(done).Run(std::move(detection));
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(done)));
}

std::vector<std::string> CluImportService::PreviousSidebarProfiles() const {
  std::vector<std::string> ids;
  CluSpacesService* spaces = CluSpacesService::Get();
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!spaces) {
    return ids;
  }
  std::set<std::string> mapped;
  if (local_state) {
    const std::string prefix = MapKey("profile:");
    for (const auto [key, value] : local_state->GetDict(kCluImportMapPref)) {
      if (key.starts_with(prefix) && value.is_string()) {
        mapped.insert(value.GetString());
      }
    }
  }
  for (const ProfileEntry& profile : spaces->list().profiles()) {
    if (!profile.is_default &&
        (mapped.contains(profile.id) || IsBrokenImportName(profile.name))) {
      ids.push_back(profile.id);
    }
  }
  return ids;
}

void CluImportService::ForgetSidebarImport() {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state) {
    return;
  }
  const std::string prefix = base::StrCat({kSidebarSource, "|"});
  ScopedDictPrefUpdate update(local_state, kCluImportMapPref);
  std::vector<std::string> keys;
  for (const auto [key, value] : *update) {
    if (key.starts_with(prefix)) {
      keys.push_back(key);
    }
  }
  for (const std::string& key : keys) {
    update->Remove(key);
  }
}

void CluImportService::RunChrome(ChromeImportRequest request,
                                 ChromeCallback done) {
  if (running_) {
    std::move(done).Run(base::unexpected(ImportStartError::kBusy));
    return;
  }
  const SpaceEntry* space =
      CluSpacesService::Get()->list().FindSpace(request.target_space_id);
  const bool valid = request.origin == ImportOrigin::kChrome    ? IsChromeProfileDir(request.profile_dir)
                     : request.origin == ImportOrigin::kBrowser ? FindImportSource(request.browser) != nullptr
                     : request.origin == ImportOrigin::kFile    ? request.file.IsAbsolute()
                                                                : true;
  if (!space || !valid) {
    std::move(done).Run(base::unexpected(ImportStartError::kNotFound));
    return;
  }
  running_ = true;
  chrome_job_ = std::make_unique<ChromeJob>(this, std::move(request),
                                            space->profile_id, std::move(done));
  chrome_job_->Start();
}

void CluImportService::RunSidebar(SidebarImportOptions options, SidebarReplacer replace, SidebarCallback done) {
  if (running_) {
    std::move(done).Run(base::unexpected(ImportStartError::kBusy));
    return;
  }
  if (options.secrets_only) {
    options = SidebarImportOptions{.passwords = options.passwords,
                                   .cookies = options.cookies,
                                   .favorites = false,
                                   .pinned = false,
                                   .today = false,
                                   .history = false,
                                   .bookmarks = false,
                                   .search_engine = false,
                                   .extensions = false,
                                   .tweaks = false,
                                   .autofill = false,
                                   .archive = false,
                                   .secrets_only = true,
                                   .secret_profiles = std::move(options.secret_profiles)};
  }
  running_ = true;
  sidebar_job_ = std::make_unique<SidebarJob>(this, std::move(options), std::move(replace), std::move(done));
  sidebar_job_->Start();
}

void CluImportService::Preview(base::OnceCallback<void(SidebarPreview)> done) {
  base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, kBlocking, base::BindOnce(&ReadPreview, Root()),
                                               std::move(done));
}

void CluImportService::RecordSource(const std::string& key) {
  PrefService* local_state = g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!local_state) {
    return;
  }
  if (std::ranges::none_of(local_state->GetList(kCluImportedFromPref),
                           [&](const base::Value& v) { return v.is_string() && v.GetString() == key; })) {
    ScopedListPrefUpdate update(local_state, kCluImportedFromPref);
    update->Append(key);
  }
  LinkNativeHosts();
}

void CluImportService::LinkNativeHosts() {
  PrefService* local_state = g_browser_process ? g_browser_process->local_state() : nullptr;
  base::FilePath dest;
  const base::FilePath root = Root();
  if (!local_state || root.empty() || !base::PathService::Get(chrome::DIR_USER_NATIVE_MESSAGING, &dest)) {
    return;
  }
  std::vector<std::string> imported;
  for (const base::Value& key : local_state->GetList(kCluImportedFromPref)) {
    if (key.is_string()) {
      imported.push_back(key.GetString());
    }
  }
  // The folders all users share count only for the real home, never for a fixture.
  const bool system = UsesHomeRoot();
  HistoryRunner()->PostTask(FROM_HERE, base::BindOnce(
                                           [](base::FilePath dest, base::FilePath root,
                                              std::vector<std::string> imported, bool system) {
                                             LinkNativeMessagingHosts(dest,
                                                                      NativeMessagingFolders(root, imported, system));
                                           },
                                           dest, root, std::move(imported), system));
}

void CluImportService::SetProgress(std::optional<ImportProgress> progress) {
  progress_ = std::move(progress);
  for (Observer& observer : observers_) {
    observer.OnImportProgress();
  }
}

void CluImportService::Finish() {
  running_ = false;
  // The spaces, the profiles and the import map: a crash after "Import finished" must not lose what the rows need.
  if (CluSpacesService* spaces = CluSpacesService::Get()) {
    spaces->FlushRegistry();
  }
  // The job calls this from its own method and returns right after; it goes once the stack unwinds.
  if (chrome_job_) {
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(chrome_job_));
  }
  if (sidebar_job_) {
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(sidebar_job_));
  }
  SetProgress(std::nullopt);
}

void CluImportService::SetRootForTesting(std::optional<base::FilePath> root) {
  root_for_testing_ = std::move(root);
}

base::OnceCallback<std::optional<std::string>()> CluImportService::SecretSource(const char* service,
                                                                               const char* account) const {
  if (secret_for_testing_) {
    return base::BindOnce([](std::optional<std::string> s) { return s; }, *secret_for_testing_);
  }
  // Test binaries and hidden checks against the fixture never ask the real keychain.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kTestType) ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(kImportRootSwitch)) {
    return base::BindOnce([]() -> std::optional<std::string> { return std::nullopt; });
  }
  return base::BindOnce(&ReadSafeStorageSecret, service, account);
}

void CluImportService::SetSafeStorageSecretForTesting(std::optional<std::string> secret) {
  secret_for_testing_ = std::move(secret);
}

const SidebarExtension* CluImportService::FindImportedExtension(std::string_view id) const {
  auto it = std::find_if(imported_extensions_.begin(), imported_extensions_.end(),
                         [&](const SidebarExtension& e) { return e.id == id; });
  return it == imported_extensions_.end() ? nullptr : &*it;
}

void CluImportService::SetImportedExtensionsForTesting(std::vector<SidebarExtension> extensions) {
  imported_extensions_ = std::move(extensions);
}

// static
void CluImportService::SetCookieManagerForTesting(network::mojom::CookieManager* manager) {
  g_cookie_manager_for_testing = manager;
}

// static
void CluImportService::SetPasswordStoreForTesting(password_manager::PasswordStoreInterface* store) {
  g_password_store_for_testing = store;
}

void CluImportService::SetClockForTesting(const base::Clock* clock) {
  clock_ = clock ? clock : base::DefaultClock::GetInstance();
}

}  // namespace clu
