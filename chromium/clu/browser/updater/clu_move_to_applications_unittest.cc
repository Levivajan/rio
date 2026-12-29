// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_move_to_applications.h"

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "clu/browser/spaces/clu_spaces_prefs.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {

namespace {

constexpr char kId[] = "org.example.rio";

base::FilePath Home() {
  return base::FilePath("/Users/tester");
}

CluAppLocation Classify(const char* bundle, bool on_disk_image = false) {
  return ClassifyAppLocation(base::FilePath(bundle), Home(), on_disk_image);
}

}  // namespace

TEST(CluMoveToApplicationsTest, ApplicationsFoldersNeverAsk) {
  EXPECT_EQ(Classify("/Applications/Rio.app"), CluAppLocation::kApplications);
  EXPECT_EQ(Classify("/Applications/Browsers/Rio.app"), CluAppLocation::kApplications);
  // An app in ~/Applications counts too.
  EXPECT_EQ(Classify("/Users/tester/Applications/Rio.app"), CluAppLocation::kApplications);
  EXPECT_EQ(DecideMoveOffer(false, false, false, false, CluAppLocation::kApplications),
            CluMoveOfferDecision::kInApplications);
  // Look-alike folders are not Applications.
  EXPECT_EQ(Classify("/Applications Old/Rio.app"), CluAppLocation::kElsewhere);
  EXPECT_EQ(Classify("/Users/other/Applications/Rio.app"), CluAppLocation::kElsewhere);
  EXPECT_EQ(Classify("/Users/tester/ApplicationsBackup/Rio.app"), CluAppLocation::kElsewhere);
}

TEST(CluMoveToApplicationsTest, DiskImageTranslocatedAndDownloadsAsk) {
  EXPECT_EQ(Classify("/Volumes/Rio/Rio.app", /*on_disk_image=*/true), CluAppLocation::kDiskImage);
  // An external drive is not a disk image: the old copy goes to the Trash rather than being ejected.
  EXPECT_EQ(Classify("/Volumes/Backup/Rio.app"), CluAppLocation::kElsewhere);
  EXPECT_EQ(Classify("/private/var/folders/xy/abc/T/AppTranslocation/0F3A-11/d/Rio.app"),
            CluAppLocation::kTranslocated);
  // Translocation wins even when its nullfs mount reports a disk image.
  EXPECT_EQ(Classify("/private/var/folders/xy/abc/T/AppTranslocation/0F3A-11/d/Rio.app", true),
            CluAppLocation::kTranslocated);
  EXPECT_EQ(Classify("/Users/tester/Downloads/Rio.app"), CluAppLocation::kElsewhere);
  for (CluAppLocation location :
       {CluAppLocation::kDiskImage, CluAppLocation::kTranslocated, CluAppLocation::kElsewhere}) {
    EXPECT_EQ(DecideMoveOffer(false, false, false, false, location), CluMoveOfferDecision::kOffer);
  }
}

TEST(CluMoveToApplicationsTest, SwitchesAndNotNowSkipTheOffer) {
  EXPECT_EQ(DecideMoveOffer(true, false, false, false, CluAppLocation::kDiskImage), CluMoveOfferDecision::kNoFirstRun);
  EXPECT_EQ(DecideMoveOffer(true, true, false, false, CluAppLocation::kDiskImage), CluMoveOfferDecision::kTestBinary);
  EXPECT_EQ(DecideMoveOffer(false, false, true, false, CluAppLocation::kElsewhere), CluMoveOfferDecision::kHeadless);
  EXPECT_EQ(DecideMoveOffer(false, false, false, true, CluAppLocation::kElsewhere),
            CluMoveOfferDecision::kDeclinedBefore);
}

TEST(CluMoveToApplicationsTest, DestinationIsSystemApplicationsWhenWritable) {
  EXPECT_EQ(MoveDestinationDir(true, Home()), base::FilePath("/Applications"));
  EXPECT_EQ(MoveDestinationDir(false, Home()), base::FilePath("/Users/tester/Applications"));
}

