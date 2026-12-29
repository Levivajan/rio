// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_IMPORT_SERVICE_H_
#define CLU_BROWSER_IMPORTER_CLU_IMPORT_SERVICE_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/types/expected.h"
#include "clu/browser/importer/clu_arc_secrets.h"
#include "clu/browser/importer/clu_browser_export.h"
#include "clu/browser/importer/clu_import_detect.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "clu/browser/importer/clu_import_sources.h"
#include "clu/browser/importer/clu_sidebar_file.h"
#include "clu/browser/importer/clu_sidebar_icons.h"

namespace base {
class Clock;
}  // namespace base

namespace network::mojom {
class CookieManager;
}  // namespace network::mojom

namespace password_manager {
class PasswordStoreInterface;
}  // namespace password_manager

// The Chrome and sidebar-file imports, on Chromium.
// Files are read on a blocking pool and only read; rows are written on the UI thread through each profile's
// CluModelService, history through the profile's HistoryService, spaces and profiles through CluSpacesService and
// themes through CluAppSettings.
//
// - Chrome: bookmarks land as a pinned folder "Imported from Chrome" in the target space (its profile's model), with
//   "Bookmarks bar", "Other bookmarks" and "Mobile bookmarks" and the original tree inside; history becomes visits of
//   the target space's profile. The profile's clu.db import map makes a re-import add nothing.
// - Site data (clu_site_data.h): after the passwords and cookies, the site storage (staged, merged
//   at the next launch) and site permissions with the sign-ins, the saved addresses always, and Chrome's default
//   search engine.
// - Passwords and cookies: after each source profile's history, copies of its Login Data and Cookies are
//   decrypted with the key from the keychain item "Arc Safe Storage" (Google Chrome's: "Chrome Safe Storage") and
//   written to the Rio profile's password store and cookie jar. A denied keychain prompt skips both and says so.
// - Sidebar file: one Clu profile (a Chromium profile) per source profile, each source space a space on it with its
//   name, emoji and theme, its pinned tree, and the profile's favorites. The import map in Local State finds the
//   profiles and spaces a previous run made; each profile's clu.db the rows. The space and profile caps are checked
//   before anything is written.
//
// - Other browsers (clu_import_sources.h), their export files (clu_browser_export.h) and macOS's own browser: as Chrome,
//   into one space, with the last session's open tabs as Today tabs; a source without a kind of data brings none.
// - Archive: the tabs the sidebar file's browser archived in the last 90 days join the archive, at the time they were
//   archived there.
//
// Every path resolves under the import root: the home directory, the root a test sets, or the folder
// --rio-import-root names (hidden checks with the fixture; the keychain is then never asked). Under --test-type (every
// Chromium test binary) there is no root unless a test sets one, so tests never read real browser data. One import
// runs at a time. One instance for the browser process, on the UI thread.
namespace clu {

// The folder in the user data directory that holds the copy of Chrome's History while an import reads it.
inline constexpr base::FilePath::CharType kImportTempDirName[] =
    FILE_PATH_LITERAL("CluImportTemp");

enum class ImportStartError {
  // Another import is running.
  kBusy,
  // No such space, Chrome profile or sidebar file.
  kNotFound,
};

// One thing an import brings, as its progress tile shows it.
struct ImportStep {
  // The checkbox's name in the contract ("pinned", "history", ...), or "spaces".
  std::string id;
  enum class State { kWaiting, kWorking, kDone, kFailed } state = State::kWaiting;
  // What came over so far.
  int count = 0;

