// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_filter_compiler.h"

#include <string>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/values_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"

// Added filter lists compile to the rules src/shared/filters.ts makes of the same lines (its tests are
// scripts/chromium/blocker/abp.test.ts and src/shared/myFilters.test.ts).
namespace clu {
namespace {

base::ListValue RulesOf(const std::string& text) {
  return std::move(CompileFilterLists({text}).rules);
}

int UsedOf(const std::string& text) {
  return CompileFilterLists({text}).used[0];
}

TEST(CluFilterCompilerTest, KeepsAnchorsAndTurnsAHostIntoADomain) {
  EXPECT_EQ(RulesOf("||cdn.example/track/\n||Tracker.Example^"),
            base::test::ParseJsonList(R"([
    {"priority":1,"action":{"type":"block"},"condition":{"requestDomains":["tracker.example"]}},
    {"priority":1,"action":{"type":"block"},"condition":{"urlFilter":"||cdn.example/track/"}}])"));
}

TEST(CluFilterCompilerTest, ReadsTheOptions) {
  EXPECT_EQ(
      RulesOf("/pixel.$image,script,third-party,domain=a.com|~b.a.com,"
              "match-case\n/x.js$~script,1p\n@@||news.example^$document"),
      base::test::ParseJsonList(R"([
    {"priority":2,"action":{"type":"allowAllRequests"},
     "condition":{"urlFilter":"||news.example^","resourceTypes":["main_frame","sub_frame"]}},
    {"priority":1,"action":{"type":"block"},
     "condition":{"urlFilter":"/pixel.","resourceTypes":["image","script"],"domainType":"thirdParty",
                  "initiatorDomains":["a.com"],"excludedInitiatorDomains":["b.a.com"],
                  "isUrlFilterCaseSensitive":true}},
    {"priority":1,"action":{"type":"block"},
     "condition":{"urlFilter":"/x.js","excludedResourceTypes":["script","main_frame"],
                  "domainType":"firstParty"}}])"));
}

TEST(CluFilterCompilerTest, SkipsWhatItCannotSayAndNeverBlocksAPage) {
  for (const char* line :
       {"/banner\\d+/", "/ads.js$redirect=noop.js", "/ads.js$csp=script-src",
        "||example.com^$document", "/ads.js$domain=example.*", "||*.example^",
        "*", "/p\xc3\xbc" "bli", "two words", "a.com##+js(set, x, 1)",
        "a.com#?#div:-abp-has(.ad)", "##div:has-text(Sponsored)",
        "##.a{color:red}", "example.*##.ad", "! a comment", "# a comment",
        "[Adblock Plus 2.0]", "0.0.0.0 0.0.0.0"}) {
    const CompiledFilters out = CompileFilterLists({line});
    EXPECT_EQ(out.used, std::vector<int>{0}) << line;
    EXPECT_TRUE(out.rules.empty()) << line;
    EXPECT_TRUE(out.cosmetic.generic.empty()) << line;
  }
  EXPECT_EQ(UsedOf(base::StrCat({"/", std::string(2000, 'a')})), 0);
}

TEST(CluFilterCompilerTest, ReadsHostsFilesAndPlainHosts) {
  const CompiledFilters out = CompileFilterLists(
      {"# hosts\r\n0.0.0.0 0.0.0.0\r\n127.0.0.1 localhost\r\n0.0.0.0 "
       "spy.example\r\nads.example\r\n"});
  EXPECT_EQ(out.used, std::vector<int>{2});
  EXPECT_EQ(out.rules, base::test::ParseJsonList(R"([
    {"priority":1,"action":{"type":"block"},
     "condition":{"requestDomains":["ads.example","spy.example"]}}])"));
}

TEST(CluFilterCompilerTest, GroupsHostsAndPutsExceptionsFirst) {
  std::string text = "/one.js\n/one.js\n||h1.example^$third-party\n@@/keep.js\n";
  for (int i = 0; i < 1500; ++i) {
    base::StrAppend(&text, {"||h", base::NumberToString(i), ".example^\n"});
  }
  const base::ListValue rules = RulesOf(text);
  // The exception, two groups of hosts (h1.example's third-party rule adds nothing), and the block once.
  ASSERT_EQ(rules.size(), 4u);
  EXPECT_EQ(*rules[0].GetDict().FindStringByDottedPath("action.type"), "allow");
  EXPECT_EQ(rules[1]
                .GetDict()
                .FindListByDottedPath("condition.requestDomains")
                ->size(),
            kFilterDomainsPerRule);
  EXPECT_EQ(*rules[3].GetDict().FindStringByDottedPath("condition.urlFilter"),
            "/one.js");
}

TEST(CluFilterCompilerTest, HidesAndUnhidesAcrossLists) {
  const CompiledFilters out = CompileFilterLists(
      {"##.a\n##.b\nx.example,~s.x.example##.c\n@@||y.example^$generichide",
       "#@#.b\nx.example#@#.a"});
  EXPECT_EQ(out.used, (std::vector<int>{4, 2}));
  EXPECT_EQ(CosmeticCssFor(out.cosmetic, "z.example"),
            ".a{display:none!important}\n");
  EXPECT_EQ(CosmeticCssFor(out.cosmetic, "x.example"),
            ".c{display:none!important}\n");
  EXPECT_EQ(CosmeticCssFor(out.cosmetic, "s.x.example"), "");
  EXPECT_EQ(CosmeticCssFor(out.cosmetic, "y.example"), "");
}

TEST(CluFilterCompilerTest, AddedRulesTakeTheIdsLeft) {
  BlockerRules built_in;
  built_in.rules.Append(base::DictValue().Set("id", kMaxBlockerRules - 1));
  const base::ListValue added =
      AddedRules(RulesOf("@@/keep.js\n/one.js"), built_in);
  ASSERT_EQ(added.size(), 1u);
  EXPECT_EQ(added[0].GetDict().FindInt("id"), kMaxBlockerRules);
  EXPECT_EQ(*added[0].GetDict().FindStringByDottedPath("action.type"),
            "allow");
}

TEST(CluFilterCompilerTest, ListsComeFromHttpsOnly) {
  EXPECT_TRUE(IsFilterListUrl("https://lists.example/a.txt"));
  EXPECT_TRUE(IsFilterListUrl("http://127.0.0.1:8000/a.txt"));
  for (const char* url :
       {"", "http://lists.example/a.txt", "file:///etc/hosts", "data:,x",
        "chrome://settings", "https://me:pw@lists.example/a.txt"}) {
    EXPECT_FALSE(IsFilterListUrl(url)) << url;
  }
  EXPECT_EQ(ReadFilterLists(base::test::ParseJson(R"([
      {"url":"https://a.example/l.txt","name":"A","on":false}, 7,
      {"url":"http://b.example/l.txt","name":"B","on":true},
      {"url":"https://a.example/l.txt","name":"Again","on":true}])")),
            (std::vector<FilterListEntry>{
                {"https://a.example/l.txt", "A", false}}));
  EXPECT_TRUE(ReadFilterLists(base::Value("junk")).empty());
}

}  // namespace
}  // namespace clu
