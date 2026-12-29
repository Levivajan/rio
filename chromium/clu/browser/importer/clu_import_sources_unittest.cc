// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_import_sources.h"

#include <set>
#include <string>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/time/time.h"
#include "clu/browser/importer/clu_import_detect.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

class CluImportSourcesTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(home_.CreateUniqueTempDir()); }

  base::FilePath Data(const char* key) { return ImportSourceDir(home_.GetPath(), *FindImportSource(key)); }
  void Write(const base::FilePath& file, const std::string& text, int days_ago = 0) {
    ASSERT_TRUE(base::CreateDirectory(file.DirName()));
    ASSERT_TRUE(base::WriteFile(file, text));
    const base::Time at = base::Time::Now() - base::Days(days_ago);
    ASSERT_TRUE(base::TouchFile(file, at, at));
  }

  base::ScopedTempDir home_;
};

TEST_F(CluImportSourcesTest, EverySourceHasItsOwnKeyAndFolder) {
  std::set<std::string> keys;
  std::set<std::string> folders;
  for (const ImportSource& s : ImportSources()) {
    EXPECT_TRUE(keys.insert(s.key).second) << s.key;
    EXPECT_TRUE(folders.insert(s.folder).second) << s.folder;
    EXPECT_EQ(s.engine == ImportEngine::kFirefox, s.keychain_service == nullptr) << s.key;
    EXPECT_EQ(FindImportSource(s.key), &s);
  }
  EXPECT_FALSE(FindImportSource("chrome"));
  EXPECT_FALSE(FindImportSource(""));
}

TEST_F(CluImportSourcesTest, NothingInstalledFindsNothing) {
  EXPECT_TRUE(DetectImportSources(home_.GetPath()).empty());
  EXPECT_TRUE(DetectImportSources(base::FilePath()).empty());
  // A data folder with no profile in it.
  ASSERT_TRUE(base::CreateDirectory(Data("brave")));
  EXPECT_TRUE(DetectImportSources(home_.GetPath()).empty());
}

TEST_F(CluImportSourcesTest, SaysWhichFoldersAreThere) {
  EXPECT_TRUE(ImportSourcesSeen(home_.GetPath()).empty());
  EXPECT_TRUE(ImportSourcesSeen(base::FilePath()).empty());
  ASSERT_TRUE(base::CreateDirectory(Data("firefox")));
  ASSERT_TRUE(base::CreateDirectory(Data("brave")));
  EXPECT_EQ(ImportSourcesSeen(home_.GetPath()), (std::vector<std::string>{"brave", "firefox"}));
}

TEST_F(CluImportSourcesTest, ListsProfilesTheLastUsedBrowserFirst) {
  const base::FilePath edge = Data("edge");
  Write(edge.Append("Local State"), R"({"profile":{"info_cache":{"Default":{"name":"Work"}}}})", 30);
  Write(edge.Append("Default/Bookmarks"), "{}", 30);
  Write(edge.Append("Default/History"), "x", 30);
  Write(Data("brave").Append("Default/History"), "x", 1);
  Write(Data("firefox").Append("profiles.ini"), "[Profile0]\nName=Main\nIsRelative=1\nPath=Profiles/x.main\n", 60);
  Write(Data("firefox").Append("Profiles/x.main/places.sqlite"), "x", 60);

  const std::vector<ImportSourceDetection> found = DetectImportSources(home_.GetPath());
  ASSERT_EQ(found.size(), 3u);
  EXPECT_EQ(found[0].key, "brave");
  EXPECT_EQ(found[1].key, "edge");
  EXPECT_EQ(found[1].profiles,
            (std::vector<ImportSourceProfile>{
                {.dir = "Default", .name = "Work", .has_bookmarks = true, .has_history = true, .has_passwords = true}}));
  EXPECT_EQ(found[2].key, "firefox");
  EXPECT_EQ(found[2].profiles[0].dir, "x.main");
  EXPECT_FALSE(found[2].profiles[0].has_passwords);
  EXPECT_FALSE(found[2].profiles[0].has_spaces);
}

TEST_F(CluImportSourcesTest, SaysWhichProfilesHavePasswordsAndSpaces) {
  Write(Data("firefox").Append("profiles.ini"), "[Profile0]\nName=Main\nIsRelative=1\nPath=Profiles/x.main\n");
  Write(Data("firefox").Append("Profiles/x.main/places.sqlite"), "x");
  Write(Data("firefox").Append("Profiles/x.main/logins.json"), "{}");
  Write(Data("firefox").Append("Profiles/x.main/key4.db"), "x");
  Write(Data("yab").Append("Default/History"), "x", 30);
  Write(Data("yab").DirName().Append("spaces.json"), "[]");
  const std::vector<ImportSourceDetection> found = DetectImportSources(home_.GetPath());
  ASSERT_EQ(found.size(), 2u);
  for (const ImportSourceDetection& source : found) {
    ASSERT_EQ(source.profiles.size(), 1u);
    EXPECT_TRUE(source.profiles[0].has_passwords);
    EXPECT_EQ(source.profiles[0].has_spaces, source.key == "yab");
  }
}

TEST_F(CluImportSourcesTest, ResolvesOnlyProfilesTheSourceHas) {
  Write(Data("brave").Append("Profile 1/History"), "x");
  Write(Data("opera").Append("History"), "x");
  Write(Data("firefox").Append("profiles.ini"), "[Profile0]\nName=Main\nIsRelative=1\nPath=Profiles/x.main\n");
  Write(Data("firefox").Append("Profiles/x.main/places.sqlite"), "x");
  const base::FilePath home = home_.GetPath();
  EXPECT_EQ(ImportSourceProfilePath(home, *FindImportSource("brave"), "Profile 1"), Data("brave").Append("Profile 1"));
  EXPECT_FALSE(ImportSourceProfilePath(home, *FindImportSource("brave"), "Profile 2"));
  EXPECT_FALSE(ImportSourceProfilePath(home, *FindImportSource("brave"), "../brave"));
  // An older one keeps its profile right in the data folder.
  EXPECT_EQ(ImportSourceProfilePath(home, *FindImportSource("opera"), "Default"), Data("opera"));
  EXPECT_EQ(ImportSourceProfilePath(home, *FindImportSource("firefox"), "x.main"),
            Data("firefox").Append("Profiles/x.main"));
  EXPECT_FALSE(ImportSourceProfilePath(home, *FindImportSource("firefox"), "Profiles"));
}

TEST_F(CluImportSourcesTest, KeysNeverMeetAcrossBrowsers) {
  std::set<std::string> keys = {ChromeImportKeyProfile(ChromeChannel::kStable, "Default"),
                                ChromeImportKeyProfile(ChromeChannel::kBeta, "Default")};
  for (const ImportSource& s : ImportSources()) {
    EXPECT_TRUE(keys.insert(ImportSourceKeyProfile(s, "Default")).second) << s.key;
  }
}

}  // namespace
}  // namespace clu
