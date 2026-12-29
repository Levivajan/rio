// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_containers.h"

#include <string>
#include <vector>

#include "base/uuid.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

// Which container a new tab and a navigation use, what a removed one leaves behind, and what junk in clu.db does.
namespace clu {
namespace {

const char kSpace[] = "11111111-1111-4111-8111-111111111111";

class CluContainersTest : public testing::Test {
 protected:
  void SetUp() override {
    work_ = state_.Create("Work", "");
    bank_ = state_.Create("Bank", "green");
    ASSERT_FALSE(work_.empty());
    ASSERT_FALSE(bank_.empty());
  }

  CluContainers state_;
  std::string work_, bank_;
};

TEST_F(CluContainersTest, ARoundTripKeepsEverything) {
  EXPECT_EQ(state_.Find(work_)->color, "blue");
  ASSERT_TRUE(state_.SetSite("https://www.Bank.example/login", bank_));
  ASSERT_TRUE(state_.SetSpaceDefault(kSpace, work_));
  const std::string gone = state_.Create("Gone", "red");
  ASSERT_TRUE(state_.Remove(gone));
  const CluContainers back = CluContainers::FromJson(state_.ToJson());
  EXPECT_EQ(back.list(), state_.list());
  EXPECT_EQ(back.sites(), state_.sites());
  EXPECT_EQ(back.sites()[0].host, "bank.example");
  EXPECT_EQ(back.SpaceDefault(kSpace), work_);
  EXPECT_EQ(back.removed(), std::vector<std::string>{gone});
}

TEST_F(CluContainersTest, JunkIsSkippedAndAContainerWithDataNeverGoesForABadName) {
  for (const char* junk : {"", "[]", "{", "null", R"({"list":3,"sites":{}})"}) {
    EXPECT_TRUE(CluContainers::FromJson(junk).list().empty()) << junk;
  }
  const CluContainers state = CluContainers::FromJson(
      R"({"list":[{"id":"nope","name":"x"},{"id":")" + work_ +
      R"(","name":7,"color":"plaid"},5],"sites":[{"host":"a.example","container":")" +
      bank_ + R"("},{"host":"b.example","container":")" + work_ +
      R"("}],"spaces":{"junk":")" + work_ + R"("}})");
  ASSERT_EQ(state.list().size(), 1u);
  EXPECT_EQ(state.list()[0].name, "Container");
  EXPECT_EQ(state.list()[0].color, "grey");
  // The rule for a container that is not here went; the other stays.
  ASSERT_EQ(state.sites().size(), 1u);
  EXPECT_EQ(state.sites()[0].host, "b.example");
  EXPECT_EQ(state.SpaceDefault("junk"), "");
}

TEST_F(CluContainersTest, ANewTabFollowsTheSiteThenTheSpace) {
  ASSERT_TRUE(state_.SetSite("bank.example", bank_));
  ASSERT_TRUE(state_.SetSpaceDefault(kSpace, work_));
  const GURL bank("https://login.bank.example/");
  const GURL other("https://other.example/");
  EXPECT_EQ(state_.ForNewTab(bank, kSpace), bank_);
  EXPECT_EQ(state_.ForNewTab(other, kSpace), work_);
  EXPECT_EQ(state_.ForNewTab(other, "other space"), "");
  // A link another tab opened keeps that tab's place, whatever the space's default is.
  EXPECT_EQ(state_.ForNavigation("", other, GURL("https://b.example/")), "");
  EXPECT_EQ(state_.ForNavigation("gone", other, GURL("https://b.example/")), "");
}

TEST_F(CluContainersTest, ASpaceThatIsGoneLosesItsDefault) {
  ASSERT_TRUE(state_.SetSpaceDefault(kSpace, work_));
  EXPECT_FALSE(state_.KeepSpaces({kSpace}));
  EXPECT_TRUE(state_.KeepSpaces({"other"}));
  EXPECT_EQ(state_.SpaceDefault(kSpace), "");
}

