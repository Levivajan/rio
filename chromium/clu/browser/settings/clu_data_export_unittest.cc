// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/settings/clu_data_export.h"

#include <optional>
#include <string>
#include <vector>

#include "base/uuid.h"
#include "base/values.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/settings/clu_translate_reset.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/translate/core/browser/translate_pref_names.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "testing/gtest/include/gtest/gtest.h"

// Advanced's Export Data file and its Reset Translated-site Prompts button.
namespace clu {
namespace {

constexpr int64_t kNow = 1'800'000'000'000;

class CluDataExportTest : public testing::Test {
 protected:
  void SetUp() override {
    space_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
    tree_.SetSpaces({space_});
  }

  std::string Add(const DropTarget& target,
                  const std::string& url,
                  const std::string& title) {
    NewTab tab;
    tab.url = url;
    tab.title = title;
    return tree_.InsertTab(tab, target, kNow).value_or("");
  }

  CluTabTree tree_;
  std::string space_;
};

TEST_F(CluDataExportTest, ListsPinnedFoldersAndTodayAsLinks) {
  const std::string folder =
      tree_.CreateFolder(space_, "", "Reading", std::nullopt, kNow)
          .value_or("");
  ASSERT_FALSE(folder.empty());
  Add(DropTarget::Pinned(space_, "", 1), "https://mail.test/", "Mail");
  Add(DropTarget::Pinned(space_, folder, 0), "https://news.test/a",
      "News");
  Add(DropTarget::Today(space_, 0), "https://docs.test/", "Docs");

  EXPECT_EQ(SpaceMarkdown(tree_, space_, "Home"),
            "\n## Home\n"
            "\n### Pinned\n\n"
            "- Reading\n"
            "  - [News](https://news.test/a)\n"
            "- [Mail](https://mail.test/)\n"
            "\n### Today\n\n"
            "- [Docs](https://docs.test/)\n");
}

TEST_F(CluDataExportTest, FavoritesHaveTheirOwnSectionAndNoneLeaveItOut) {
  EXPECT_EQ(FavoritesMarkdown(tree_, "Favorites"), "");
  Add(DropTarget::Favorite(0), "https://cal.test/", "Calendar");
  EXPECT_EQ(FavoritesMarkdown(tree_, "Favorites (Work)"),
            "\n## Favorites (Work)\n\n- [Calendar](https://cal.test/)\n");
}

TEST_F(CluDataExportTest, JunkTitlesAndUrlsCannotBreakTheList) {
  // A title with Markdown, brackets and a line break; a URL with parentheses; an empty title.
  Add(DropTarget::Today(space_, 0), "https://a.test/x_(y)", "*Bold* [x]\nnext");
  Add(DropTarget::Today(space_, 1), "https://b.test/", "");
  const std::string md = SpaceMarkdown(tree_, space_, "");
  EXPECT_NE(md.find("## Untitled Space"), std::string::npos);
  EXPECT_NE(md.find("- [https://b.test/](https://b.test/)"), std::string::npos);
  EXPECT_NE(md.find("](https://a.test/x_%28y%29)"), std::string::npos);
  EXPECT_NE(md.find("[\\*Bold\\* \\[x\\] next]"), std::string::npos);
  // An empty space writes only its heading.
  CluTabTree empty;
  empty.SetSpaces({space_});
  EXPECT_EQ(SpaceMarkdown(empty, space_, "Quiet"), "\n## Quiet\n");
}

// Settings > Shortcuts lists another profile's rows: favorites, then pinned tabs with their folders opened, no Today tab.
TEST_F(CluDataExportTest, ProfileTabRowsAreTheFavoritesAndPinnedTabs) {
  const std::string calendar =
      Add(DropTarget::Favorite(0), "https://cal.test/", "Calendar");
  const std::string folder =
      tree_.CreateFolder(space_, "", "Reading", std::nullopt, kNow).value_or("");
  const std::string news =
      Add(DropTarget::Pinned(space_, folder, 0), "https://news.test/a", "News");
  const std::string mail =
      Add(DropTarget::Pinned(space_, "", 1), "https://mail.test/", "Mail");
  Add(DropTarget::Today(space_, 0), "https://docs.test/", "Docs");
  const std::vector<ProfileTabRow> rows = ProfileTabRows(tree_, {space_});
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[0].id, calendar);
  EXPECT_EQ(rows[0].space_id, "");
  EXPECT_EQ(rows[1].id, news);
  EXPECT_EQ(rows[1].title, "News");
  EXPECT_EQ(rows[1].url, "https://news.test/a");
  EXPECT_EQ(rows[1].space_id, space_);
  EXPECT_EQ(rows[2].id, mail);
  EXPECT_TRUE(ProfileTabRows(tree_, {}).size() == 1u);
}

TEST(CluTranslateResetTest, ClearsSitePromptsAndCountsAndKeepsLanguages) {
  TestingPrefServiceSimple prefs;
  PrefRegistrySimple* registry = prefs.registry();
  registry->RegisterDictionaryPref(
      translate::prefs::kPrefNeverPromptSitesWithTime);
  registry->RegisterDictionaryPref(
      translate::TranslatePrefs::kPrefTranslateDeniedCount);
  registry->RegisterDictionaryPref(
      translate::TranslatePrefs::kPrefTranslateIgnoredCount);
  registry->RegisterDictionaryPref(
      translate::TranslatePrefs::kPrefTranslateAcceptedCount);
  registry->RegisterListPref(translate::prefs::kBlockedLanguages);

  prefs.SetDict(translate::prefs::kPrefNeverPromptSitesWithTime,
                base::DictValue().Set("news.test", "13300000000000000"));
  prefs.SetDict(translate::TranslatePrefs::kPrefTranslateDeniedCount,
                base::DictValue().Set("fr", 3));
  prefs.SetDict(translate::TranslatePrefs::kPrefTranslateAcceptedCount,
                base::DictValue().Set("de", 2));
  prefs.SetList(translate::prefs::kBlockedLanguages,
                base::ListValue().Append("en").Append("hy"));

  ResetTranslatePrompts(&prefs);

  EXPECT_TRUE(
      prefs.GetDict(translate::prefs::kPrefNeverPromptSitesWithTime).empty());
  EXPECT_TRUE(
      prefs.GetDict(translate::TranslatePrefs::kPrefTranslateDeniedCount)
          .empty());
  EXPECT_TRUE(
      prefs.GetDict(translate::TranslatePrefs::kPrefTranslateAcceptedCount)
          .empty());
  EXPECT_EQ(prefs.GetList(translate::prefs::kBlockedLanguages).size(), 2u);
  // No prefs (a missing profile) is a no-op.
  ResetTranslatePrompts(nullptr);
}

}  // namespace
}  // namespace clu
