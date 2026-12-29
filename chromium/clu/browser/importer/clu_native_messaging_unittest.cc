// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_native_messaging.h"

#include <string>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr char kBitwarden[] =
    R"({"name":"com.8bit.bitwarden","path":"/x","type":"stdio",)"
    R"("allowed_origins":["chrome-extension://nngceckbapebfimnlniiiahkandclblb/"]})";
constexpr char kOther[] =
    R"({"name":"com.example.agent","allowed_origins":["chrome-extension://abcdefghijklmnopabcdefghijklmnop/"]})";

class CluNativeMessagingTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(dir_.CreateUniqueTempDir());
    dest_ = dir_.GetPath().Append("Rio").Append("NativeMessagingHosts");
    first_ = Folder("First");
    second_ = Folder("Second");
  }
  base::FilePath Folder(const char* name) {
    const base::FilePath folder = dir_.GetPath().Append(name).Append("NativeMessagingHosts");
    EXPECT_TRUE(base::CreateDirectory(folder));
    return folder;
  }
  base::FilePath TargetOf(const char* name) {
    base::FilePath target;
    base::ReadSymbolicLink(dest_.Append(name), &target);
    return target;
  }

  base::ScopedTempDir dir_;
  base::FilePath dest_;
  base::FilePath first_;
  base::FilePath second_;
};

TEST_F(CluNativeMessagingTest, KnowsAPasswordManagersManifest) {
  EXPECT_TRUE(IsPasswordManagerManifest(kBitwarden));
  EXPECT_FALSE(IsPasswordManagerManifest(kOther));
  EXPECT_FALSE(IsPasswordManagerManifest("[]"));
  EXPECT_FALSE(IsPasswordManagerManifest("junk"));
  EXPECT_FALSE(IsPasswordManagerManifest(R"({"allowed_origins":[7,"chrome-extension://"]})"));
}

TEST_F(CluNativeMessagingTest, LinksOnlyPasswordManagersTheFirstFolderFirst) {
  ASSERT_TRUE(base::WriteFile(first_.Append("a.json"), kBitwarden));
  ASSERT_TRUE(base::WriteFile(first_.Append("agent.json"), kOther));
  ASSERT_TRUE(base::WriteFile(second_.Append("a.json"), kBitwarden));
  ASSERT_TRUE(base::WriteFile(second_.Append("b.json"), kBitwarden));
  for (int run = 0; run < 2; ++run) {
    EXPECT_EQ(LinkNativeMessagingHosts(dest_, {first_, second_, dir_.GetPath().Append("none")}), 2);
    EXPECT_EQ(TargetOf("a.json"), first_.Append("a.json"));
    EXPECT_EQ(TargetOf("b.json"), second_.Append("b.json"));
    EXPECT_FALSE(base::PathExists(dest_.Append("agent.json")));
  }
}

TEST_F(CluNativeMessagingTest, DropsItsOldLinksAndKeepsTheUsersFiles) {
  ASSERT_TRUE(base::WriteFile(first_.Append("a.json"), kBitwarden));
  ASSERT_TRUE(base::WriteFile(first_.Append("own.json"), kBitwarden));
  ASSERT_TRUE(base::CreateDirectory(dest_));
  ASSERT_TRUE(base::WriteFile(dest_.Append("own.json"), "mine"));
  const base::FilePath elsewhere = dir_.GetPath().Append("elsewhere.json");
  ASSERT_TRUE(base::WriteFile(elsewhere, "{}"));
  ASSERT_TRUE(base::CreateSymbolicLink(elsewhere, dest_.Append("linked.json")));
  EXPECT_EQ(LinkNativeMessagingHosts(dest_, {first_}), 1);
  // The app was removed.
  ASSERT_TRUE(base::DeleteFile(first_.Append("a.json")));
  EXPECT_EQ(LinkNativeMessagingHosts(dest_, {first_}), 0);
  EXPECT_TRUE(TargetOf("a.json").empty());
  std::string own;
  ASSERT_TRUE(base::ReadFileToString(dest_.Append("own.json"), &own));
  EXPECT_EQ(own, "mine");
  EXPECT_EQ(TargetOf("linked.json"), elsewhere);
}

TEST_F(CluNativeMessagingTest, ReadsOnlyTheFoldersOfImportedBrowsers) {
  const base::FilePath home("/home");
  EXPECT_TRUE(NativeMessagingFolders(home, {}, /*system=*/false).empty());
  // A browser with no such folder, and a key no source has, add none.
  EXPECT_EQ(NativeMessagingFolders(home, {"chrome", "brave", "firefox", "junk"}, /*system=*/false).size(), 2u);
  EXPECT_EQ(NativeMessagingFolders(base::FilePath(), {"chrome"}, /*system=*/true).size(), 3u);
}

}  // namespace
}  // namespace clu