TEST_F(CluContainersTest, ARuleActsOnEnteringItsSiteOnly) {
  ASSERT_TRUE(state_.SetSite("bank.example", bank_));
  const GURL bank("https://bank.example/");
  const GURL inside("https://my.bank.example/a");
  const GURL other("https://other.example/");
  EXPECT_EQ(state_.ForNavigation("", other, bank), bank_);
  EXPECT_EQ(state_.ForNavigation("", GURL(), bank), bank_);
  EXPECT_EQ(state_.ForNavigation(work_, bank, inside), work_);
  EXPECT_EQ(state_.ForNavigation("", bank, inside), "");
  // Leaving the site keeps the container.
  EXPECT_EQ(state_.ForNavigation(bank_, bank, other), bank_);
  // A lookalike is another site.
  EXPECT_EQ(state_.ForNavigation("", other, GURL("https://notbank.example/")), "");
}

TEST_F(CluContainersTest, TheMostSpecificRuleWins) {
  ASSERT_TRUE(state_.SetSite("example.com", work_));
  ASSERT_TRUE(state_.SetSite("shop.example.com", bank_));
  EXPECT_EQ(state_.RuleFor(GURL("https://a.shop.example.com/"))->container_id, bank_);
  EXPECT_EQ(state_.RuleFor(GURL("https://example.com./"))->container_id, work_);
  EXPECT_EQ(state_.RuleFor(GURL("chrome://settings/")), nullptr);
}

TEST_F(CluContainersTest, RemovingOneTakesItsRulesAndDefaults) {
  ASSERT_TRUE(state_.SetSite("bank.example", bank_));
  ASSERT_TRUE(state_.SetSpaceDefault(kSpace, bank_));
  ASSERT_TRUE(state_.Remove(bank_));
  EXPECT_TRUE(state_.sites().empty());
  EXPECT_EQ(state_.SpaceDefault(kSpace), "");
  EXPECT_EQ(state_.Known(bank_), "");
  EXPECT_FALSE(state_.Remove(bank_));
  EXPECT_EQ(state_.removed().size(), 1u);
  state_.ForgetRemoved(bank_);
  EXPECT_TRUE(state_.removed().empty());
}

TEST_F(CluContainersTest, CapsAndUnknownContainersAreRefused) {
  while (state_.list().size() < kMaxContainers) {
    ASSERT_FALSE(state_.Create("More", "").empty());
  }
  EXPECT_EQ(state_.Create("One more", ""), "");
  EXPECT_FALSE(state_.SetSite("a.example", "unknown"));
  EXPECT_FALSE(state_.SetSpaceDefault(kSpace, "unknown"));
  EXPECT_FALSE(state_.Update("unknown", "x", ""));
}

TEST_F(CluContainersTest, AFreeNameNeverMatchesAContainer) {
  EXPECT_EQ(state_.FreeName(" Payroll "), "Payroll");
  ASSERT_FALSE(state_.Create("Payroll", "").empty());
  EXPECT_EQ(state_.FreeName("Payroll"), "Payroll 2");
  ASSERT_FALSE(state_.Create("Payroll 2", "").empty());
  EXPECT_EQ(state_.FreeName("Payroll"), "Payroll 3");
  const std::string full(kMaxContainerName, 'x');
  ASSERT_FALSE(state_.Create(full, "").empty());
  const std::string next = state_.FreeName(full);
  EXPECT_NE(next, full);
  EXPECT_TRUE(next.ends_with(" 2")) << next;
  EXPECT_LE(next.size(), kMaxContainerName);
  EXPECT_EQ(state_.FreeName(""), "");
}

TEST(CluContainerRulesTest, NormalizesASiteAsTheUiDoes) {
  EXPECT_EQ(NormalizeContainerHost(" https://www.Bank.example/login?x=1 "), "bank.example");
  EXPECT_EQ(NormalizeContainerHost("mail.example.com"), "mail.example.com");
  EXPECT_EQ(NormalizeContainerHost("localhost"), "localhost");
  for (const char* junk : {"", "bank", "a b.com", "me@bank.example", "chrome://settings", "javascript:alert(1)", "http://[::1]/"}) {
    EXPECT_EQ(NormalizeContainerHost(junk), "") << junk;
  }
}

TEST(CluContainerRulesTest, OwnPagesNeverUseAContainer) {
  EXPECT_TRUE(UsesContainer(GURL("https://a.example/")));
  EXPECT_TRUE(UsesContainer(GURL("about:blank")));
  EXPECT_FALSE(UsesContainer(GURL("chrome://settings/")));
  EXPECT_FALSE(UsesContainer(GURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/x.html")));
}

}  // namespace
}  // namespace clu