  bool operator==(const ImportStep&) const = default;
};

struct ImportProgress {
  // "chrome", "browser" (another browser, or a file one exported) or "arc" (the contract's name for the sidebar file).
  std::string source;
  std::string phase;
  int done = 0;
  int total = 0;
  int skipped = 0;
  // Only the things this import was asked for, in the order they come.
  std::vector<ImportStep> steps = {};
};

// Where a profile import reads from.
enum class ImportOrigin {
  // Google Chrome's data folder, one of its channels.
  kChrome,
  // Another browser of clu_import_sources.h.
  kBrowser,
  // A file or folder a browser exported, which the user picked (clu_browser_export.h).
  kFile,
  // macOS's own browser: bookmarks and history, with Full Disk Access.
  kSystem,
};

struct ChromeImportRequest {
  ImportOrigin origin = ImportOrigin::kChrome;
  // kBrowser: the ImportSource key. `profile_dir` names one of its profiles.
  std::string browser;
  // kFile: what the user picked in the open panel, never a path from the page.
  base::FilePath file;
  // The profile folder in the channel's data folder.
  ChromeChannel channel = ChromeChannel::kStable;
  std::string profile_dir;
  bool bookmarks = false;
  bool history = false;
  // The last session's open tabs, as Today tabs.
  bool tabs = false;
  // kBrowser: the spaces that browser keeps for this profile (clu_space_files.h), as Rio spaces of the target space's
  // profile, and their favorites.
  bool spaces = false;
  // Saved passwords and cookies, with the key from the keychain item "Chrome Safe Storage".
  bool passwords = false;
  bool cookies = false;
  // Saved addresses into Autofill, and Chrome's default search engine as Rio's.
  bool autofill = false;
  bool search_engine = false;
  std::string target_space_id;
};

struct ChromeImportResult {
  int bookmarks = 0;
  int history = 0;
  int tabs = 0;
  // Spaces made, and what is in them: pinned and Today tabs, and favorites of the profile.
  int spaces = 0;
  int space_tabs = 0;
  int favorites = 0;
  // Tabs that browser had archived, into the archive of their space.
  int archived = 0;
  // Into the target space's Rio profile: its password store and its cookie jar.
  int passwords = 0;
  int cookies = 0;
  // The user denied the keychain prompt (or there was no key): no passwords or cookies came over.
  bool secrets_denied = false;
  // The other browser's passwords have a primary password, so none came over; its CSV export has them.
  bool passwords_locked = false;
  // Site data: sites whose Local Storage or IndexedDB was staged (it goes in at the next launch), site
  // permissions and saved addresses written, and the default search engine when it became Rio's.
  int site_storage = 0;
  int permissions = 0;
  int addresses = 0;
  std::optional<std::string> search_engine;
  // Includes passwords and cookies that didn't decrypt, junk rows, rows past the caps, and a Bookmarks or History
  // file that didn't read (the rest still comes over).
  int skipped = 0;
  // The bookmarks and tabs among them, for the summary's list.
  std::vector<ImportSkippedItem> skipped_items;
  // Set when the import stopped early; what was imported before it stays.
  std::optional<std::string> error;
};

// A Web Store extension a source profile had: its store id and its name.
struct SidebarExtension {
  std::string id;
  std::string name;
  // The Rio profile its source profile became: Reinstall installs it there.
  std::string profile_id;
};

struct SidebarImportResult {
  int profiles = 0;
  int spaces = 0;
  int pinned = 0;
  int today = 0;
  int favorites = 0;
  // Tabs the source had archived, into the archive of the Rio profile their space is in.
  int archived = 0;
  // The other browser's changes to sites, now Site tweaks.
  int tweaks = 0;
  // Visits from each source profile's History file, into the Rio profile it became.
  int history = 0;
  // Bookmarks from each source profile's Bookmarks file, as a pinned folder in its first space.
  int bookmarks = 0;
  // Saved passwords and cookies, each into the Rio profile its source profile became.
  int passwords = 0;
  int cookies = 0;
  // The source's default search engine when it set one and it became the Rio profile's default.
  std::optional<std::string> search_engine;
  // Web Store extensions the source profiles had, for the summary's one-click reinstall.
  std::vector<SidebarExtension> extensions;
  // The user denied the keychain prompt (or there was no key): no passwords or cookies came over.
  bool secrets_denied = false;
  // Site data: sites whose Local Storage or IndexedDB was staged (it goes in at the next launch), site
  // permissions and saved addresses, each into the Rio profile its source profile became.
  int site_storage = 0;
  int permissions = 0;
  int addresses = 0;
  SidebarSkips skipped;
  // Passwords and cookies that didn't decrypt, junk rows and rows past the caps.
  SidebarSecretsSkips secrets_skipped;
  // The tabs, notes and bookmarks among the skipped, for the summary's list.
  std::vector<ImportSkippedItem> skipped_items;
  std::optional<std::string> error;
  // The Rio space the source's first space became: the window shows it once the import ends.
  std::string main_space_id;
};

// What the sidebar import brings; spaces and profiles always come over, the rest is one checkbox each.
struct SidebarImportOptions {
  bool passwords = false;
  bool cookies = false;
  bool favorites = true;
  bool pinned = true;
  bool today = true;
  bool history = true;
  bool bookmarks = true;
  bool search_engine = true;
  bool extensions = true;
  // The changes it keeps for sites, as Site tweaks.
  bool tweaks = true;
  // Saved addresses into Autofill.
  bool autofill = true;
  // Re-import: the profiles a previous import made, and the "Imported N" ones a broken earlier run left,
  // go first, with their spaces; the user said yes to replacing them. Only for the whole file (Replaces()).
  bool replace = false;
  // Tabs the source archived in the last 90 days.
  bool archive = true;
  // The spaces to bring, by SidebarSpacePlan key; nullopt brings all.
  std::optional<std::vector<std::string>> spaces;
  // Only the passwords and cookies, into the profiles an earlier import made: a second try after a denied keychain
  // prompt. It makes no profile and no space.
  bool secrets_only = false;
  // The source profiles (SidebarProfilePlan keys) whose passwords and sign-ins come over; nullopt is all of them.
  std::optional<std::vector<std::string>> secret_profiles;

