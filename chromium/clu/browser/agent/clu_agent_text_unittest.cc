// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_text.h"

#include <set>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace clu {
namespace {

AgentLine Line(std::string ref, std::string role, std::string name, std::string state = "") {
  AgentLine line;
  line.ref = std::move(ref);
  line.role = std::move(role);
  line.name = std::move(name);
  line.state = std::move(state);
  return line;
}

TEST(CluAgentTextTest, AddressesHideTheirSecrets) {
  EXPECT_EQ(AgentUrlText(GURL("https://api.example.com/v1/items?page=2&sort=name")),
            "https://api.example.com/v1/items?page=2&sort=name");
  EXPECT_EQ(AgentUrlText(GURL("https://ada:hunter2@example.com/a?access_token=abc&sid=1&q=cats#frag")),
            "https://example.com/a?access_token=[hidden]&sid=[hidden]&q=cats");
  EXPECT_EQ(AgentUrlText(GURL("https://example.com/")), "https://example.com/");
  EXPECT_EQ(AgentUrlText(GURL("https://example.com:8443/a/")), "https://example.com:8443/a/");
  // A reset link's path and a value under a harmless name are random too.
  EXPECT_EQ(AgentUrlText(GURL("https://example.com/reset/9f8a7b6c5d4e3f2a1b0c9d8e7f6a5b4c?r=9f8a7b6c5d4e3f2a1b0c9d8e")),
            "https://example.com/reset/[hidden]?r=[hidden]");
  EXPECT_EQ(AgentUrlText(GURL("data:text/plain,secret")), "data:...");
  EXPECT_LE(AgentUrlText(GURL("https://example.com/" + std::string(2000, 'a'))).size(), 303u);
}

// snapshot with urls: a password reset link in an open message names its site and page, never its token.
TEST(CluAgentTextTest, ALinksAddressInASnapshotHidesItsSecrets) {
  EXPECT_EQ(AgentStateText("disabled expanded"), "disabled expanded");
  EXPECT_EQ(AgentStateText("-> https://site.example/reset?token=9f8a7b"), "-> https://site.example/reset?token=[hidden]");
  EXPECT_EQ(AgentStateText("expanded -> https://site.example/a?page=2#access_token=9f8a7b"),
            "expanded -> https://site.example/a?page=2");
  EXPECT_EQ(AgentStateText("-> mailto:ada@site.example"), "-> mailto:...");
}

// What the user reads before a file is saved.
TEST(CluAgentTextTest, ADownloadsCardNamesItsAddressAndSite) {
  const GURL page("https://news.example/today");
  EXPECT_EQ(AgentDownloadText(GURL("https://evil.example/Update.dmg?token=9f8a7b"), "", page),
            "download https://evil.example/Update.dmg?token=[hidden] on news.example");
  EXPECT_EQ(AgentDownloadText(GURL("https://files.example/a"), "a \"b\".zip", page),
            "download https://files.example/a as \"a \\\"b\\\".zip\" on news.example");
  EXPECT_EQ(AgentDownloadText(GURL("blob:https://news.example/1-2"), "list.csv", page),
            "download a file the page made as \"list.csv\" on news.example");
}

TEST(CluAgentTextTest, ConsoleTextHidesItsSecrets) {
  EXPECT_EQ(HideAgentSecrets("Uncaught TypeError: x is undefined at main.js:12:4"),
            "Uncaught TypeError: x is undefined at main.js:12:4");
  EXPECT_EQ(HideAgentSecrets("error code: 404, state: open"), "error code: 404, state: open");
  EXPECT_EQ(HideAgentSecrets("login {password: \"hunter2\", user: \"ada\"}"),
            "login {password: \"[hidden]\", user: \"ada\"}");
  EXPECT_EQ(HideAgentSecrets("{\"apiKey\":\"p@ss/word\",\"n\":1}"), "{\"apiKey\":\"[hidden]\",\"n\":1}");
  EXPECT_EQ(HideAgentSecrets("Authorization: Bearer abc123"), "Authorization: Bearer [hidden]");
  EXPECT_EQ(HideAgentSecrets("sent Bearer abc123 ok"), "sent Bearer [hidden] ok");
  EXPECT_EQ(HideAgentSecrets("got eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxIn0.abc"), "got [hidden]");
  EXPECT_EQ(HideAgentSecrets("key ghp_16C7e42F292c6912E7710c838347Ae178B4a"), "key [hidden]");
  EXPECT_EQ(HideAgentSecrets(""), "");
}

TEST(CluAgentTextTest, SecretNames) {
  for (const char* name : {"access_token", "X-Api-Key", "sid", "code", "PASSWORD", "sessionId", "authorization"}) {
    EXPECT_TRUE(IsAgentSecretName(name)) << name;
  }
  for (const char* name : {"page", "author", "q", "sort", "id", "encoded"}) {
    EXPECT_FALSE(IsAgentSecretName(name)) << name;
  }
}

TEST(CluAgentTextTest, SnapshotsAreNarrowedAndPaged) {
  const std::vector<AgentLine> lines = {Line("e1", "button", "Save"), Line("e2", "link", "Save as"),
                                        Line("e3", "button", "Delete", "disabled")};
  const std::set<std::string> all = {"e1", "e2", "e3"};
  EXPECT_EQ(AgentSnapshotAnswer(lines, all, false, {}),
            "e1 button \"Save\"\ne2 link \"Save as\"\ne3 button \"Delete\" disabled\n");
  AgentSnapshotArgs args;
  args.query = "SAVE";
  EXPECT_EQ(AgentSnapshotAnswer(lines, all, false, args), "e1 button \"Save\"\ne2 link \"Save as\"\n");
  args.role = "button";
  EXPECT_EQ(AgentSnapshotAnswer(lines, all, false, args), "e1 button \"Save\"\n");
  args.query = "print";
  EXPECT_EQ(AgentSnapshotAnswer(lines, all, false, args), "Nothing matches among the page's 3 controls");
  args = {};
  args.limit = 2;
  EXPECT_EQ(AgentSnapshotAnswer(lines, all, false, args),
            "e1 button \"Save\"\ne2 link \"Save as\"\n[2 of 3. Go on with offset 2.]\n");
  args.offset = 2;
  EXPECT_EQ(AgentSnapshotAnswer(lines, all, true, args),
            "e3 button \"Delete\" disabled\n[The page has more than the 3 controls Rio looks at.]\n");
  EXPECT_EQ(AgentSnapshotAnswer(lines, {"e2"}, false, {}), "e2 link \"Save as\"\n");
  EXPECT_EQ(AgentSnapshotAnswer({}, {}, false, {}), "Nothing to click on this page");
}

AgentFrame Frame(std::string host, std::vector<AgentLine> lines, std::string text = "") {
  AgentFrame frame;
  frame.address = "https://" + host + "/in";
  frame.host = std::move(host);
  frame.answered = true;
  frame.lines = std::move(lines);
  frame.text = std::move(text);
  return frame;
}

// A frame the page's input reaches has a number, and refs of its own.
TEST(CluAgentTextTest, ANumberedFrameKeepsItsRefs) {
  std::vector<AgentFrame> frames;
  frames.push_back(Frame("id.site.test", {Line("f1e2", "button", "Next")}, "[f1e2 button] Next"));
  frames[0].number = 1;
  EXPECT_EQ(AgentFramesSnapshot(frames, {}), "[In a frame from id.site.test]\nf1e2 button \"Next\"\n");
  EXPECT_EQ(AgentTextWithFrames("", frames), "[In a frame from id.site.test]\n[f1e2 button] Next");
}

// The refs of a frame that is only read would name other elements in the page, so an answer never holds one.
TEST(CluAgentTextTest, FramesOfTheSiteAreReadWithoutRefs) {
  std::vector<AgentFrame> frames;
  frames.push_back(Frame("id.site.test", {Line("e1", "text", "Email"), Line("e2", "button", "Sign in", "disabled")}));
  frames.push_back(Frame("empty.site.test", {}));
  const std::string head = "[In a frame from id.site.test, to read only. To act there, open https://id.site.test/in or use handoff.]\n";
  EXPECT_EQ(AgentFramesSnapshot(frames, {}), head + "text \"Email\"\nbutton \"Sign in\" disabled\n");
  AgentSnapshotArgs args;
  args.query = "SIGN";
  EXPECT_EQ(AgentFramesSnapshot(frames, args), head + "button \"Sign in\" disabled\n");
  args.role = "link";
  EXPECT_EQ(AgentFramesSnapshot(frames, args), "");
  args = {};
  args.limit = 1;
  EXPECT_EQ(AgentFramesSnapshot(frames, args), head + "text \"Email\"\n[That frame has more. Narrow it with query or role.]\n");
  args.offset = 1;
  EXPECT_EQ(AgentFramesSnapshot(frames, args), "");
  args = {};
  args.ref = "e1";
  EXPECT_EQ(AgentFramesSnapshot(frames, args), "");
  frames.pop_back();
  frames[0].answered = false;
  EXPECT_EQ(AgentFramesSnapshot(frames, {}), "[A frame from id.site.test did not answer.]\n");
}

TEST(CluAgentTextTest, AReadHoldsItsFramesText) {
  std::vector<AgentFrame> frames;
  frames.push_back(Frame("id.site.test", {}, "[text \"Email\"]\n[button] Sign in"));
  EXPECT_EQ(AgentTextWithFrames("Home\n(frame from ads.test, not read)\n(frame from id.site.test, not read)\nEnd", frames),
            "Home\n(frame from ads.test, not read)\n(frame from id.site.test, read below)\nEnd\n"
            "[In a frame from id.site.test, to read only. To act there, open https://id.site.test/in or use handoff.]\n"
            "[text \"Email\"]\n[button] Sign in");
  frames[0].text.clear();
  EXPECT_EQ(AgentTextWithFrames("Home", frames), "Home");
}

TEST(CluAgentTextTest, SnapshotArguments) {
  auto parse = [](std::string_view json) {
    return ParseAgentSnapshotArgs(*base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC));
  };
  EXPECT_EQ(parse("{}")->limit, 300u);
  EXPECT_EQ(parse(R"({"limit":99999})")->limit, 1500u);
  EXPECT_FALSE(parse(R"({"limit":0})").has_value());
  EXPECT_FALSE(parse(R"({"offset":-1})").has_value());
  EXPECT_TRUE(parse(R"({"visible":true,"ref":"e4"})")->visible);
}

TEST(CluAgentTextTest, ChangesSayWhatIsNewDifferentAndGone) {
  const std::vector<AgentLine> before = {Line("e1", "button", "Menu", "collapsed"), Line("e2", "link", "Home"),
                                         Line("e3", "button", "Close")};
  const std::vector<AgentLine> after = {Line("e1", "button", "Menu", "expanded"), Line("e4", "menuitem", "Rename"),
                                        Line("e2", "link", "Home")};
  EXPECT_EQ(AgentChanges(before, after),
            "Changed (+ new, ~ different, - gone):\n~ e1 button \"Menu\" expanded\n+ e4 menuitem \"Rename\"\n"
            "- e3 button \"Close\"");
  EXPECT_EQ(AgentChanges(before, before), "Nothing on the page changed that Rio can see.");
  EXPECT_EQ(AgentChanges({}, before, 1),
            "Changed (+ new, ~ different, - gone):\n+ e1 button \"Menu\" collapsed\n[2 more. Take a snapshot.]");
}

}  // namespace
}  // namespace clu
