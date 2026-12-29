// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_move_to_applications.h"

#include <string>

#include "base/files/file_util.h"
#include "base/version.h"

namespace clu {

namespace {

constexpr char kSystemApplications[] = "/Applications";

bool IsUnder(const base::FilePath& path, const base::FilePath& dir) {
  return !dir.empty() && dir.IsParent(path);
}

}  // namespace

CluAppLocation ClassifyAppLocation(const base::FilePath& bundle, const base::FilePath& home, bool on_disk_image) {
  // A translocated copy sits under /private/var/folders/.../AppTranslocation/<uuid>/d/Rio.app.
  for (const std::string& part : bundle.GetComponents()) {
    if (part == "AppTranslocation") {
      return CluAppLocation::kTranslocated;
    }
  }
  if (IsUnder(bundle, base::FilePath(kSystemApplications)) ||
      (!home.empty() && IsUnder(bundle, home.Append("Applications")))) {
    return CluAppLocation::kApplications;
  }
  return on_disk_image ? CluAppLocation::kDiskImage : CluAppLocation::kElsewhere;
}

CluMoveOfferDecision DecideMoveOffer(bool no_first_run,
                                     bool test_type,
                                     bool headless,
                                     bool declined_before,
                                     CluAppLocation location) {
  if (test_type) {
    return CluMoveOfferDecision::kTestBinary;
  }
  if (no_first_run) {
    return CluMoveOfferDecision::kNoFirstRun;
  }
  if (headless) {
    return CluMoveOfferDecision::kHeadless;
  }
  if (location == CluAppLocation::kApplications) {
    return CluMoveOfferDecision::kInApplications;
  }
  if (declined_before) {
    return CluMoveOfferDecision::kDeclinedBefore;
  }
  return CluMoveOfferDecision::kOffer;
}

bool InstalledCopyIsSameOrNewer(const std::string& installed_id,
                                const std::string& installed,
                                const std::string& running_id,
                                const std::string& running) {
  // A dev build or another app at Applications/Rio.app is replaced, never opened in place of this one.
  if (installed_id.empty() || installed_id != running_id) {
    return false;
  }
  const base::Version installed_version(installed);
  const base::Version running_version(running);
  return installed_version.IsValid() && running_version.IsValid() &&
         installed_version.CompareTo(running_version) >= 0;
}

base::FilePath MoveDestinationDir(bool system_applications_writable, const base::FilePath& home) {
  return system_applications_writable ? base::FilePath(kSystemApplications) : home.Append("Applications");
}

base::FilePath ResolveAppPath(const base::FilePath& path) {
  base::FilePath resolved = base::MakeAbsoluteFilePath(path);
  return resolved.empty() ? path : resolved;
}

}  // namespace clu
