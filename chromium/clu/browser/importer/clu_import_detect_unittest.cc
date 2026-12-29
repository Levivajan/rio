// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_detect.h"

#include <string>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "clu/browser/importer/clu_import_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"

// Import detection on the fixture home directory. The import root rule itself (none under --test-type unless a test
// sets one) lives in CluImportService and is covered by the browser tests.
namespace clu {
namespace {

class CluImportDetectTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(home_.CreateUniqueTempDir());
    ASSERT_TRUE(CopyImportFixture(home_.GetPath(), 1'794'052'800'123));
  }
  base::ScopedTempDir home_;
};

TEST_F(CluImportDetectTest, ListsDefaultAndNumberedProfilesWithNamesAndFiles) {
  const ChromeDetection found = DetectChrome(home_.GetPath());
  EXPECT_EQ(found.profiles,
            (std::vector<ChromeProfileInfo>{{ChromeChannel::kStable, "Default", "Personal", true, false},
                                            {ChromeChannel::kStable, "Profile 1", "Work", true, true}}));
  EXPECT_EQ(found.installed, std::vector<ChromeChannel>{ChromeChannel::kStable});
  EXPECT_TRUE(HasSidebarFile(home_.GetPath()));
}

TEST_F(CluImportDetectTest, ReportsNothingWithoutARootOrAChromeFolder) {
  EXPECT_EQ(DetectChrome(base::FilePath()), ChromeDetection());
  base::ScopedTempDir empty;
  ASSERT_TRUE(empty.CreateUniqueTempDir());
  EXPECT_EQ(DetectChrome(empty.GetPath()), ChromeDetection());
  EXPECT_FALSE(HasSidebarFile(empty.GetPath()));
  EXPECT_FALSE(HasSidebarFile(base::FilePath()));
}

TEST_F(CluImportDetectTest, FallsBackToDirNamesAndSkipsProfilesWithoutFiles) {
  base::ScopedTempDir root;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  const base::FilePath dir = ChromeDataDir(root.GetPath());
  for (const char* p : {"Profile 3", "Profile 12", "Profile 4"}) {
    ASSERT_TRUE(base::CreateDirectory(dir.Append(p)));
  }
  ASSERT_TRUE(base::WriteFile(dir.Append("Profile 3").Append("History"), ""));
  ASSERT_TRUE(base::WriteFile(dir.Append("Profile 12").Append("Bookmarks"), "{}"));
  ASSERT_TRUE(base::WriteFile(dir.Append("Local State"),
                              R"({"profile": {"info_cache": {"Profile 3": {"name": 5})"));
  std::vector<std::pair<std::string, std::string>> got;
  for (const ChromeProfileInfo& p : DetectChrome(root.GetPath()).profiles) {
    got.emplace_back(p.dir, p.name);
  }
  EXPECT_EQ(got, (std::vector<std::pair<std::string, std::string>>{
                     {"Profile 3", "Profile 3"}, {"Profile 12", "Profile 12"}}));
  ASSERT_TRUE(base::DeleteFile(dir.Append("Local State")));
  EXPECT_EQ(DetectChrome(root.GetPath()).profiles.size(), 2u);
}

TEST_F(CluImportDetectTest, ResolvesOnlyValidProfileDirsThatExist) {
  EXPECT_EQ(ChromeProfilePath(home_.GetPath(), "Profile 1"),
            ChromeDataDir(home_.GetPath()).Append("Profile 1"));
  for (const char* bad : {"../Chrome", "Profile 1/../..", "System Profile", "Profile 9", "",
                          "Profile 1234", "Profile -1", "default"}) {
    EXPECT_EQ(ChromeProfilePath(home_.GetPath(), bad), std::nullopt) << bad;
  }
  EXPECT_EQ(ChromeProfilePath(base::FilePath(), "Default"), std::nullopt);
  // The fixture's Profile 1 is a stable profile; Beta has no such folder.
  EXPECT_EQ(ChromeProfilePath(home_.GetPath(), "Profile 1", ChromeChannel::kBeta), std::nullopt);
}

