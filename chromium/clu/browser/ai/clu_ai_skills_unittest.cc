// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ai/clu_ai_skills.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

TEST(CluAiSkillsTest, ShortTextGoesToTheModel) {
  EXPECT_TRUE(SkillFitsModel("A short page."));
  EXPECT_FALSE(SkillFitsModel(""));
  EXPECT_FALSE(SkillFitsModel("  \n "));
  EXPECT_TRUE(SkillFitsModel(std::string(kMaxModelText, 'a')));
  EXPECT_FALSE(SkillFitsModel(std::string(kMaxModelText + 1, 'a')));
}

TEST(CluAiSkillsTest, SkillAnswersKeepTheirLines) {
  // rio-ai skill escapes the model's lines; the bar shows them as a list.
  EXPECT_EQ(SkillAnswerLines("- Preheat oven\\n- Mix flour\\n- Bake 20 min"),
            "- Preheat oven\n- Mix flour\n- Bake 20 min");
  EXPECT_EQ(SkillAnswerLines("  Ana Silva \\n\\n  Bo Chen  "), "Ana Silva\nBo Chen");
  EXPECT_EQ(SkillAnswerLines("C:\\\\temp\\\\new"), "C:\\temp\\new");
  EXPECT_EQ(SkillAnswerLines("a \\t b\\"), "a \\t b\\");
  EXPECT_EQ(SkillAnswerLines("\\n \\n"), "");
}

TEST(CluAiSkillsTest, QuestionsAreAskedOfThePage) {
  EXPECT_TRUE(IsPageQuestion(u"refund?"));
  EXPECT_TRUE(IsPageQuestion(u"can I get a refund"));
  EXPECT_FALSE(IsPageQuestion(u"refund"));
  EXPECT_FALSE(IsPageQuestion(u"annual plan"));
  EXPECT_FALSE(IsPageQuestion(u"   "));
  EXPECT_FALSE(IsPageQuestion(std::u16string(501, u'a') + u"?"));
}

TEST(CluAiSkillsTest, AnswersKeepOnlyRealQuotes) {
  const std::string page =
      "Pricing. Annual plans are billed upfront and refunded pro rata within 30 "
      "days. Monthly plans renew.";
  std::optional<PageAnswer> a = ParsePageAnswer(
      "Yes, pro rata within 30 days. || Annual plans are billed upfront and "
      "refunded pro rata within 30 days.",
      page);
  ASSERT_TRUE(a);
  EXPECT_EQ(a->text, "Yes, pro rata within 30 days.");
  EXPECT_EQ(a->quote,
            "Annual plans are billed upfront and refunded pro rata within 30 "
            "days.");
  // A changed ending still finds the sentence by its first words.
  a = ParsePageAnswer(
      "Yes. || Annual plans are billed upfront and refunded pro rata forever.",
      page);
  ASSERT_TRUE(a);
  EXPECT_EQ(a->quote, "Annual plans are billed upfront and refunded pro");
  // A made-up sentence, or none, gives no quote.
  a = ParsePageAnswer("Yes. || Refunds are instant.", page);
  ASSERT_TRUE(a);
  EXPECT_EQ(a->quote, "");
  a = ParsePageAnswer("The page does not say.", page);
  ASSERT_TRUE(a);
  EXPECT_EQ(a->text, "The page does not say.");
  EXPECT_FALSE(ParsePageAnswer("", page));
  EXPECT_FALSE(ParsePageAnswer(" || Pricing.", page));
  EXPECT_FALSE(ParsePageAnswer("I'm sorry, I can't help.", page));
}

}  // namespace
}  // namespace clu
