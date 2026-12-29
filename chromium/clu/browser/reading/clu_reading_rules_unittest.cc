// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/reading/clu_reading_rules.h"

#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace clu {
namespace {

OfferInput French() {
  OfferInput in;
  in.source = "fr";
  in.target = "en";
  in.reads = "en-US,en";
  return in;
}

TEST(CluReadingRulesTest, ReaderIsForWebPagesAndOfferedBelowTheFrontPage) {
  EXPECT_TRUE(IsReadableUrl(GURL("https://a.test/")));
  EXPECT_FALSE(OffersReader(GURL("https://a.test/")));
  EXPECT_TRUE(OffersReader(GURL("https://a.test/2026/harbor")));
  for (const char* url : {"chrome://clu-settings/", "file:///tmp/a.html",
                          "about:blank", "javascript:1", ""}) {
    EXPECT_FALSE(IsReadableUrl(GURL(url))) << url;
    EXPECT_FALSE(OffersReader(GURL(url))) << url;
  }
}

TEST(CluReadingRulesTest, PageLanguagesAsMacosNamesThem) {
  EXPECT_EQ(MacLanguage("fr"), "fr");
  EXPECT_EQ(MacLanguage("pt-BR"), "pt");
  EXPECT_EQ(MacLanguage("en_US"), "en");
  EXPECT_EQ(MacLanguage("zh-CN"), "zh");
  EXPECT_EQ(MacLanguage("zh"), "zh");
  EXPECT_EQ(MacLanguage("zh-Hant-HK"), "zh-TW");
  EXPECT_EQ(MacLanguage("zh-HK"), "zh-TW");
  EXPECT_EQ(MacLanguage("iw"), "he");
  EXPECT_EQ(MacLanguage("no"), "nb");
  EXPECT_EQ(MacLanguage("tl"), "fil");
  for (const char* none : {"", "und", "x", "12", "english", "-", "\xff\xfe"}) {
    EXPECT_EQ(MacLanguage(none), "") << none;
  }
  EXPECT_EQ(ChromiumLanguage("zh"), "zh-CN");
  EXPECT_EQ(ChromiumLanguage("zh-TW"), "zh-TW");
  EXPECT_TRUE(SameLanguage("en-GB", "en"));
  EXPECT_FALSE(SameLanguage("zh", "zh-TW"));
  EXPECT_FALSE(SameLanguage("", ""));
}

TEST(CluReadingRulesTest, TheTargetIsTheChoiceThenTheFirstLanguageThePersonReads) {
  const std::vector<std::string> mac = {"de", "en", "fr"};
  EXPECT_EQ(TargetLanguage("de", "en-US,en", "fr", mac), "de");
  EXPECT_EQ(TargetLanguage("", "de-DE,de,en", "fr", mac), "de");
  // The page is in their first language: the next one.
  EXPECT_EQ(TargetLanguage("", "de,en", "de", mac), "en");
  // One the Mac doesn't translate is passed over.
  EXPECT_EQ(TargetLanguage("", "hy,fr", "de", mac), "fr");
  EXPECT_EQ(TargetLanguage("", "hy", "de", mac), "en");
  EXPECT_EQ(TargetLanguage("", "", "de", {}), "en");
}

TEST(CluReadingRulesTest, OffersOnlyLanguagesThePersonDoesNotRead) {
  EXPECT_TRUE(ShouldOffer(French()));
  OfferInput in = French();
  in.reads = "en,fr-CA";
  EXPECT_FALSE(ShouldOffer(in));
  in = French();
  in.source = "";
  EXPECT_FALSE(ShouldOffer(in));
  in = French();
  in.target = "fr";
  EXPECT_FALSE(ShouldOffer(in));
  in = French();
  in.no_translate = true;
  EXPECT_FALSE(ShouldOffer(in));
  in = French();
  in.never_language = true;
  EXPECT_FALSE(ShouldOffer(in));
  in = French();
  in.never_site = true;
  EXPECT_FALSE(ShouldOffer(in));
  in = French();
  in.offer = false;
  EXPECT_FALSE(ShouldOffer(in));
  // They asked for this one always, but not on a site they turned off.
  in.always_language = true;
  EXPECT_TRUE(ShouldOffer(in));
  in.never_site = true;
  EXPECT_FALSE(ShouldOffer(in));
}

TEST(CluReadingRulesTest, TheRequestCarriesTheTextsAsJson) {
  const std::optional<base::Value> request = base::JSONReader::Read(
      TranslateRequest("fr", "en", {"Bonjour \"vous\"\n", "é"}),
      base::JSON_PARSE_RFC);
  ASSERT_TRUE(request && request->is_dict());
  EXPECT_EQ(*request->GetDict().FindString("from"), "fr");
  EXPECT_EQ(*request->GetDict().FindString("to"), "en");
  const base::ListValue& texts = *request->GetDict().FindList("texts");
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts[0].GetString(), "Bonjour \"vous\"\n");
}