// Move never replaces a same or newer Rio in Applications with an older copy; junk versions
// fall back to replacing, as before.
TEST(CluMoveToApplicationsTest, SameOrNewerInstalledCopyIsKept) {
  EXPECT_TRUE(InstalledCopyIsSameOrNewer(kId, "8127.18.1437", kId, "8127.18.1409"));
  EXPECT_TRUE(InstalledCopyIsSameOrNewer(kId, "8127.18.1437", kId, "8127.18.1437"));
  EXPECT_TRUE(InstalledCopyIsSameOrNewer(kId, "8128.1.1", kId, "8127.18.1437"));
  EXPECT_FALSE(InstalledCopyIsSameOrNewer(kId, "8127.18.1409", kId, "8127.18.1437"));
  EXPECT_FALSE(InstalledCopyIsSameOrNewer(kId, "", kId, "8127.18.1437"));
  EXPECT_FALSE(InstalledCopyIsSameOrNewer(kId, "8127.18.1437", kId, ""));
  EXPECT_FALSE(InstalledCopyIsSameOrNewer(kId, "not a version", kId, "8127.18.1409"));
  // A newer bundle at Applications/Rio.app that is another app (a dev build's
  // bundle id) is replaced, never opened in place of this Rio; so is one with no identifier.
  EXPECT_FALSE(InstalledCopyIsSameOrNewer("org.example.rio.test", "8127.18.1450", kId, "8127.18.1437"));
  EXPECT_FALSE(InstalledCopyIsSameOrNewer("", "8127.18.1450", kId, "8127.18.1437"));
  EXPECT_FALSE(InstalledCopyIsSameOrNewer("", "8127.18.1450", "", "8127.18.1437"));
}

// A Rio reached through a symlink is judged by where it really is.
TEST(CluMoveToApplicationsTest, SymlinkedPathIsResolved) {
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  ASSERT_TRUE(base::CreateDirectory(temp.GetPath().Append("home").Append("Applications").Append("Rio.app")));
  const base::FilePath real_home = ResolveAppPath(temp.GetPath().Append("home"));
  const base::FilePath link = temp.GetPath().Append("Apps");
  ASSERT_TRUE(base::CreateSymbolicLink(real_home.Append("Applications"), link));
  const base::FilePath resolved = ResolveAppPath(link.Append("Rio.app"));
  EXPECT_EQ(resolved, real_home.Append("Applications").Append("Rio.app"));
  EXPECT_EQ(ClassifyAppLocation(resolved, real_home, false), CluAppLocation::kApplications);
  // Unresolved, the link path is not under ~/Applications.
  EXPECT_EQ(ClassifyAppLocation(link.Append("Rio.app"), real_home, false), CluAppLocation::kElsewhere);
  // A path that does not exist stays as given.
  EXPECT_EQ(ResolveAppPath(temp.GetPath().Append("gone/Rio.app")), temp.GetPath().Append("gone/Rio.app"));
}

TEST(CluMoveToApplicationsTest, NotNowPrefDefaultsOffAndSkipsTheOfferOnceSet) {
  TestingPrefServiceSimple local_state;
  RegisterCluLocalStatePrefs(local_state.registry());
  EXPECT_FALSE(local_state.GetBoolean(kCluMoveToApplicationsDeclinedPref));
  // No local state: nothing is asked.
  MaybeOfferMoveToApplications(nullptr);
  EXPECT_EQ(LastMoveOfferDecisionForTesting(), CluMoveOfferDecision::kNotChecked);
  // With Not Now saved the hook decides before reading the location, so no alert can show here. A test binary
  // that carries --test-type (Chromium's unit_tests) stops one rule earlier.
  local_state.SetBoolean(kCluMoveToApplicationsDeclinedPref, true);
  MaybeOfferMoveToApplications(&local_state);
  EXPECT_EQ(LastMoveOfferDecisionForTesting(),
            base::CommandLine::ForCurrentProcess()->HasSwitch("test-type") ? CluMoveOfferDecision::kTestBinary
            : base::CommandLine::ForCurrentProcess()->HasSwitch("no-first-run")
                ? CluMoveOfferDecision::kNoFirstRun
                : CluMoveOfferDecision::kDeclinedBefore);
}

}  // namespace clu