// Every folder name Chrome itself can make (Default, Profile N with any N, a --profile-directory name).
TEST_F(CluImportDetectTest, ScopesImportKeysByChannelAndKeepsStableKeys) {
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kStable, "Default"), "Default");
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kStable, "Profile 1000"), "Profile 1000");
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kBeta, "Default"), "beta:Default");
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kDev, "Default"), "dev:Default");
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kCanary, "Profile 2"), "canary:Profile 2");
  // A stable folder named like a channel's key never shares its keys; '%' is escaped too, so no two folders do.
  ASSERT_TRUE(IsChromeProfileDir("beta:Default"));
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kStable, "beta:Default"), "beta%3ADefault");
  EXPECT_NE(ChromeImportKeyProfile(ChromeChannel::kStable, "beta:Default"),
            ChromeImportKeyProfile(ChromeChannel::kBeta, "Default"));
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kStable, "beta%3ADefault"), "beta%253ADefault");
  EXPECT_EQ(ChromeImportKeyProfile(ChromeChannel::kBeta, "a:b%c"), "beta:a%3Ab%25c");
}

TEST_F(CluImportDetectTest, AcceptsEveryProfileFolderChromeCanMake) {
  for (const std::string& ok : std::vector<std::string>{"Default", "Profile 1", "Profile 999", "Profile 1234", "Profile 100000", "Work",
                               "Profile ", "Caf\xc3\xa9", "a b", std::string(255, 'p')}) {
    EXPECT_TRUE(IsChromeProfileDir(ok)) << ok;
  }
  for (const std::string& bad : std::vector<std::string>{"", ".", "..", ".hidden", "a/b", "../Default", "System Profile", "Guest Profile",
                                "a\x01b", "a\x7f", "\xC3", std::string(256, 'p'), std::string("a\0b", 3)}) {
    EXPECT_FALSE(IsChromeProfileDir(bad)) << bad;
  }
}

// Beta, Dev and Canary keep their own folders (CrProductDirName); each is found and named by channel.
TEST_F(CluImportDetectTest, FindsEveryChannelsFolder) {
  base::ScopedTempDir root;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  const base::FilePath google =
      root.GetPath().Append("Library").Append("Application Support").Append("Google");
  for (const char* channel : {"Chrome Beta", "Chrome Dev", "Chrome Canary"}) {
    ASSERT_TRUE(base::CreateDirectory(google.Append(channel).Append("Default")));
    ASSERT_TRUE(base::WriteFile(google.Append(channel).Append("Default").Append("History"), ""));
  }
  EXPECT_EQ(ChromeDataDir(root.GetPath(), ChromeChannel::kCanary), google.Append("Chrome Canary"));
  const ChromeDetection found = DetectChrome(root.GetPath());
  std::vector<std::pair<ChromeChannel, std::string>> got;
  for (const ChromeProfileInfo& p : found.profiles) {
    got.emplace_back(p.channel, p.dir);
  }
  EXPECT_EQ(got, (std::vector<std::pair<ChromeChannel, std::string>>{{ChromeChannel::kBeta, "Default"},
                                                                     {ChromeChannel::kDev, "Default"},
                                                                     {ChromeChannel::kCanary, "Default"}}));
  EXPECT_EQ(found.installed,
            (std::vector<ChromeChannel>{ChromeChannel::kBeta, ChromeChannel::kDev, ChromeChannel::kCanary}));
  EXPECT_EQ(ChromeProfilePath(root.GetPath(), "Default", ChromeChannel::kDev),
            google.Append("Chrome Dev").Append("Default"));
  EXPECT_EQ(ChromeProfilePath(root.GetPath(), "Default"), std::nullopt);
  EXPECT_STREQ(ChromeChannelOf(ChromeChannel::kBeta).name, "Google Chrome Beta");
  EXPECT_STREQ(ChromeChannelOf(ChromeChannel::kCanary).bundle_id, "com.google.Chrome.canary");
  EXPECT_STREQ(ChromeChannelOf(ChromeChannel::kStable).key, "stable");
}