TEST(CluReadingRulesTest, TranslatorLines) {
  using Kind = TranslatorLine::Kind;
  const TranslatorLine text = ParseTranslatorLine(R"({"i":1,"t":"Hello"})", 2);
  EXPECT_EQ(text.kind, Kind::kText);
  EXPECT_EQ(text.index, 1);
  EXPECT_EQ(text.text, "Hello");
  EXPECT_EQ(ParseTranslatorLine(R"({"done":true})", 2).kind, Kind::kDone);
  EXPECT_EQ(ParseTranslatorLine(R"({"error":"not-installed"})", 2).problem,
            TranslationProblem::kNotInstalled);
  EXPECT_EQ(ParseTranslatorLine(R"({"error":"unsupported"})", 2).problem,
            TranslationProblem::kUnsupported);
  EXPECT_EQ(ParseTranslatorLine(R"({"error":"?"})", 2).problem,
            TranslationProblem::kFailed);
  for (const char* junk :
       {"", "x", "[]", "{}", R"({"i":2,"t":"x"})", R"({"i":-1,"t":"x"})",
        R"({"i":0})", R"({"i":"0","t":"x"})", R"({"done":false})"}) {
    EXPECT_EQ(ParseTranslatorLine(junk, 2).kind, Kind::kJunk) << junk;
  }
}

TEST(CluReadingRulesTest, LinesArriveInPieces) {
  std::string buffer = "{\"i\":0}\n\n{\"i\":";
  EXPECT_EQ(TakeLines(buffer), (std::vector<std::string>{"{\"i\":0}"}));
  EXPECT_EQ(buffer, "{\"i\":");
  buffer += "1}\n";
  EXPECT_EQ(TakeLines(buffer), (std::vector<std::string>{"{\"i\":1}"}));
  EXPECT_EQ(buffer, "");
}

TEST(CluReadingRulesTest, StatusAndLanguagesFromTheHelper) {
  EXPECT_EQ(ParsePairStatus("{\"status\":\"installed\"}\n"),
            PairStatus::kInstalled);
  EXPECT_EQ(ParsePairStatus(R"({"status":"supported"})"),
            PairStatus::kSupported);
  EXPECT_EQ(ParsePairStatus(R"({"status":"unsupported"})"),
            PairStatus::kUnsupported);
  EXPECT_FALSE(ParsePairStatus(R"({"status":"maybe"})"));
  EXPECT_FALSE(ParsePairStatus(""));
  EXPECT_EQ(ParseLanguages(R"({"languages":["en","zh-TW",7,"","english"]})"),
            (std::vector<std::string>{"en", "zh-TW"}));
  EXPECT_TRUE(ParseLanguages("junk").empty());
}

TEST(CluReadingRulesTest, ABatchKeepsItsPositionsOrIsNone) {
  std::optional<base::Value> value = base::JSONReader::Read(
      R"({"texts":["a","b"],"written":3})", base::JSON_PARSE_RFC);
  std::optional<TextBatch> batch = ParseBatch(*value);
  ASSERT_TRUE(batch);
  EXPECT_EQ(batch->texts, (std::vector<std::string>{"a", "b"}));
  EXPECT_EQ(batch->written, 3);
  value = base::JSONReader::Read(R"({"texts":["a",1]})", base::JSON_PARSE_RFC);
  EXPECT_FALSE(ParseBatch(*value));
  EXPECT_FALSE(ParseBatch(base::Value("a")));
  base::ListValue many;
  for (size_t i = 0; i < kMaxBatchTexts + 5; ++i) {
    many.Append("x");
  }
  batch = ParseBatch(
      base::Value(base::DictValue().Set("texts", std::move(many))));
  ASSERT_TRUE(batch);
  EXPECT_EQ(batch->texts.size(), kMaxBatchTexts);
}

TEST(CluReadingRulesTest, StateValues) {
  ReadingSnapshot s;
  EXPECT_TRUE(TranslationValue(s).is_none());
  EXPECT_EQ(ReaderValue(s).FindBool("available"), false);
  s.reader_on = true;
  s.translation = TranslationSnapshot{.source = "fr",
                                      .target = "en",
                                      .status = TranslationStatus::kTranslating,
                                      .percent = 40,
                                      .always_language = true};
  EXPECT_EQ(ReaderValue(s).FindBool("on"), true);
  const base::Value value = TranslationValue(s);
  const base::DictValue& t = value.GetDict();
  EXPECT_EQ(*t.FindString("source"), "fr");
  EXPECT_EQ(*t.FindString("status"), "translating");
  EXPECT_TRUE(t.Find("problem")->is_none());
  EXPECT_DOUBLE_EQ(*t.FindDouble("progress"), 0.4);
  EXPECT_EQ(t.FindBool("alwaysLanguage"), true);
  EXPECT_EQ(t.size(), 8u);
  s.translation->source.clear();
  s.translation->problem = TranslationProblem::kNotInstalled;
  const base::Value unknown = TranslationValue(s);
  EXPECT_TRUE(unknown.GetDict().Find("source")->is_none());
  EXPECT_EQ(*unknown.GetDict().FindString("problem"), "not-installed");
}

}  // namespace
}  // namespace clu