  // Whether the earlier import goes: never for part of the file, since what the user left out would not come back.
  bool Replaces() const { return replace && !secrets_only && !spaces && !secret_profiles; }
};

// import.preview: a space of the sidebar file, before anything is imported.
struct SidebarSpacePreview {
  std::string key;
  std::string name;
  std::optional<std::string> emoji;
  int pinned = 0;
  int today = 0;
  std::string profile_key;
  std::optional<SpaceTheme> theme;
  // The first rows of the pinned tree and the Today list, as the sidebar would show them.
  struct Row {
    std::string title;
    bool folder = false;
    // Folders above it; a closed folder's rows are left out.
    int depth = 0;
    std::optional<std::string> icon;
  };
  std::vector<Row> pinned_rows;
  std::vector<Row> today_rows;
};
struct SidebarProfilePreview {
  std::string key;
  // Empty when the source has no name for it.
  std::string name;
  std::vector<std::string> favorites;
};
struct SidebarPreview {
  std::optional<std::string> error;
  std::vector<SidebarSpacePreview> spaces;
  std::vector<SidebarProfilePreview> profiles;
};

// Where each thing an import was asked for stands. `phase` is ImportProgress::phase; `profile` counts from 0.
std::vector<ImportStep> SidebarImportSteps(const SidebarImportOptions& options,
                                           const SidebarImportResult& result,
                                           std::string_view phase,
                                           size_t profile,
                                           size_t profiles);
std::vector<ImportStep> ProfileImportSteps(const ChromeImportRequest& request,
                                           const ChromeImportResult& result,
                                           std::string_view phase);

struct ImportDetection {
  ChromeDetection chrome;
  std::vector<ImportSourceDetection> sources;
  SystemBrowserAccess system = SystemBrowserAccess::kNone;
  bool sidebar = false;
  // Profiles a previous sidebar import made (PreviousSidebarProfiles()); the UI asks before replacing them.
  int previous = 0;
  // Whether Google Chrome's data folder, or any other browser's, exists.
  bool chrome_seen = false;
  bool other_seen = false;
  // Which the others are: the keys of ImportSources() and the one that comes with macOS.
  std::vector<std::string> browsers_seen;
  bool system_seen = false;
};

class CluImportService {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // app.import changed.
    virtual void OnImportProgress() = 0;
  };

  using ChromeCallback = base::OnceCallback<void(
      base::expected<ChromeImportResult, ImportStartError>)>;
  using SidebarCallback = base::OnceCallback<void(
      base::expected<SidebarImportResult, ImportStartError>)>;
  // Removes the profiles an earlier import made, with their spaces and windows, then runs the closure.
  using SidebarReplacer = base::OnceCallback<void(std::vector<std::string>, base::OnceClosure)>;

