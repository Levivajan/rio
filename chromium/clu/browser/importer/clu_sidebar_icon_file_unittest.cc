// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_sidebar_icon_file.h"

#include <string>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr char kPng[] = "\x89PNG\r\n\x1a\nrest";
// md5("hello").
constexpr char kHello[] = "5d41402abc4b2a76b9719d911017c592";

TEST(CluSidebarIconFileTest, NamesTheFileByTheItemsMd5) {
  const base::FilePath root(FILE_PATH_LITERAL("/r"));
  EXPECT_EQ(Md5Name("hello"), kHello);
  const base::FilePath item = SidebarIconPath(root, "item:hello");
  EXPECT_EQ(item.BaseName().value(), kHello);
  EXPECT_EQ(item.DirName().BaseName().value(), "SidebarItemsFaviconCache");
  const base::FilePath archived = SidebarIconPath(root, "archive:hello");
  EXPECT_EQ(archived.BaseName().value(), kHello);
  EXPECT_EQ(archived.DirName().BaseName().value(), "ArchiveItemsFaviconCache");
  // An id is hashed, so one with a path in it stays inside the folder.
  EXPECT_EQ(SidebarIconPath(root, "item:../../x").DirName(), item.DirName());

  EXPECT_TRUE(SidebarIconPath(root, "item:").empty());
  EXPECT_TRUE(SidebarIconPath(root, "space:hello").empty());
  EXPECT_TRUE(SidebarIconPath(root, "").empty());
  EXPECT_TRUE(SidebarIconPath(base::FilePath(), "item:hello").empty());
}

TEST(CluSidebarIconFileTest, ReadsOnlySmallRegularPngFiles) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::FilePath root = dir.GetPath();
  const base::FilePath icon = SidebarIconPath(root, "item:hello");
  EXPECT_EQ(ReadSidebarIcon(root, "item:hello"), "");

  ASSERT_TRUE(base::CreateDirectory(icon.DirName()));
  ASSERT_TRUE(base::WriteFile(icon, kPng));
  EXPECT_EQ(ReadSidebarIcon(root, "item:hello"), kPng);

  // Not a PNG, too big, a link and a folder.
  ASSERT_TRUE(base::WriteFile(icon, "<svg/>"));
  EXPECT_EQ(ReadSidebarIcon(root, "item:hello"), "");
  ASSERT_TRUE(base::WriteFile(icon, kPng + std::string(256 * 1024, 'x')));
  EXPECT_EQ(ReadSidebarIcon(root, "item:hello"), "");
  const base::FilePath elsewhere = root.Append("elsewhere.png");
  ASSERT_TRUE(base::WriteFile(elsewhere, kPng));
  ASSERT_TRUE(base::DeleteFile(icon));
  ASSERT_TRUE(base::CreateSymbolicLink(elsewhere, icon));
  EXPECT_EQ(ReadSidebarIcon(root, "item:hello"), "");
  ASSERT_TRUE(base::DeleteFile(icon));
  ASSERT_TRUE(base::CreateDirectory(icon));
  EXPECT_EQ(ReadSidebarIcon(root, "item:hello"), "");
}

}  // namespace
}  // namespace clu
