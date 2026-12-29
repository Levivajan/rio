// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_move_to_applications.h"

#import <AppKit/AppKit.h>
#include <DiskArbitration/DiskArbitration.h>
#include <dlfcn.h>
#include <sys/mount.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/bundle_locations.h"
#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/command_line.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "clu/browser/spaces/clu_spaces_prefs.h"
#include "components/prefs/pref_service.h"

namespace clu {

namespace {

constexpr char kNoFirstRunSwitch[] = "no-first-run";
constexpr char kTestTypeSwitch[] = "test-type";
constexpr char kHeadlessSwitch[] = "headless";
constexpr char kQuarantineXattr[] = "com.apple.quarantine";

CluMoveOfferDecision g_last_decision = CluMoveOfferDecision::kNotChecked;

// The mount point of the volume holding `path`, or empty.
base::FilePath MountPointOf(const base::FilePath& path) {
  struct statfs fs;
  if (statfs(path.value().c_str(), &fs) != 0) {
    return base::FilePath();
  }
  return base::FilePath(fs.f_mntonname);
}

// True when `path` sits on a mounted disk image (DiskArbitration's device model "Disk Image").
bool IsOnDiskImage(const base::FilePath& path) {
  const base::FilePath mount = MountPointOf(path);
  if (mount.empty() || mount.value() == "/") {
    return false;
  }
  base::apple::ScopedCFTypeRef<DASessionRef> session(DASessionCreate(kCFAllocatorDefault));
  if (!session) {
    return false;
  }
  base::apple::ScopedCFTypeRef<CFURLRef> url = base::apple::FilePathToCFURL(mount);
  if (!url) {
    return false;
  }
  base::apple::ScopedCFTypeRef<DADiskRef> disk(
      DADiskCreateFromVolumePath(kCFAllocatorDefault, session.get(), url.get()));
  if (!disk) {
    return false;
  }
  base::apple::ScopedCFTypeRef<CFDictionaryRef> description(DADiskCopyDescription(disk.get()));
  if (!description) {
    return false;
  }
  CFStringRef model = base::apple::GetValueFromDictionary<CFStringRef>(description.get(),
                                                                       kDADiskDescriptionDeviceModelKey);
  return model && base::SysCFStringRefToUTF8(model) == "Disk Image";
}

// Where a Gatekeeper App Translocation copy came from (Security's SecTranslocate, looked up at run time), or empty.
base::FilePath TranslocationOriginal(const base::FilePath& bundle) {
  using OriginalPathFn = CFURLRef (*)(CFURLRef, CFErrorRef*);
  void* security = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
  if (!security) {
    return base::FilePath();
  }
  auto original_path = reinterpret_cast<OriginalPathFn>(dlsym(security, "SecTranslocateCreateOriginalPathForURL"));
  if (!original_path) {
    return base::FilePath();
  }
  base::apple::ScopedCFTypeRef<CFURLRef> url = base::apple::FilePathToCFURL(bundle);
  if (!url) {
    return base::FilePath();
  }
  base::apple::ScopedCFTypeRef<CFURLRef> original(original_path(url.get(), nullptr));
  if (!original) {
    return base::FilePath();
  }
  return base::apple::NSURLToFilePath(base::apple::CFToNSPtrCast(original.get()));
}

// True when a Rio runs from `bundle`.
bool IsRunningFrom(const base::FilePath& bundle) {
  const base::FilePath resolved = ResolveAppPath(bundle);
  for (NSRunningApplication* app in NSWorkspace.sharedWorkspace.runningApplications) {
    if (app.bundleURL && ResolveAppPath(base::apple::NSURLToFilePath(app.bundleURL)) == resolved) {
      return true;
    }
  }
  return false;
}

void ShowNotice(NSString* message, NSString* detail) {
  NSAlert* alert = [[NSAlert alloc] init];
  alert.alertStyle = NSAlertStyleWarning;
  alert.messageText = message;
  alert.informativeText = detail;
  [alert addButtonWithTitle:@"OK"];
  [alert runModal];
}

// `key` (CFBundleVersion, CFBundleIdentifier) from `bundle`'s Info.plist, or empty when it is missing or not a string.
std::string BundleInfoString(const base::FilePath& bundle, NSString* key) {
  NSDictionary* info =
      [NSDictionary dictionaryWithContentsOfURL:base::apple::FilePathToNSURL(bundle.Append("Contents/Info.plist"))
                                          error:nil];
  NSString* value = base::apple::ObjCCast<NSString>(info[key]);
  return value ? base::SysNSStringToUTF8(value) : std::string();
}

// Copies `bundle` into Applications and returns the new copy, or empty when it could not (and said why).
base::FilePath CopyIntoApplications(const base::FilePath& bundle) {
  NSFileManager* files = NSFileManager.defaultManager;
  const base::FilePath home = base::GetHomeDir();
  const base::FilePath dir =
      MoveDestinationDir([files isWritableFileAtPath:@"/Applications"], home);
  NSError* error = nil;
  if (![files createDirectoryAtURL:base::apple::FilePathToNSURL(dir)
          withIntermediateDirectories:YES
                           attributes:nil
                                error:&error]) {
    LOG(ERROR) << "Move to Applications: cannot create " << dir << ": " << error.localizedDescription.UTF8String;
    ShowNotice(@"Rio could not be moved to Applications.", error.localizedDescription);
    return base::FilePath();
  }
  const base::FilePath target = dir.Append(bundle.BaseName());
  if (base::PathExists(target) && IsRunningFrom(target)) {
    ShowNotice(@"Rio is open from your Applications folder.",
               @"Quit that Rio, then open this one again to move it.");
    return base::FilePath();
  }
  // A same or newer Rio already there (Sparkle updated it) is kept and opened; only this older copy goes. Another
  // app at that path (a dev build's bundle id) is replaced, as before.
  if (base::PathExists(target) &&
      InstalledCopyIsSameOrNewer(BundleInfoString(target, @"CFBundleIdentifier"),
                                 BundleInfoString(target, @"CFBundleVersion"),
                                 BundleInfoString(bundle, @"CFBundleIdentifier"),
                                 BundleInfoString(bundle, @"CFBundleVersion"))) {
    return target;
  }
  std::string reason;
  if (!PlaceBundleCopy(bundle, target, &reason)) {
    LOG(ERROR) << "Move to Applications: " << reason;
    ShowNotice(@"Rio could not be moved to Applications.", base::SysUTF8ToNSString(reason));
    return base::FilePath();
  }
  return target;
}

// Starts a detached shell that waits for this process to end and opens the new copy with this launch's arguments.
// Only when that open succeeds does it eject the disk image or trash the old copy the launch ran from.
bool RelaunchFrom(const base::FilePath& target, const base::FilePath& image_to_eject, const base::FilePath& to_trash) {
  base::CommandLine::StringVector argv = MoveRelaunchArgv(getpid(), target, image_to_eject, to_trash);
  const base::CommandLine::StringVector& own = base::CommandLine::ForCurrentProcess()->argv();
  for (size_t i = 1; i < own.size(); ++i) {
    // LaunchServices' process serial number belongs to this launch only.
    if (!base::StartsWith(own[i], "-psn_")) {
      argv.push_back(own[i]);
    }
  }
  base::LaunchOptions options;
  options.new_process_group = true;
  return base::LaunchProcess(argv, options).IsValid();
}

}  // namespace

void RemoveQuarantine(const base::FilePath& root) {
  removexattr(root.value().c_str(), kQuarantineXattr, XATTR_NOFOLLOW);
  // Symlinks are listed, not followed, so a framework's Versions/Current is cleared once, on the link itself.
  base::FileEnumerator walk(root, /*recursive=*/true,
                            base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES |
                                base::FileEnumerator::SHOW_SYM_LINKS);
  for (base::FilePath path = walk.Next(); !path.empty(); path = walk.Next()) {
    removexattr(path.value().c_str(), kQuarantineXattr, XATTR_NOFOLLOW);
  }
}

bool PlaceBundleCopy(const base::FilePath& bundle, const base::FilePath& target, std::string* error_out) {
  NSFileManager* files = NSFileManager.defaultManager;
  // The copy is made beside the target under a name LaunchServices never treats as an app, and swapped in whole.
  const base::FilePath partial(target.value() + ".moving");
  base::DeletePathRecursively(partial);
  NSError* error = nil;
  if (![files copyItemAtURL:base::apple::FilePathToNSURL(bundle)
                      toURL:base::apple::FilePathToNSURL(partial)
                      error:&error]) {
    base::DeletePathRecursively(partial);
    *error_out = std::string("cannot copy to ") + target.value() + ": " + error.localizedDescription.UTF8String;
    return false;
  }
  // Gatekeeper translocates a quarantined app on every launch unless the user moved it in Finder.
  RemoveQuarantine(partial);
  if (base::PathExists(target) &&
      ![files trashItemAtURL:base::apple::FilePathToNSURL(target) resultingItemURL:nil error:&error]) {
    base::DeletePathRecursively(partial);
    *error_out = std::string("cannot replace ") + target.value() + ": " + error.localizedDescription.UTF8String;
    return false;
  }
  if (![files moveItemAtURL:base::apple::FilePathToNSURL(partial)
                      toURL:base::apple::FilePathToNSURL(target)
                      error:&error]) {
    base::DeletePathRecursively(partial);
    *error_out = std::string("cannot rename into ") + target.value() + ": " + error.localizedDescription.UTF8String;
    return false;
  }
  return true;
}

base::CommandLine::StringVector MoveRelaunchArgv(base::ProcessId pid,
                                                 const base::FilePath& target,
                                                 const base::FilePath& image_to_eject,
                                                 const base::FilePath& to_trash) {
  return {"/bin/sh", "-c",
          "pid=$1; app=$2; image=$3; old=$4; shift 4; "
          "while /bin/kill -0 \"$pid\" 2>/dev/null; do /bin/sleep 0.1; done; "
          "/usr/bin/open -n -a \"$app\" --args \"$@\" || exit 1; "
          "if [ -n \"$image\" ]; then /bin/sleep 1; /usr/bin/hdiutil detach -quiet \"$image\"; fi; "
          "if [ -n \"$old\" ]; then /usr/bin/osascript -l JavaScript -e "
          "'function run(argv) { ObjC.import(\"Foundation\"); "
          "$.NSFileManager.defaultManager.trashItemAtURLResultingItemURLError($.NSURL.fileURLWithPath(argv[0]), "
          "null, null); }' \"$old\" >/dev/null; fi",
          "sh", base::NumberToString(pid), target.value(), image_to_eject.value(), to_trash.value()};
}

void MaybeOfferMoveToApplications(PrefService* local_state) {
  const base::CommandLine& command_line = *base::CommandLine::ForCurrentProcess();
  const bool test_type = command_line.HasSwitch(kTestTypeSwitch);
  const bool no_first_run = command_line.HasSwitch(kNoFirstRunSwitch);
  const bool headless = command_line.HasSwitch(kHeadlessSwitch);
  if (!local_state) {
    g_last_decision = CluMoveOfferDecision::kNotChecked;
    return;
  }
  // The switches and the pref are known without touching the disk; the location is read only when they allow it.
  const bool declined = local_state->GetBoolean(kCluMoveToApplicationsDeclinedPref);
  CluMoveOfferDecision decision =
      DecideMoveOffer(no_first_run, test_type, headless, declined, CluAppLocation::kElsewhere);
  if (decision != CluMoveOfferDecision::kOffer) {
    g_last_decision = decision;
    return;
  }

  const base::FilePath bundle = ResolveAppPath(base::apple::OuterBundlePath());
  const base::FilePath home = ResolveAppPath(base::GetHomeDir());
  CluAppLocation location = ClassifyAppLocation(bundle, home, IsOnDiskImage(bundle));
  // A translocated copy is judged, ejected or trashed by where it came from.
  base::FilePath origin = bundle;
  if (location == CluAppLocation::kTranslocated) {
    const base::FilePath original = TranslocationOriginal(bundle);
    if (!original.empty()) {
      origin = ResolveAppPath(original);
      location = ClassifyAppLocation(origin, home, IsOnDiskImage(origin));
    }
  }
  decision = DecideMoveOffer(no_first_run, test_type, headless, declined, location);
  g_last_decision = decision;
  if (decision != CluMoveOfferDecision::kOffer) {
    return;
  }

  [NSApp activateIgnoringOtherApps:YES];
  NSAlert* alert = [[NSAlert alloc] init];
  alert.messageText = @"Move Rio to your Applications folder?";
  alert.informativeText = @"Rio works best from your Applications folder, where it can keep itself up to date.";
  [alert addButtonWithTitle:@"Move to Applications"];
  [alert addButtonWithTitle:@"Not Now"];
  if ([alert runModal] != NSAlertFirstButtonReturn) {
    local_state->SetBoolean(kCluMoveToApplicationsDeclinedPref, true);
    local_state->CommitPendingWrite();
    return;
  }

  const base::FilePath target = CopyIntoApplications(bundle);
  if (target.empty()) {
    return;
  }
  const bool from_image = location == CluAppLocation::kDiskImage;
  // ~/Downloads or anywhere else: the old copy goes to the Trash once the new one has opened.
  const base::FilePath to_trash = !from_image && origin != target ? origin : base::FilePath();
  if (!RelaunchFrom(target, from_image ? MountPointOf(origin) : base::FilePath(), to_trash)) {
    LOG(ERROR) << "Move to Applications: cannot start " << target;
    return;
  }
  // Nothing has a profile or a window yet; the shell above starts the new copy once this process is gone.
  base::Process::TerminateCurrentProcessImmediately(0);
}

CluMoveOfferDecision LastMoveOfferDecisionForTesting() {
  return g_last_decision;
}

}  // namespace clu