// Local State's profile.info_cache is the list, under any folder name; the folder scan is the fallback.
TEST_F(CluImportDetectTest, ListsInfoCacheProfilesUnderAnyFolderName) {
  base::ScopedTempDir root;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  const base::FilePath dir = ChromeDataDir(root.GetPath());
  for (const char* p : {"Default", "Profile 1234", "Work Stuff", "Gone"}) {
    ASSERT_TRUE(base::CreateDirectory(dir.Append(p)));
    ASSERT_TRUE(base::WriteFile(dir.Append(p).Append("History"), ""));
  }
  ASSERT_TRUE(base::WriteFile(
      dir.Append("Local State"),
      R"({"profile": {"info_cache": {"Work Stuff": {"name": "Work"}, "Profile 1234": {"name": "Side"},
          "Default": {}, "Missing": {"name": "Not on disk"}, "../Default": {"name": "Junk"},
          "System Profile": {"name": "System"}}}})"));
  std::vector<std::pair<std::string, std::string>> got;
  for (const ChromeProfileInfo& p : DetectChrome(root.GetPath()).profiles) {
    got.emplace_back(p.dir, p.name);
  }
  // "Gone" is on disk but not in the list (a deleted profile Chrome has not removed yet).
  EXPECT_EQ(got, (std::vector<std::pair<std::string, std::string>>{
                     {"Default", "Default"}, {"Profile 1234", "Side"}, {"Work Stuff", "Work"}}));

  // A Local State whose profiles have no folder (stale or copied) falls back to the folders on disk.
  ASSERT_TRUE(base::WriteFile(dir.Append("Local State"),
                              R"({"profile": {"info_cache": {"Profile 7": {"name": "Old"}}}})"));
  EXPECT_EQ(DetectChrome(root.GetPath()).profiles.size(), 4u);
}

// APFS ignores case, so a Local State key spelled unlike its folder ("profile 1" for "Profile 1", left
// by --profile-directory="profile 1") must not be offered, since import.run (ChromeProfilePath) would refuse it.
TEST_F(CluImportDetectTest, ListsOnlyKeysSpelledLikeTheirFolder) {
  base::ScopedTempDir root;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  const base::FilePath dir = ChromeDataDir(root.GetPath());
  ASSERT_TRUE(base::CreateDirectory(dir.Append("Profile 1")));
  ASSERT_TRUE(base::WriteFile(dir.Append("Profile 1").Append("History"), ""));
  ASSERT_TRUE(base::WriteFile(
      dir.Append("Local State"),
      R"({"profile": {"info_cache": {"Profile 1": {"name": "Work"}, "profile 1": {"name": "Work again"}}}})"));
  const std::vector<ChromeProfileInfo> found = DetectChrome(root.GetPath()).profiles;
  ASSERT_EQ(found.size(), 1u);
  EXPECT_EQ(found[0].dir, "Profile 1");
  EXPECT_EQ(found[0].name, "Work");
  for (const ChromeProfileInfo& p : found) {
    EXPECT_TRUE(ChromeProfilePath(root.GetPath(), p.dir, p.channel)) << p.dir;
  }
  EXPECT_EQ(ChromeProfilePath(root.GetPath(), "profile 1"), std::nullopt);
}

// A profile counts with any of History, Bookmarks, Login Data, Cookies (either place) or Web Data.
TEST_F(CluImportDetectTest, CountsAProfileWithAnyDataFile) {
  base::ScopedTempDir root;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  const base::FilePath dir = ChromeDataDir(root.GetPath());
  const std::vector<std::pair<std::string, base::FilePath::StringType>> files = {
      {"Profile 1", "Login Data"}, {"Profile 2", "Cookies"}, {"Profile 3", "Network/Cookies"},
      {"Profile 4", "Web Data"},   {"Profile 5", "Preferences"}};
  for (const auto& [profile, file] : files) {
    const base::FilePath path = dir.Append(profile).Append(file);
    ASSERT_TRUE(base::CreateDirectory(path.DirName()));
    ASSERT_TRUE(base::WriteFile(path, ""));
  }
  // A directory where a data file should be is no data.
  ASSERT_TRUE(base::CreateDirectory(dir.Append("Profile 6").Append("History")));
  std::vector<std::string> got;
  for (const ChromeProfileInfo& p : DetectChrome(root.GetPath()).profiles) {
    EXPECT_FALSE(p.has_bookmarks || p.has_history) << p.dir;
    got.push_back(p.dir);
  }
  EXPECT_EQ(got, (std::vector<std::string>{"Profile 1", "Profile 2", "Profile 3", "Profile 4"}));
}

