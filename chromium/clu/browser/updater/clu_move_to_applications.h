// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UPDATER_CLU_MOVE_TO_APPLICATIONS_H_
#define CLU_BROWSER_UPDATER_CLU_MOVE_TO_APPLICATIONS_H_

#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/process/process_handle.h"

class PrefService;

// On a launch from outside /Applications and ~/Applications (the mounted Rio.dmg, ~/Downloads, an App
// Translocation path, anywhere else) Rio offers once, before its first window, to move itself into Applications.
namespace clu {

// Where the running bundle lives, judged on its resolved path (symlinks followed).
enum class CluAppLocation {
  kApplications,  // /Applications or ~/Applications, at any depth
  kDiskImage,     // a mounted disk image
  kTranslocated,  // a Gatekeeper App Translocation copy
  kElsewhere,     // ~/Downloads, the Desktop, an external drive, ...
};

// Why a launch did or did not show the offer.
enum class CluMoveOfferDecision {
  kNotChecked,
  kNoFirstRun,      // --no-first-run
  kTestBinary,      // --test-type: browser tests and every Chromium test binary
  kHeadless,        // --headless: nobody can answer an alert
  kDeclinedBefore,  // Not Now was chosen before (kCluMoveToApplicationsDeclinedPref)
  kInApplications,
  kOffer,
};

// `bundle` and `home` are resolved paths; `on_disk_image` tells whether `bundle`'s volume is a disk image.
CluAppLocation ClassifyAppLocation(const base::FilePath& bundle, const base::FilePath& home, bool on_disk_image);

CluMoveOfferDecision DecideMoveOffer(bool no_first_run,
                                     bool test_type,
                                     bool headless,
                                     bool declined_before,
                                     CluAppLocation location);

// The folder the copy goes to: /Applications when it is writable, else ~/Applications (never an admin password).
base::FilePath MoveDestinationDir(bool system_applications_writable, const base::FilePath& home);

// True when the Rio already in Applications (CFBundleIdentifier `installed_id`, CFBundleVersion `installed`) is the
// same app as the one running (`running_id`) and the same or newer version (`running`), so Move opens it instead of
// replacing it. False when the identifiers differ or either one or either version is missing or junk.
bool InstalledCopyIsSameOrNewer(const std::string& installed_id,
                                const std::string& installed,
                                const std::string& running_id,
                                const std::string& running);

// The resolved form of `path` (symlinks followed), or `path` itself when it cannot be resolved.
base::FilePath ResolveAppPath(const base::FilePath& path);

// The startup hook (patch chrome-browser-profiles-chrome_browser_main_extra_parts_profiles.cc.patch,
// PreProfileInit): runs after Local State loads and before any profile or window. On Move it copies the bundle,
// starts the new copy with the same arguments once this process is gone, and ends this process.
void MaybeOfferMoveToApplications(PrefService* local_state);

// The Mac steps of Move (clu_move_to_applications_mac.mm), public for the browser test.
// Removes com.apple.quarantine from `root` and everything inside it, so Gatekeeper does not translocate the copy.
void RemoveQuarantine(const base::FilePath& root);

// Copies `bundle` to `target` through a partial copy beside it, drops its quarantine and only then trashes an
// existing `target` and renames the copy in. On failure the partial copy is deleted, an existing `target` is left as
// it was, and `error` says why.
bool PlaceBundleCopy(const base::FilePath& bundle, const base::FilePath& target, std::string* error);

// The detached shell that waits for `pid` to end, opens `target` with the arguments appended after these, and only
// when that open succeeds detaches `image_to_eject` and trashes `to_trash` (each when not empty).
base::CommandLine::StringVector MoveRelaunchArgv(base::ProcessId pid,
                                                 const base::FilePath& target,
                                                 const base::FilePath& image_to_eject,
                                                 const base::FilePath& to_trash);

// What the last MaybeOfferMoveToApplications() decided, for the browser test.
CluMoveOfferDecision LastMoveOfferDecisionForTesting();

}  // namespace clu

#endif  // CLU_BROWSER_UPDATER_CLU_MOVE_TO_APPLICATIONS_H_