  static CluImportService* Get();

  CluImportService(const CluImportService&) = delete;
  CluImportService& operator=(const CluImportService&) = delete;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // import.detect: Chrome profiles with their names, and whether a sidebar file exists. Nothing else is read. `quick`
  // looks only whether each browser's own folder is there and reads nothing in one: macOS warns when an app opens
  // another app's data, and the first-run screen asks before the user wanted anything.
  void Detect(bool quick, base::OnceCallback<void(ImportDetection)> done);
  // One profile of another browser (or a file one exported) into one space.
  void RunChrome(ChromeImportRequest request, ChromeCallback done);
  // The sidebar file's spaces; the user asked to pick among them.
  void Preview(base::OnceCallback<void(SidebarPreview)> done);
  // Passwords and cookies need the other browser's keychain secret: macOS asks the user once per import.
  // `replace` (with options.replace) removes the earlier import. It runs only once the file is read and its spaces fit,
  // so an import that can't go on leaves the earlier one alone. An import of part of the file (`spaces`,
  // `secret_profiles`) never replaces: what the user left out would be gone for good.
  void RunSidebar(SidebarImportOptions options, SidebarReplacer replace, SidebarCallback done);

  bool running() const { return running_; }
  // The Rio profiles a previous sidebar import made (the import map's profile entries) and the ones a broken earlier
  // run named "Imported" or "Imported N"; never the default profile.
  std::vector<std::string> PreviousSidebarProfiles() const;
  // Drops the sidebar entries of the import map, so the next import makes its profiles and spaces again.
  void ForgetSidebarImport();
  const std::optional<ImportProgress>& progress() const { return progress_; }
  // An extension the last sidebar import listed, or null: Reinstall installs only those.
  const SidebarExtension* FindImportedExtension(std::string_view id) const;

  // Tests: the import root, the clock, and the directory History copies go to.
  void SetRootForTesting(std::optional<base::FilePath> root);
  void SetClockForTesting(const base::Clock* clock);
  // Tests: the keychain secret the import uses instead of asking the keychain; nullopt acts as a denied prompt. Under
  // --test-type without this the import never touches the keychain and acts as denied.
  void SetSafeStorageSecretForTesting(std::optional<std::string> secret);
  void SetImportedExtensionsForTesting(std::vector<SidebarExtension> extensions);
  // Tests: the cookie manager imported cookies go to instead of the profile's, or null for the profile's.
  static void SetCookieManagerForTesting(network::mojom::CookieManager* manager);
  // Tests: the password store imported logins go to instead of the profile's, or null for the profile's.
  static void SetPasswordStoreForTesting(password_manager::PasswordStoreInterface* store);

 private:
  friend base::NoDestructor<CluImportService>;
  class ChromeJob;
  class SidebarJob;

  CluImportService();
  ~CluImportService();

  // The root imports read under, or empty for none.
  base::FilePath Root() const;
  // Whether Root() is the real home folder (no test root, fixture switch or --test-type).
  bool UsesHomeRoot() const;
  int64_t NowMs() const;
  // Reads the keychain item's secret on a blocking thread: the real keychain, the test secret, or none under
  // --test-type.
  base::OnceCallback<std::optional<std::string>()> SecretSource(const char* service, const char* account) const;
  // The user imported from `key` (clu_native_messaging.h): its folder counts from now on, and the links follow.
  void RecordSource(const std::string& key);
  // Links password managers' native messaging hosts, off the UI thread.
  void LinkNativeHosts();
  void SetProgress(std::optional<ImportProgress> progress);
  void Finish();

  bool running_ = false;
  std::optional<ImportProgress> progress_;
  std::vector<SidebarExtension> imported_extensions_;
  std::optional<base::FilePath> root_for_testing_;
  std::optional<std::optional<std::string>> secret_for_testing_;
  raw_ptr<const base::Clock> clock_;
  std::unique_ptr<ChromeJob> chrome_job_;
  std::unique_ptr<SidebarJob> sidebar_job_;
  CluSidebarIcons sidebar_icons_;
  base::ObserverList<Observer> observers_;
  base::WeakPtrFactory<CluImportService> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_IMPORT_SERVICE_H_