// Chrome installed with no profile that has data says installed; LaunchServices alone counts too.
TEST_F(CluImportDetectTest, ReportsChromeInstalledWithNoProfileData) {
  base::ScopedTempDir root;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  EXPECT_EQ(DetectChrome(root.GetPath(), {ChromeChannel::kBeta}).installed,
            std::vector<ChromeChannel>{ChromeChannel::kBeta});
  ASSERT_TRUE(base::CreateDirectory(ChromeDataDir(root.GetPath()).Append("Default")));
  const ChromeDetection found = DetectChrome(root.GetPath());
  EXPECT_TRUE(found.profiles.empty());
  EXPECT_EQ(found.installed, std::vector<ChromeChannel>{ChromeChannel::kStable});
  EXPECT_EQ(DetectChrome(base::FilePath(), {ChromeChannel::kStable}), ChromeDetection());
}

// A symlinked Chrome folder or profile folder (data moved to another disk) is followed.
TEST_F(CluImportDetectTest, FollowsSymlinkedFolders) {
  base::ScopedTempDir root;
  base::ScopedTempDir elsewhere;
  ASSERT_TRUE(root.CreateUniqueTempDir());
  ASSERT_TRUE(elsewhere.CreateUniqueTempDir());
  const base::FilePath real = elsewhere.GetPath().Append("Chrome");
  ASSERT_TRUE(base::CreateDirectory(real.Append("Default")));
  ASSERT_TRUE(base::WriteFile(real.Append("Default").Append("History"), ""));
  const base::FilePath work = elsewhere.GetPath().Append("Work");
  ASSERT_TRUE(base::CreateDirectory(work));
  ASSERT_TRUE(base::WriteFile(work.Append("Bookmarks"), "{}"));
  ASSERT_TRUE(base::CreateSymbolicLink(work, real.Append("Profile 2")));
  ASSERT_TRUE(base::CreateDirectory(ChromeDataDir(root.GetPath()).DirName()));
  ASSERT_TRUE(base::CreateSymbolicLink(real, ChromeDataDir(root.GetPath())));
  std::vector<std::string> got;
  for (const ChromeProfileInfo& p : DetectChrome(root.GetPath()).profiles) {
    got.push_back(p.dir);
  }
  EXPECT_EQ(got, (std::vector<std::string>{"Default", "Profile 2"}));
}

TEST_F(CluImportDetectTest, FindsTheSidebarProfilesHistoryOnlyForValidProfileKeys) {
  const base::FilePath arc = SidebarUserDataDir(home_.GetPath());
  EXPECT_EQ(SidebarHistoryPath(home_.GetPath(), "default"),
            arc.Append("Default").Append("History"));
  EXPECT_EQ(SidebarHistoryPath(home_.GetPath(), "custom:Profile 1"),
            arc.Append("Profile 1").Append("History"));
  // A directory name that is no Chromium profile directory never becomes a path, nor does a profile with no file.
  for (const char* bad :
       {"custom:../..", "custom:Profile 1/../Default", "custom:", "custom:System Profile", "Default",
        "custom:Profile 2", "custom:default", "junk", ""}) {
    EXPECT_EQ(SidebarHistoryPath(home_.GetPath(), bad), std::nullopt) << bad;
  }
  EXPECT_EQ(SidebarHistoryPath(base::FilePath(), "default"), std::nullopt);
  // A directory where the file should be is not a History file.
  ASSERT_TRUE(base::DeleteFile(arc.Append("Default").Append("History")));
  ASSERT_TRUE(base::CreateDirectory(arc.Append("Default").Append("History")));
  EXPECT_EQ(SidebarHistoryPath(home_.GetPath(), "default"), std::nullopt);
}

}  // namespace
}  // namespace clu
