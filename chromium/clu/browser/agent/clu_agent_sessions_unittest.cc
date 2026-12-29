// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_sessions.h"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

constexpr char kTab[] = "00000000-0000-4000-8000-0000000000b1";
constexpr char kSpace[] = "00000000-0000-4000-8000-0000000000c1";
constexpr char kApp[] = "app:/System/Applications/Utilities/Terminal.app";

class CluAgentSessionsTest : public testing::Test {
 protected:
  void SetUp() override { s().ResetForTest(); }
  void TearDown() override {
    // A request or pause still waiting is refused here, after the test body's `out` is gone: Into writes no more.
    running_ = false;
    s().ResetForTest();
  }
  CluAgentSessions& s() { return CluAgentSessions::Get(); }

  // A decision callback that writes into `out` while the test body runs.
  CluAgentSessions::Decision Into(std::optional<bool>* out) {
    return base::BindOnce(
        [](const bool* running, std::optional<bool>* o, bool allowed) {
          if (*running) {
            *o = allowed;
          }
        },
        &running_, out);
  }

 private:
  bool running_ = true;
};

TEST_F(CluAgentSessionsTest, AsksOncePerSpaceAndRemembersForTheSession) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  EXPECT_EQ(s().SessionFor("Claude Code", kApp), id);
  std::optional<bool> first, second;
  s().RequestSpace(id, kSpace, "Work", Into(&first));
  s().RequestSpace(id, kSpace, "Work", Into(&second));
  base::DictValue state = s().StateValue();
  const base::DictValue* request = state.FindDict("request");
  ASSERT_TRUE(request);
  EXPECT_EQ(*request->FindString("client"), "Claude Code");
  EXPECT_EQ(*request->FindString("spaceName"), "Work");
  EXPECT_FALSE(first);
  EXPECT_TRUE(s().Decide(*request->FindString("id"), true));
  EXPECT_EQ(first, true);
  EXPECT_EQ(second, true);
  EXPECT_TRUE(s().Allowed(id, kSpace));
  EXPECT_TRUE(s().StateValue().Find("request")->is_none());
  std::optional<bool> third;
  s().RequestSpace(id, kSpace, "Work", Into(&third));
  EXPECT_EQ(third, true);
  EXPECT_FALSE(s().Decide("junk", true));
}

TEST_F(CluAgentSessionsTest, DontAllowRefuses) {
  const std::string id = s().SessionFor("Codex", kApp);
  std::optional<bool> got;
  s().RequestSpace(id, kSpace, "Work", Into(&got));
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), false);
  EXPECT_EQ(got, false);
  EXPECT_FALSE(s().Allowed(id, kSpace));
}

TEST_F(CluAgentSessionsTest, StopLetsGoAndRevokesTheSpace) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  std::optional<bool> got;
  s().RequestSpace(id, kSpace, "Work", Into(&got));
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), true);
  s().Hold(id, kTab, kSpace);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("client"), "Claude Code");
  EXPECT_TRUE(s().Stop(kTab));
  EXPECT_FALSE(s().Holds(id, kTab));
  EXPECT_FALSE(s().Allowed(id, kSpace));
  EXPECT_FALSE(s().Stop(kTab));
}

TEST_F(CluAgentSessionsTest, SensitivePagesWaitForAClick) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  s().Hold(id, kTab, kSpace);
  std::optional<bool> got;
  const std::string pause = s().Pause(id, kTab, AgentPause::kPurchase, "click", "click e2", Into(&got));
  EXPECT_FALSE(got);
  EXPECT_FALSE(pause.empty());
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("paused"), "purchase");
  EXPECT_TRUE(s().Resume(kTab, pause, false));
  EXPECT_EQ(got, false);
  EXPECT_TRUE(s().StateValue().FindDict("holds")->FindDict(kTab)->Find("paused")->is_none());
  EXPECT_TRUE(s().StateValue().FindDict("holds")->FindDict(kTab)->Find("pauseId")->is_none());
  std::optional<bool> clean;
  EXPECT_TRUE(s().Pause(id, kTab, AgentPause::kNone, "click", "click e2", Into(&clean)).empty());
  EXPECT_EQ(clean, true);
  std::optional<bool> stranger;
  s().Pause(s().SessionFor("Other", kApp), kTab, AgentPause::kNone, "click", "click e2", Into(&stranger));
  EXPECT_EQ(stranger, false);
}

// Continue approves only the pause the card showed: a newer pause on the tab refuses the older one and gets its own
// id, and the older id approves nothing.
TEST_F(CluAgentSessionsTest, ContinueApprovesOnlyThePauseItShowed) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  s().Hold(id, kTab, kSpace);
  std::optional<bool> first, second;
  const std::string a = s().Pause(id, kTab, AgentPause::kPurchase, "click", "click \"Add to cart\" (e3)", Into(&first));
  const base::DictValue shown = s().StateValue();
  const base::DictValue* row = shown.FindDict("holds")->FindDict(kTab);
  EXPECT_EQ(*row->FindString("pauseId"), a);
  EXPECT_EQ(*row->FindString("action"), "click");
  EXPECT_EQ(*row->FindString("target"), "click \"Add to cart\" (e3)");
  const std::string b = s().Pause(id, kTab, AgentPause::kPurchase, "click", "click \"Place order\" (e9)", Into(&second));
  EXPECT_NE(a, b);
  EXPECT_EQ(first, false);
  EXPECT_FALSE(second);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("target"), "click \"Place order\" (e9)");
  // The card the user saw named the first action: its Continue runs nothing.
  EXPECT_FALSE(s().Resume(kTab, a, true));
  EXPECT_FALSE(s().Resume(kTab, "", true));
  EXPECT_FALSE(second);
  EXPECT_TRUE(s().Resume(kTab, b, true));
  EXPECT_EQ(second, true);
  EXPECT_FALSE(s().Resume(kTab, b, true));
  EXPECT_NE(s().LogText(id)->find(u"pause click \"Place order\" (e9): continued by you"), std::u16string::npos);
}

// An approval belongs to the name and the app that asked: the rio tool's default "Terminal" from another app is
// another session that asks again, and the same app reconnecting keeps its approval.
TEST_F(CluAgentSessionsTest, ApprovalIsBoundToTheCallersIdentity) {
  // rio relayed for the shell's login process in Terminal.
  const std::string relay =
      AgentCallerIdentity("/System/Applications/Utilities/Terminal.app", "apple:com.apple.login", "4100.7", 1);
  const std::string terminal = s().SessionFor("Terminal", relay);
  std::optional<bool> got;
  s().RequestSpace(terminal, kSpace, "Work", Into(&got));
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), true);
  ASSERT_EQ(got, true);
  const std::string iterm = s().SessionFor("Terminal", "app:/Applications/iTerm.app\ncode:cdhash:ab12");
  const std::string daemon = s().SessionFor("Terminal", "app:\ncode:cdhash:cd34");
  const std::string unknown = s().SessionFor("Terminal", "connection:7");
  EXPECT_NE(iterm, terminal);
  EXPECT_NE(daemon, terminal);
  EXPECT_NE(unknown, terminal);
  EXPECT_FALSE(s().Allowed(iterm, kSpace));
  EXPECT_FALSE(s().Allowed(daemon, kSpace));
  std::optional<bool> other;
  s().RequestSpace(iterm, kSpace, "Work", Into(&other));
  EXPECT_FALSE(other);
  EXPECT_FALSE(s().StateValue().Find("request")->is_none());
  // rio's next one-call connection from the same app: the same session, still allowed, and closing it ends nothing.
  s().Connected(1, "Terminal", relay, /*cli=*/true);
  s().Disconnected(1);
  EXPECT_EQ(s().SessionFor("Terminal", relay), terminal);
  EXPECT_TRUE(s().Allowed(terminal, kSpace));
}

// A caller that never sent initialize is "An agent" on its connection, and its session ends when that closes; an MCP
// client's ends with its last connection; the rio tool's outlives them while it is bound to the process it relays
// for, and ends with its last connection when it isn't (its caller unknown, connection:<n>).
TEST_F(CluAgentSessionsTest, SessionsEndWithTheirLastConnection) {
  s().Connected(1, "An agent", kApp, false);
  const std::string anonymous = s().SessionFor("An agent", kApp);
  s().Disconnected(1);
  EXPECT_FALSE(s().ClientOf(anonymous));

  s().Connected(2, "Claude Code", kApp, false);
  s().Connected(3, "Claude Code", kApp, false);
  s().Connected(4, "Claude Code", "app:/Applications/Other.app", false);
  const std::string mcp = s().SessionFor("Claude Code", kApp);
  s().Disconnected(2);
  EXPECT_TRUE(s().ClientOf(mcp));
  // The same name from another app keeps nothing alive.
  s().Disconnected(3);
  EXPECT_FALSE(s().ClientOf(mcp));
  s().Disconnected(4);

  const std::string bound = AgentCallerIdentity(kApp, "team:Q6L2SF6YDW/claude", "4100.7", 5);
  s().Connected(5, "Terminal", bound, true);
  const std::string cli = s().SessionFor("Terminal", bound);
  s().Disconnected(5);
  EXPECT_TRUE(s().ClientOf(cli));
  s().Disconnected(99);

  const std::string unknown = AgentCallerIdentity(kApp, "", "4100.7", 6);
  ASSERT_EQ(AgentIdentityProcess(unknown), "");
  s().Connected(6, "Terminal", unknown, true);
  const std::string unbound = s().SessionFor("Terminal", unknown);
  s().Disconnected(6);
  EXPECT_FALSE(s().ClientOf(unbound));
  // Two cli connections of one unbound identity: the session lasts until the second closes.
  s().Connected(7, "Terminal", kApp, true);
  s().Connected(8, "Terminal", kApp, true);
  const std::string shared = s().SessionFor("Terminal", kApp);
  s().Disconnected(7);
  EXPECT_TRUE(s().ClientOf(shared));
  s().Disconnected(8);
  EXPECT_FALSE(s().ClientOf(shared));
}

// A session the rio tool relays for a process ends once that process is gone and no
// connection speaks for it; one still connected, or with no bound process, stays.
TEST_F(CluAgentSessionsTest, ARelayedSessionEndsWhenItsProcessExits) {
  const std::string bound = AgentCallerIdentity(kApp, "team:Q6L2SF6YDW/claude", "4100.7", 1);
  const std::string other = AgentCallerIdentity(kApp, "team:Q6L2SF6YDW/claude", "4200.3", 2);
  s().Connected(1, "Claude Code", bound, true);
  const std::string first = s().SessionFor("Claude Code", bound);
  s().Disconnected(1);
  s().Connected(2, "Claude Code", other, true);
  const std::string second = s().SessionFor("Claude Code", other);
  const std::string plain = s().SessionFor("Terminal", kApp);
  std::vector<std::string> asked;
  s().EndExitedCallers([&](std::string_view process) {
    asked.emplace_back(process);
    return false;
  });
  EXPECT_EQ(asked, std::vector<std::string>({"4100.7"}));
  EXPECT_FALSE(s().ClientOf(first));
  EXPECT_TRUE(s().ClientOf(second));
  EXPECT_TRUE(s().ClientOf(plain));
  s().Disconnected(2);
  s().EndExitedCallers([](std::string_view) { return true; });
  EXPECT_TRUE(s().ClientOf(second));
}

TEST_F(CluAgentSessionsTest, EndingRefusesWhatWaitsAndKeepsTheLog) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  std::optional<bool> request, pause;
  s().RequestSpace(id, "00000000-0000-4000-8000-0000000000c2", "Home", Into(&request));
  s().Hold(id, kTab, kSpace);
  s().Pause(id, kTab, AgentPause::kSignIn, "fill", "fill e2", Into(&pause));
  s().Log(id, "click", "e2", "done");
  s().End(id);
  EXPECT_EQ(request, false);
  EXPECT_EQ(pause, false);
  EXPECT_TRUE(s().StateValue().FindDict("holds")->empty());
  std::optional<std::u16string> text = s().LogText(id);
  ASSERT_TRUE(text);
  EXPECT_NE(text->find(u"click e2: done"), std::u16string::npos);
  EXPECT_NE(s().SessionFor("Claude Code", kApp), id);
  s().ClearLog();
  EXPECT_FALSE(s().LogText(id));
}

TEST_F(CluAgentSessionsTest, LogIsCapped) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  for (size_t i = 0; i < kAgentMaxLogEntries + 10; ++i) {
    s().Log(id, "click", "e1", "done");
  }
  EXPECT_EQ(s().StateValue().FindList("sessions")->front().GetDict().FindList("log")->size(), kAgentMaxLogEntries);
}

TEST_F(CluAgentSessionsTest, IconShowsOnTheRequestAndHolds) {
  const std::string icon = "data:image/png;base64,iVBORw0KGgoAAAAN";
  int changes = 0;
  base::CallbackListSubscription watch = s().AddObserver(base::BindRepeating([](int* n) { ++*n; }, &changes));
  const std::string id = s().SessionFor("Claude Code", kApp);
  std::optional<bool> got;
  // Caller 1 asks before its icon lands: no icon, then the icon in place, published once.
  s().RequestSpace(id, kSpace, "Work", Into(&got), 1);
  EXPECT_FALSE(s().StateValue().FindDict("request")->FindString("icon"));
  changes = 0;
  s().SetCallerIcon(1, icon);
  EXPECT_EQ(changes, 1);
  s().SetCallerIcon(1, icon);
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(*s().StateValue().FindDict("request")->FindString("icon"), icon);
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), true);
  s().Hold(id, kTab, kSpace, 1);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), icon);
  // Its connection closing leaves the icon on its rows.
  s().ForgetCaller(1);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), icon);
  // Another client's rows never wear it.
  const std::string other = s().SessionFor("Codex", kApp);
  s().RequestSpace(other, kSpace, "Work", Into(&got), 2);
  EXPECT_FALSE(s().StateValue().FindDict("request")->FindString("icon"));
}

// Each caller of one session wears its own icon, never the first one's (callers of one "Terminal" session share an
// app; two apps' "Terminal" are two sessions, ApprovalIsBoundToTheCallersIdentity).
TEST_F(CluAgentSessionsTest, TwoTerminalsWearTheirOwnIcons) {
  constexpr char kOtherTab[] = "00000000-0000-4000-8000-0000000000b2";
  const std::string vscode = "data:image/png;base64,iVBORw0KGgoAAAAA";
  const std::string terminal = "data:image/png;base64,iVBORw0KGgoAAAAB";
  const std::string id = s().SessionFor("Terminal", kApp);
  std::optional<bool> got;
  constexpr char kHome[] = "00000000-0000-4000-8000-0000000000c2";
  // VS Code's terminal asks first. Refused, that session is refused quietly in Home from then on.
  s().SetCallerIcon(1, vscode);
  s().RequestSpace(id, kHome, "Home", Into(&got), 1);
  EXPECT_EQ(*s().StateValue().FindDict("request")->FindString("icon"), vscode);
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), false);
  // Terminal.app's call under the same name, into another space, shows nothing until its own icon lands.
  s().RequestSpace(id, kSpace, "Work", Into(&got), 2);
  EXPECT_FALSE(s().StateValue().FindDict("request")->FindString("icon"));
  s().SetCallerIcon(2, terminal);
  EXPECT_EQ(*s().StateValue().FindDict("request")->FindString("icon"), terminal);
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), true);
  s().Hold(id, kTab, kSpace, 1);
  s().Hold(id, kOtherTab, kSpace, 2);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), vscode);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kOtherTab)->FindString("icon"), terminal);
  // Terminal.app acts on VS Code's tab: the row wears the app acting on it now.
  s().Hold(id, kTab, kSpace, 2);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), terminal);
  // A peer's icon never stands for the name.
  s().CacheAgentIcon("Terminal", terminal);
  EXPECT_FALSE(s().CachedAgentIcon("Terminal"));
}

// rio opens a connection per command: a held row keeps the icon it wears until the new caller's icon lands.
TEST_F(CluAgentSessionsTest, HeldRowKeepsItsIconWhileTheNewCallerLoads) {
  const std::string finder = "data:image/png;base64,iVBORw0KGgoAAAAA";
  const std::string terminal = "data:image/png;base64,iVBORw0KGgoAAAAB";
  int changes = 0;
  base::CallbackListSubscription watch = s().AddObserver(base::BindRepeating([](int* n) { ++*n; }, &changes));
  const std::string id = s().SessionFor("Terminal", kApp);
  std::optional<bool> got;
  s().SetCallerIcon(1, finder);
  s().RequestSpace(id, kSpace, "Work", Into(&got), 1);
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), true);
  s().Hold(id, kTab, kSpace, 1);
  s().ForgetCaller(1);
  // Caller 2 acts on the tab before its icon lands: nothing changes, nothing publishes.
  changes = 0;
  s().Hold(id, kTab, kSpace, 2);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), finder);
  EXPECT_EQ(changes, 0);
  // Its icon lands: the row wears it, published once.
  s().SetCallerIcon(2, terminal);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), terminal);
  EXPECT_EQ(changes, 1);
  // Caller 3's connection closes before its icon lands; the late icon still reaches the row it holds.
  s().Hold(id, kTab, kSpace, 3);
  s().ForgetCaller(3);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), terminal);
  s().SetCallerIcon(3, finder);
  s().ForgetCaller(3);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), finder);
  // A caller that resolved to no icon takes the row's icon off: its app has none to show.
  s().SetCallerIcon(4, std::string());
  s().Hold(id, kTab, kSpace, 4);
  EXPECT_FALSE(s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"));
}

// A rio call's connection closes while the sheet waits; the row its allowed call holds still wears
// the sheet's icon, and the lent icon goes with the answer.
TEST_F(CluAgentSessionsTest, RowAllowedAfterItsCallerClosedKeepsTheIcon) {
  const std::string icon = "data:image/png;base64,iVBORw0KGgoAAAAN";
  const std::string id = s().SessionFor("Terminal", kApp);
  s().SetCallerIcon(1, icon);
  s().RequestSpace(id, kSpace, "Work",
                   base::BindOnce(
                       [](CluAgentSessions* sessions, const std::string& id,
                          bool allowed) {
                         sessions->Hold(id, kTab, kSpace, 1);
                       },
                       &s(), id),
                   1);
  s().ForgetCaller(1);
  s().Decide(*s().StateValue().FindDict("request")->FindString("id"), true);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), icon);
  // Lent only for the answer: a later hold by the forgotten caller keeps the row's icon, as one with none to give.
  s().Hold(id, kTab, kSpace, 1);
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("icon"), icon);
}

TEST_F(CluAgentSessionsTest, OnlyKnownAgentsCacheByName) {
  const std::string icon = "data:image/png;base64,iVBORw0KGgoAAAAN";
  s().CacheAgentIcon("Claude Code", icon);
  ASSERT_TRUE(s().CachedAgentIcon("Claude Code"));
  EXPECT_EQ(*s().CachedAgentIcon("Claude Code"), icon);
  // Generic and unknown names, and an empty icon, are never cached.
  s().CacheAgentIcon("Terminal", icon);
  s().CacheAgentIcon("An agent", icon);
  s().CacheAgentIcon("Some Agent", icon);
  s().CacheAgentIcon("Codex", std::string());
  EXPECT_FALSE(s().CachedAgentIcon("Terminal"));
  EXPECT_FALSE(s().CachedAgentIcon("An agent"));
  EXPECT_FALSE(s().CachedAgentIcon("Some Agent"));
  EXPECT_FALSE(s().CachedAgentIcon("Codex"));
}

TEST_F(CluAgentSessionsTest, IconsAreCapped) {
  const std::string icon = "data:image/png;base64,iVBORw0KGgoAAAAN";
  for (size_t i = 0; i < kAgentMaxIcons; ++i) {
    s().CacheAgentIcon("claude " + base::NumberToString(i), icon);
  }
  // A live request wearing the oldest name's icon.
  const std::string id = s().SessionFor("claude 0", kApp);
  ASSERT_TRUE(s().CachedAgentIcon("claude 0"));
  s().SetCallerIcon(1, *s().CachedAgentIcon("claude 0"));
  std::optional<bool> got;
  s().RequestSpace(id, kSpace, "Work", Into(&got), 1);
  s().CacheAgentIcon("claude more", icon);
  EXPECT_FALSE(s().CachedAgentIcon("claude 0"));
  EXPECT_TRUE(s().CachedAgentIcon("claude 1"));
  EXPECT_TRUE(s().CachedAgentIcon("claude more"));
  // Dropping the name never takes the icon off its request.
  EXPECT_EQ(*s().StateValue().FindDict("request")->FindString("icon"), icon);
}

// While a pause waits, the tab says so (the controller refuses snapshot and every action on it); an answer, a newer
// session taking the tab or its release ends the wait.
TEST_F(CluAgentSessionsTest, PauseWaitingUntilTheUserAnswers) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  s().Hold(id, kTab, kSpace);
  EXPECT_FALSE(s().PauseWaiting(kTab));
  std::optional<bool> got;
  // The pause takes the id the element was pinned under.
  EXPECT_EQ(s().Pause(id, kTab, AgentPause::kPurchase, "click", "click e4", Into(&got), "pin-1"), "pin-1");
  EXPECT_TRUE(s().PauseWaiting(kTab));
  EXPECT_EQ(*s().StateValue().FindDict("holds")->FindDict(kTab)->FindString("pauseId"), "pin-1");
  EXPECT_TRUE(s().Resume(kTab, "pin-1", false));
  EXPECT_FALSE(s().PauseWaiting(kTab));
  s().Pause(id, kTab, AgentPause::kPurchase, "click", "click e4", Into(&got));
  EXPECT_TRUE(s().PauseWaiting(kTab));
  s().Release(kTab);
  EXPECT_FALSE(s().PauseWaiting(kTab));
}

// Continue, then Stop or the switch going off before the input goes out: the session no longer holds the tab, which
// the controller checks right before it sends the click or key.
TEST_F(CluAgentSessionsTest, StopAfterContinueLetsGoBeforeInput) {
  const std::string id = s().SessionFor("Claude Code", kApp);
  s().Hold(id, kTab, kSpace);
  std::optional<bool> got;
  const std::string pause = s().Pause(id, kTab, AgentPause::kPurchase, "click", "click e4", Into(&got));
  ASSERT_TRUE(s().Resume(kTab, pause, true));
  EXPECT_EQ(got, true);
  EXPECT_TRUE(s().Holds(id, kTab));
  EXPECT_TRUE(s().Stop(kTab));
  EXPECT_FALSE(s().Holds(id, kTab));
  const std::string again = s().SessionFor("Claude Code", kApp);
  s().Hold(again, kTab, kSpace);
  s().EndAll();
  EXPECT_FALSE(s().Holds(again, kTab));
  // Another session taking the tab is not this one holding it.
  const std::string first = s().SessionFor("Claude Code", kApp);
  const std::string second = s().SessionFor("Codex", kApp);
  s().Hold(first, kTab, kSpace);
  s().Hold(second, kTab, kSpace);
  EXPECT_FALSE(s().Holds(first, kTab));
}

// Tab sleep asks whether any session holds a tab: from Hold until Release, Stop, End or the switch going off.
TEST_F(CluAgentSessionsTest, IsHeldWhileAnySessionHoldsTheTab) {
  constexpr char kOtherTab[] = "00000000-0000-4000-8000-0000000000b2";
  EXPECT_FALSE(s().IsHeld(kTab));
  const std::string id = s().SessionFor("Claude Code", kApp);
  s().Hold(id, kTab, kSpace);
  EXPECT_TRUE(s().IsHeld(kTab));
  EXPECT_FALSE(s().IsHeld(kOtherTab));
  s().Release(kTab);
  EXPECT_FALSE(s().IsHeld(kTab));
  s().Hold(id, kTab, kSpace);
  EXPECT_TRUE(s().Stop(kTab));
  EXPECT_FALSE(s().IsHeld(kTab));
  const std::string again = s().SessionFor("Claude Code", kApp);
  s().Hold(again, kTab, kSpace);
  s().End(again);
  EXPECT_FALSE(s().IsHeld(kTab));
  const std::string last = s().SessionFor("Codex", kApp);
  s().Hold(last, kTab, kSpace);
  s().EndAll();
  EXPECT_FALSE(s().IsHeld(kTab));
}

// The sheet says who is asking, and that a program is new when another one was allowed under the same name.
TEST_F(CluAgentSessionsTest, SheetSaysWhoAsksAndWhenItIsNew) {
  const std::string real = s().SessionFor("Claude Code", "app:" + std::string(kApp) + "\ncode:team:Q6/claude", "claude in Terminal");
  std::optional<bool> got;
  s().RequestSpace(real, kSpace, "Work", Into(&got));
  const base::DictValue first = s().StateValue();
  EXPECT_EQ(*first.FindStringByDottedPath("request.from"), "claude in Terminal");
  EXPECT_EQ(first.FindBoolByDottedPath("request.newCaller"), false);
  s().Decide(*first.FindStringByDottedPath("request.id"), true);
  // The same name from /tmp/tool: its own line, marked new.
  const std::string other = s().SessionFor("Claude Code", "app:\ncode:cdhash:ab12", "/tmp/tool");
  s().RequestSpace(other, kSpace, "Work", Into(&got));
  const base::DictValue second = s().StateValue();
  EXPECT_EQ(*second.FindStringByDottedPath("request.from"), "/tmp/tool");
  EXPECT_EQ(second.FindBoolByDottedPath("request.newCaller"), true);
  s().Decide(*second.FindStringByDottedPath("request.id"), false);
  // A denied program never makes the next one new; the allowed one asking for another space isn't new either.
  s().RequestSpace(real, "00000000-0000-4000-8000-0000000000c2", "Home", Into(&got));
  EXPECT_EQ(s().StateValue().FindBoolByDottedPath("request.newCaller"), false);
}

// A python script in Claude ran rio about once a second, and each run of the script asked again. Allow is
// remembered for the agent's name, its program (AgentCallerProgram: its app, executable and code identity) and the
// space until Rio quits, whatever process or connection the program calls from. Don't Allow lasts for the run only.
class CluAgentRememberTest : public CluAgentSessionsTest {
 protected:
  static constexpr char kClaudeApp[] = "/Applications/Claude.app";
  static constexpr char kPython[] = "/Users/me/.pyenv/versions/3.12.12/bin/python3.12";
  static constexpr char kPythonCode[] = "cdhash:f06bae56";

  // One rio command named `client` from process `process` of the program at `exe` signed `code` (a direct connection, as an MCP
  // client's, for no process), a known shell when `shell`: its own connection, its session and a call into `space`.
  // The answer lands in `got`; while the sheet waits it stays empty and the connection stays open until Answer, as rio
  // waits for its answer.
  std::string RioCall(int connection,
                      const std::string& process,
                      std::optional<bool>* got,
                      const std::string& space = kSpace,
                      const std::string& exe = kPython,
                      const std::string& code = kPythonCode,
                      const std::string& client = "Terminal",
                      bool shell = false) {
    const std::string identity = AgentCallerIdentity(kClaudeApp, code, process, connection);
    s().Connected(connection, client, identity, /*cli=*/!process.empty());
    const std::string id = s().SessionFor(client, identity, exe + " in Claude, not verified",
                                          AgentCallerProgram(kClaudeApp, exe, code, process, shell));
    s().RequestSpace(id, space, "example.com", Into(got));
    if (got->has_value()) {
      s().Disconnected(connection);
    } else {
      waiting_.push_back(connection);
    }
    return id;
  }
  const base::DictValue* Request() {
    state_ = s().StateValue();
    return state_.FindDict("request");
  }
  void Answer(bool allow) {
    const base::DictValue* request = Request();
    ASSERT_TRUE(request);
    ASSERT_TRUE(s().Decide(*request->FindString("id"), allow));
    for (int connection : waiting_) {
      s().Disconnected(connection);
    }
    waiting_.clear();
  }

 private:
  base::DictValue state_;
  std::vector<int> waiting_;
};

TEST_F(CluAgentRememberTest, ManyOneCallConnectionsFromOneProgramAskOnce) {
  std::optional<bool> first;
  const std::string run = RioCall(1, "4100.7", &first);
  ASSERT_TRUE(Request());
  EXPECT_FALSE(first);
  Answer(true);
  EXPECT_EQ(first, true);
  // The same script's next commands, each a new rio process and connection: no sheet.
  for (int connection = 2; connection < 40; ++connection) {
    std::optional<bool> got;
    EXPECT_EQ(RioCall(connection, "4100.7", &got), run);
    EXPECT_EQ(got, true);
    EXPECT_FALSE(Request());
  }
  // The script exits, and Claude runs it again: another process of the same program, still no sheet.
  s().EndExitedCallers([](std::string_view) { return false; });
  EXPECT_FALSE(s().ClientOf(run));
  std::optional<bool> again;
  const std::string rerun = RioCall(40, "5200.3", &again);
  EXPECT_NE(rerun, run);
  EXPECT_EQ(again, true);
  EXPECT_FALSE(Request());
  EXPECT_TRUE(s().Allowed(rerun, kSpace));
  // The same program connecting directly, as an MCP client that reconnects: no sheet either.
  std::optional<bool> direct;
  RioCall(41, "", &direct);
  EXPECT_EQ(direct, true);
  // Remembered for that space only.
  std::optional<bool> home;
  RioCall(42, "5200.3", &home, "00000000-0000-4000-8000-0000000000c2");
  EXPECT_FALSE(home);
  ASSERT_TRUE(Request());
  // The same program asking for another space is not "Not the Terminal you allowed before".
  EXPECT_EQ(Request()->FindBool("newCaller"), false);
}

// An Allow given to `rio snapshot` typed in an interactive zsh stays with that zsh. A script another
// zsh runs later (./install.sh), and each python3 script after one was allowed, asks for itself and says it is new.
TEST_F(CluAgentRememberTest, AShellsAllowStaysWithThatShell) {
  constexpr char kZsh[] = "apple:com.apple.zsh";
  std::optional<bool> typed;
  const std::string shell = RioCall(1, "4100.7", &typed, kSpace, "/bin/zsh", kZsh, "Terminal", true);
  ASSERT_TRUE(Request());
  Answer(true);
  EXPECT_EQ(typed, true);
  // The same shell's next command: no sheet.
  std::optional<bool> next;
  EXPECT_EQ(RioCall(2, "4100.7", &next, kSpace, "/bin/zsh", kZsh, "Terminal", true), shell);
  EXPECT_EQ(next, true);
  EXPECT_FALSE(Request());
  // A script file another zsh runs: the same app, executable, code and name, another process.
  std::optional<bool> script;
  RioCall(3, "4377.1", &script, kSpace, "/bin/zsh", kZsh, "Terminal", true);
  EXPECT_FALSE(script);
  ASSERT_TRUE(Request());
  EXPECT_EQ(Request()->FindBool("newCaller"), true);
  Answer(false);
  EXPECT_EQ(script, false);
  // Apple's python3: one script allowed, the next one asks.
  std::optional<bool> first_script, second_script;
  RioCall(4, "5000.1", &first_script, kSpace, "/usr/bin/python3", "apple:com.apple.python3");
  ASSERT_TRUE(Request());
  Answer(true);
  EXPECT_EQ(first_script, true);
  RioCall(5, "5100.1", &second_script, kSpace, "/usr/bin/python3", "apple:com.apple.python3");
  EXPECT_FALSE(second_script);
  ASSERT_TRUE(Request());
  Answer(false);
  // Apple's python3 connecting directly has no process to bind to: it asks each time.
  std::optional<bool> direct;
  RioCall(6, "", &direct, kSpace, "/usr/bin/python3", "apple:com.apple.python3");
  EXPECT_FALSE(direct);
  ASSERT_TRUE(Request());
  Answer(false);
  // The allowed shell is still let in.
  std::optional<bool> still;
  RioCall(7, "4100.7", &still, kSpace, "/bin/zsh", kZsh, "Terminal", true);
  EXPECT_EQ(still, true);
  EXPECT_FALSE(Request());
}

TEST_F(CluAgentRememberTest, ASecondProgramStillAsks) {
  std::optional<bool> python;
  RioCall(1, "4100.7", &python);
  Answer(true);
  ASSERT_EQ(python, true);
  // Another executable, another build of it, or one whose code couldn't be read: each asks, and says it is new.
  std::optional<bool> other_exe;
  RioCall(2, "4300.1", &other_exe, kSpace, "/usr/local/bin/python3.13");
  EXPECT_FALSE(other_exe);
  ASSERT_TRUE(Request());
  EXPECT_EQ(Request()->FindBool("newCaller"), true);
  Answer(false);
  EXPECT_EQ(other_exe, false);
  std::optional<bool> rebuilt;
  RioCall(3, "4400.1", &rebuilt, kSpace, kPython, "cdhash:9a10");
  EXPECT_FALSE(rebuilt);
  ASSERT_TRUE(Request());
  Answer(false);
  std::optional<bool> unknown;
  RioCall(4, "4100.7", &unknown, kSpace, kPython, "");
  EXPECT_FALSE(unknown);
  ASSERT_TRUE(Request());
  Answer(true);
  std::optional<bool> unknown_again;
  RioCall(5, "4100.7", &unknown_again, kSpace, kPython, "");
  EXPECT_FALSE(unknown_again);
  EXPECT_TRUE(Request());
}

// Don't Allow refuses the rest of that run quietly, and the program's next run asks again: a refusal
// by mistake is undone by running the script again, not by turning agent control off or quitting Rio.
TEST_F(CluAgentRememberTest, ARefusalLastsForItsRunOnly) {
  std::optional<bool> first;
  const std::string run = RioCall(1, "4100.7", &first);
  Answer(false);
  ASSERT_EQ(first, false);
  for (int connection = 2; connection < 10; ++connection) {
    std::optional<bool> got;
    EXPECT_EQ(RioCall(connection, "4100.7", &got), run);
    EXPECT_EQ(got, false);
    EXPECT_FALSE(Request());
  }
  // The log says so once, never once per call.
  const std::u16string log = s().LogText(run).value_or(u"");
  EXPECT_NE(log.find(u"attach example.com: not allowed\n"), std::u16string::npos);
  EXPECT_EQ(log.find(u"not allowed"), log.rfind(u"not allowed"));
  // The next run asks again, and Allow lets it in.
  std::optional<bool> rerun_got;
  const std::string rerun = RioCall(10, "5200.3", &rerun_got);
  EXPECT_NE(rerun, run);
  EXPECT_FALSE(rerun_got);
  ASSERT_TRUE(Request());
  Answer(true);
  EXPECT_EQ(rerun_got, true);
  std::optional<bool> later;
  RioCall(11, "6300.1", &later);
  EXPECT_EQ(later, true);
}

// Two agents from one program, as Cline and Copilot both run `rio mcp` in VS Code's extension host: allowing one never
// lets the other in, waiting or later.
TEST_F(CluAgentRememberTest, AnotherAgentFromTheSameProgramStillAsks) {
  std::optional<bool> cline, copilot;
  RioCall(1, "", &cline, kSpace, kPython, kPythonCode, "Cline");
  RioCall(2, "", &copilot, kSpace, kPython, kPythonCode, "Visual Studio Code");
  ASSERT_TRUE(Request());
  ASSERT_EQ(*Request()->FindString("client"), "Cline");
  ASSERT_TRUE(s().Decide(*Request()->FindString("id"), true));
  EXPECT_EQ(cline, true);
  EXPECT_FALSE(copilot);
  ASSERT_TRUE(Request());
  EXPECT_EQ(*Request()->FindString("client"), "Visual Studio Code");
  Answer(false);
  EXPECT_EQ(copilot, false);
  // Cline reconnecting is let in with no sheet; Copilot reconnecting asks again.
  std::optional<bool> cline_again, copilot_again;
  RioCall(3, "", &cline_again, kSpace, kPython, kPythonCode, "Cline");
  EXPECT_EQ(cline_again, true);
  RioCall(4, "", &copilot_again, kSpace, kPython, kPythonCode, "Visual Studio Code");
  EXPECT_FALSE(copilot_again);
  EXPECT_TRUE(Request());
}

// Runs answered together each keep the icon the sheet showed for them, even when their connection closed while the
// sheet waited.
TEST_F(CluAgentRememberTest, EveryRunAnsweredTogetherKeepsItsIcon) {
  constexpr char kOtherTab[] = "00000000-0000-4000-8000-0000000000b2";
  const std::string icon = "data:image/png;base64,cHl0aG9u";
  const std::string program = AgentCallerProgram(kClaudeApp, kPython, kPythonCode, "", false);
  const std::string a =
      s().SessionFor("Terminal", AgentCallerIdentity(kClaudeApp, kPythonCode, "4100.7", 1), "", program);
  const std::string b =
      s().SessionFor("Terminal", AgentCallerIdentity(kClaudeApp, kPythonCode, "5200.3", 2), "", program);
  ASSERT_NE(a, b);
  s().SetCallerIcon(1, icon);
  s().SetCallerIcon(2, icon);
  auto hold = [](const std::string& id, const std::string& tab, int caller) {
    return base::BindOnce(
        [](std::string id, std::string tab, int caller, bool allowed) {
          if (allowed) {
            CluAgentSessions::Get().Hold(id, tab, kSpace, caller);
          }
        },
        id, tab, caller);
  };
  s().RequestSpace(a, kSpace, "example.com", hold(a, kTab, 1), 1);
  s().RequestSpace(b, kSpace, "example.com", hold(b, kOtherTab, 2), 2);
  // Both runs' rio calls were interrupted while the sheet waited.
  s().ForgetCaller(1);
  s().ForgetCaller(2);
  ASSERT_TRUE(Request());
  ASSERT_TRUE(s().Decide(*Request()->FindString("id"), true));
  EXPECT_FALSE(Request());
  const base::DictValue state = s().StateValue();
  ASSERT_TRUE(state.FindDict("holds")->FindDict(kTab));
  ASSERT_TRUE(state.FindDict("holds")->FindDict(kOtherTab));
  EXPECT_EQ(*state.FindDict("holds")->FindDict(kTab)->FindString("icon"), icon);
  EXPECT_EQ(*state.FindDict("holds")->FindDict(kOtherTab)->FindString("icon"), icon);
}

TEST_F(CluAgentRememberTest, OneAnswerReachesEveryRunWaitingOnTheSpace) {
  std::optional<bool> first, second;
  RioCall(1, "4100.7", &first);
  RioCall(2, "5200.3", &second);
  Answer(true);
  EXPECT_EQ(first, true);
  EXPECT_EQ(second, true);
  EXPECT_FALSE(Request());
}

TEST_F(CluAgentRememberTest, StopAsksAgainNextTime) {
  std::optional<bool> first;
  const std::string run = RioCall(1, "4100.7", &first);
  Answer(true);
  s().Hold(run, kTab, kSpace);
  // Another run of the program holds a tab of the space too: Stop takes the space from the program.
  std::optional<bool> rerun_got;
  const std::string rerun = RioCall(2, "5200.3", &rerun_got);
  ASSERT_EQ(rerun_got, true);
  s().Hold(rerun, "00000000-0000-4000-8000-0000000000b2", kSpace);
  EXPECT_TRUE(s().Stop(kTab));
  EXPECT_FALSE(s().Allowed(run, kSpace));
  EXPECT_FALSE(s().Allowed(rerun, kSpace));
  EXPECT_TRUE(s().StateValue().FindDict("holds")->empty());
  std::optional<bool> next;
  RioCall(3, "4100.7", &next);
  EXPECT_FALSE(next);
  EXPECT_TRUE(Request());
}

TEST_F(CluAgentRememberTest, DeletingTheSpaceAsksAgainNextTime) {
  std::optional<bool> first;
  const std::string run = RioCall(1, "4100.7", &first);
  Answer(true);
  std::optional<bool> waiting;
  RioCall(2, "4100.7", &waiting, "00000000-0000-4000-8000-0000000000c2");
  ASSERT_TRUE(Request());
  s().ForgetSpace(kSpace);
  EXPECT_FALSE(s().Allowed(run, kSpace));
  // A request for another space keeps waiting; one for the deleted space is refused.
  EXPECT_FALSE(waiting);
  s().ForgetSpace("00000000-0000-4000-8000-0000000000c2");
  EXPECT_EQ(waiting, false);
  EXPECT_FALSE(Request());
  std::optional<bool> next;
  RioCall(3, "5200.3", &next);
  EXPECT_FALSE(next);
  EXPECT_TRUE(Request());
}

// The switch going off forgets every answer, and so does quitting: a new run of Rio starts with an empty
// CluAgentSessions, as EndAll leaves it, since nothing is written to prefs or disk.
TEST_F(CluAgentRememberTest, TheSwitchOffOrANewRunAsksAgain) {
  std::optional<bool> allowed, refused;
  RioCall(1, "4100.7", &allowed);
  Answer(true);
  RioCall(2, "4300.1", &refused, kSpace, "/usr/local/bin/python3.13");
  Answer(false);
  s().EndAll();
  std::optional<bool> again, refused_again;
  RioCall(3, "4100.7", &again);
  EXPECT_FALSE(again);
  ASSERT_TRUE(Request());
  Answer(true);
  RioCall(4, "4300.1", &refused_again, kSpace, "/usr/local/bin/python3.13");
  EXPECT_FALSE(refused_again);
  EXPECT_TRUE(Request());
}

// Always allow for a verified app.
class CluAgentAlwaysTest : public CluAgentSessionsTest {
 protected:
  static constexpr char kOtherSpace[] = "00000000-0000-4000-8000-0000000000c2";
  static constexpr char kOtherTab[] = "00000000-0000-4000-8000-0000000000b2";
  static constexpr char kTeam[] = "Q6L2SF6YDW";
  static constexpr char kBundle[] = "com.anthropic.claudefordesktop";

  void SetUp() override {
    CluAgentSessionsTest::SetUp();
    s().SetAlwaysChanged(base::BindRepeating([](int* saves) { ++*saves; }, &saves_));
  }
  void TearDown() override {
    s().SetAlwaysChanged(base::RepeatingClosure());
    CluAgentSessionsTest::TearDown();
  }

  static AgentVerifiedApp Claude() { return {kTeam, kBundle, "Claude"}; }

  // A call into `space` from `program`, which runs inside `app`. Each program is its own session.
  std::string Call(const std::string& program,
                   std::optional<bool>* got,
                   const std::optional<AgentVerifiedApp>& app = Claude(),
                   const std::string& space = kSpace) {
    const std::string id = s().SessionFor("Claude Code", "code:" + program, "Claude", program, app);
    s().RequestSpace(id, space, "Work", Into(got));
    return id;
  }
  const base::DictValue* Request() {
    state_ = s().StateValue();
    return state_.FindDict("request");
  }
  std::string RequestId() {
    const base::DictValue* request = Request();
    return request ? *request->FindString("id") : std::string();
  }
  size_t Rows() { return s().StateValue().FindList("alwaysAllowed")->size(); }
  // Claude allowed for good in `space`, by the sheet.
  void AlwaysAllowClaude(const std::string& space = kSpace) {
    std::optional<bool> got;
    Call("first-" + space, &got, Claude(), space);
    ASSERT_TRUE(s().Decide(RequestId(), true, /*always=*/true));
    ASSERT_EQ(got, true);
  }

  int saves_ = 0;

 private:
  base::DictValue state_;
};

TEST_F(CluAgentAlwaysTest, TheSheetOffersItAndItCoversEveryProgramTheAppRuns) {
  std::optional<bool> first;
  Call("claude", &first);
  ASSERT_TRUE(Request());
  EXPECT_EQ(*Request()->FindString("alwaysApp"), "Claude");
  ASSERT_TRUE(s().Decide(RequestId(), true, /*always=*/true));
  EXPECT_EQ(first, true);
  EXPECT_EQ(saves_, 1);
  // A python script Claude Code runs, under another agent name too: no sheet.
  std::optional<bool> script;
  const std::string id = s().SessionFor("Terminal", "code:python", "python in Claude", "python", Claude());
  s().RequestSpace(id, kSpace, "Work", Into(&script));
  EXPECT_EQ(script, true);
  EXPECT_FALSE(Request());
  EXPECT_TRUE(s().Allowed(id, kSpace));
  EXPECT_NE(s().LogText(id).value_or(u"").find(u"attach Work: allowed before"), std::u16string::npos);
  // A program with no readable code still runs inside the app.
  std::optional<bool> unreadable;
  Call("", &unreadable);
  EXPECT_EQ(unreadable, true);
}

TEST_F(CluAgentAlwaysTest, ItIsForThatSpaceAndThatAppOnly) {
  AlwaysAllowClaude();
  std::optional<bool> other_space;
  Call("claude", &other_space, Claude(), kOtherSpace);
  EXPECT_FALSE(other_space);
  EXPECT_TRUE(Request());
  s().ResetForTest();
  AlwaysAllowClaude();
  // The same bundle id from another team is another app, and so is another bundle id from the same team.
  std::optional<bool> other_team, other_bundle;
  Call("fake", &other_team, AgentVerifiedApp{"ABCDE12345", kBundle, "Claude"});
  EXPECT_FALSE(other_team);
  Call("sibling", &other_bundle, AgentVerifiedApp{kTeam, "com.anthropic.other", "Other"});
  EXPECT_FALSE(other_bundle);
}

TEST_F(CluAgentAlwaysTest, TheListRoundTripsAcrossARestart) {
  AlwaysAllowClaude();
  AlwaysAllowClaude(kOtherSpace);
  const std::set<std::string> spaces = {kSpace, kOtherSpace};
  const base::ListValue saved = s().AlwaysValue(spaces);
  ASSERT_EQ(saved.size(), 2u);
  const base::DictValue& row = saved[0].GetDict();
  EXPECT_EQ(*row.FindString("teamId"), kTeam);
  EXPECT_EQ(*row.FindString("bundleId"), kBundle);
  EXPECT_EQ(*row.FindString("name"), "Claude");
  EXPECT_EQ(*row.FindString("spaceId"), kSpace);

  // A new run of Rio.
  s().ResetForTest();
  EXPECT_EQ(Rows(), 0u);
  const int saves = saves_;
  s().LoadAlways(saved, spaces);
  EXPECT_EQ(s().AlwaysValue(spaces), saved);
  // Reading the list is not a change to save.
  EXPECT_EQ(saves_, saves);
  std::optional<bool> got;
  Call("claude", &got);
  EXPECT_EQ(got, true);
  EXPECT_FALSE(Request());
}

TEST_F(CluAgentAlwaysTest, JunkOnDiskIsSkipped) {
  auto row = [&](std::string_view team, std::string_view bundle, std::string_view space) {
    return base::DictValue().Set("teamId", team).Set("bundleId", bundle).Set("name", "Claude").Set("spaceId", space);
  };
  base::ListValue rows;
  rows.Append(42);
  rows.Append("Claude");
  rows.Append(base::DictValue());
  rows.Append(row("not a team", kBundle, kSpace));
  rows.Append(row(kTeam, "/Applications/Claude.app", kSpace));
  rows.Append(row(kTeam, kBundle, "00000000-0000-4000-8000-00000000dead"));
  rows.Append(base::DictValue().Set("teamId", kTeam).Set("bundleId", kBundle).Set("name", "Claude"));
  rows.Append(row(kTeam, kBundle, kSpace));
  s().LoadAlways(rows, {kSpace});
  EXPECT_EQ(Rows(), 1u);
}

TEST_F(CluAgentAlwaysTest, TheListIsCapped) {
  base::ListValue rows;
  std::set<std::string> spaces;
  for (size_t i = 0; i < kAgentMaxAlwaysAllowed + 5; ++i) {
    const std::string space = "space-" + base::NumberToString(i);
    spaces.insert(space);
    rows.Append(base::DictValue()
                    .Set("teamId", kTeam)
                    .Set("bundleId", kBundle)
                    .Set("name", "Claude")
                    .Set("spaceId", space));
  }
  s().LoadAlways(rows, spaces);
  EXPECT_EQ(Rows(), kAgentMaxAlwaysAllowed);
}

TEST_F(CluAgentAlwaysTest, AnUnverifiedAppNeverGetsItAndKeepsThePerRunRules) {
  std::optional<bool> got;
  const std::string id = Call("python", &got, std::nullopt);
  ASSERT_TRUE(Request());
  EXPECT_FALSE(Request()->FindString("alwaysApp"));
  // Whatever the page sends: nothing is answered and nothing is remembered.
  const std::string request = RequestId();
  EXPECT_FALSE(s().Decide(request, true, /*always=*/true));
  EXPECT_FALSE(got);
  EXPECT_EQ(RequestId(), request);
  EXPECT_EQ(Rows(), 0u);
  EXPECT_EQ(saves_, 0);
  // Allow lasts for the program until Rio quits, as before.
  EXPECT_TRUE(s().Decide(request, true));
  EXPECT_EQ(got, true);
  EXPECT_EQ(Rows(), 0u);
  s().End(id);
  std::optional<bool> rerun;
  Call("python", &rerun, std::nullopt);
  EXPECT_EQ(rerun, true);
  s().ResetForTest();
  std::optional<bool> restarted;
  Call("python", &restarted, std::nullopt);
  EXPECT_FALSE(restarted);
  EXPECT_TRUE(Request());
}

TEST_F(CluAgentAlwaysTest, AlwaysNeedsAllow) {
  std::optional<bool> got;
  Call("claude", &got);
  EXPECT_FALSE(s().Decide(RequestId(), false, /*always=*/true));
  EXPECT_FALSE(got);
  EXPECT_TRUE(Request());
  EXPECT_EQ(Rows(), 0u);
}

TEST_F(CluAgentAlwaysTest, PlainAllowAddsNothingToTheList) {
  std::optional<bool> got;
  Call("claude", &got);
  ASSERT_TRUE(s().Decide(RequestId(), true));
  EXPECT_EQ(got, true);
  EXPECT_EQ(Rows(), 0u);
  EXPECT_EQ(saves_, 0);
  std::optional<bool> other;
  Call("python", &other);
  EXPECT_FALSE(other);
  EXPECT_TRUE(Request());
}

TEST_F(CluAgentAlwaysTest, OneAnswerReachesEveryProgramOfTheAppWaiting) {
  std::optional<bool> claude, python, stranger;
  Call("claude", &claude);
  Call("python", &python);
  Call("stranger", &stranger, std::nullopt);
  ASSERT_TRUE(s().Decide(RequestId(), true, /*always=*/true));
  EXPECT_EQ(claude, true);
  EXPECT_EQ(python, true);
  EXPECT_FALSE(stranger);
  EXPECT_TRUE(Request());
}

TEST_F(CluAgentAlwaysTest, RemovingItEndsIt) {
  AlwaysAllowClaude();
  std::optional<bool> got, paused;
  const std::string id = Call("python", &got);
  ASSERT_EQ(got, true);
  s().Hold(id, kTab, kSpace);
  s().Hold(id, kOtherTab, kOtherSpace);
  s().Pause(id, kTab, AgentPause::kPurchase, "click", "Buy", Into(&paused));
  const int saves = saves_;

  EXPECT_FALSE(s().RemoveAlways(kTeam, "com.other.app", kSpace));
  EXPECT_FALSE(s().RemoveAlways(kTeam, kBundle, kOtherSpace));
  EXPECT_EQ(saves_, saves);
  EXPECT_TRUE(s().RemoveAlways(kTeam, kBundle, kSpace));
  EXPECT_EQ(saves_, saves + 1);
  EXPECT_EQ(Rows(), 0u);
  EXPECT_FALSE(s().Allowed(id, kSpace));
  EXPECT_FALSE(s().Holds(id, kTab));
  EXPECT_EQ(paused, false);
  // Its tab in another space is not this row's business.
  EXPECT_TRUE(s().Holds(id, kOtherTab));
  // Every program asks again, the one that was already in too.
  std::optional<bool> again;
  s().RequestSpace(id, kSpace, "Work", Into(&again));
  EXPECT_FALSE(again);
  EXPECT_TRUE(Request());
}

TEST_F(CluAgentAlwaysTest, RemovingItAlsoEndsAPlainAllowFromThatApp) {
  std::optional<bool> plain;
  const std::string id = Call("python", &plain);
  ASSERT_TRUE(s().Decide(RequestId(), true));
  AlwaysAllowClaude();
  ASSERT_TRUE(s().RemoveAlways(kTeam, kBundle, kSpace));
  EXPECT_FALSE(s().Allowed(id, kSpace));
  std::optional<bool> rerun;
  Call("python", &rerun);
  EXPECT_FALSE(rerun);
}

TEST_F(CluAgentAlwaysTest, DeletingTheSpaceEndsIt) {
  AlwaysAllowClaude();
  AlwaysAllowClaude(kOtherSpace);
  const int saves = saves_;
  s().ForgetSpace(kSpace);
  EXPECT_EQ(saves_, saves + 1);
  EXPECT_EQ(Rows(), 1u);
  EXPECT_EQ(*s().AlwaysValue({kOtherSpace})[0].GetDict().FindString("spaceId"), kOtherSpace);
  // A space with no row saves nothing.
  s().ForgetSpace("00000000-0000-4000-8000-0000000000c3");
  EXPECT_EQ(saves_, saves + 1);
}

TEST_F(CluAgentAlwaysTest, TheSwitchOffBlocksAgentsButKeepsTheList) {
  AlwaysAllowClaude();
  std::optional<bool> got;
  const std::string id = Call("python", &got);
  const int saves = saves_;
  s().EndAll();
  EXPECT_FALSE(s().Allowed(id, kSpace));
  EXPECT_EQ(Rows(), 1u);
  EXPECT_EQ(saves_, saves);
  // The switch back on: no sheet.
  std::optional<bool> again;
  Call("python", &again);
  EXPECT_EQ(again, true);
  EXPECT_FALSE(Request());
}

TEST_F(CluAgentAlwaysTest, StopStopsTheAppUntilItIsAlwaysAllowedAgain) {
  AlwaysAllowClaude();
  std::optional<bool> a, b;
  const std::string held = Call("claude", &a);
  const std::string other = Call("python", &b);
  s().Hold(held, kTab, kSpace);
  s().Hold(other, kOtherTab, kSpace);
  ASSERT_TRUE(s().Stop(kTab));
  // The list keeps it, and every program of the app lets go of the space.
  EXPECT_EQ(Rows(), 1u);
  EXPECT_FALSE(s().Allowed(held, kSpace));
  EXPECT_FALSE(s().Allowed(other, kSpace));
  EXPECT_FALSE(s().Holds(other, kOtherTab));
  // Its next call asks, and a plain Allow covers that program alone.
  std::optional<bool> next;
  Call("claude", &next);
  EXPECT_FALSE(next);
  ASSERT_TRUE(Request());
  EXPECT_EQ(*Request()->FindString("alwaysApp"), "Claude");
  ASSERT_TRUE(s().Decide(RequestId(), true));
  EXPECT_EQ(next, true);
  std::optional<bool> script;
  Call("python", &script);
  EXPECT_FALSE(script);
  // Always allow again lifts it for every program.
  ASSERT_TRUE(s().Decide(RequestId(), true, /*always=*/true));
  EXPECT_EQ(script, true);
  std::optional<bool> later;
  Call("node", &later);
  EXPECT_EQ(later, true);
}

TEST_F(CluAgentAlwaysTest, AWindowSeesItsOwnSpacesRowsOnly) {
  AlwaysAllowClaude();
  AlwaysAllowClaude(kOtherSpace);
  const base::DictValue state = s().StateValue({kOtherSpace}, {});
  const base::ListValue* rows = state.FindList("alwaysAllowed");
  ASSERT_TRUE(rows);
  ASSERT_EQ(rows->size(), 1u);
  EXPECT_EQ(*(*rows)[0].GetDict().FindString("spaceId"), kOtherSpace);
  EXPECT_TRUE(CluAgentSessions::DefaultStateValue().FindList("alwaysAllowed")->empty());
}

// Reading history is asked for by itself: neither a space's Allow nor Always allow covers it, and Stop takes it back.
TEST_F(CluAgentSessionsTest, HistoryIsAskedForSeparately) {
  const AgentVerifiedApp app{"ABCDE12345", "com.example.agent", "Agent"};
  const std::string id = s().SessionFor("Claude Code", kApp, "Agent", "program", app);
  std::optional<bool> space, history;
  s().RequestSpace(id, kSpace, "Work", Into(&space));
  EXPECT_EQ(*s().StateValue().FindStringByDottedPath("request.kind"), "space");
  ASSERT_TRUE(s().Decide(*s().StateValue().FindStringByDottedPath("request.id"), true, /*always=*/true));
  EXPECT_EQ(space, true);
  s().RequestSpace(id, AgentHistorySpace(kSpace), "Work", Into(&history));
  EXPECT_FALSE(history);
  // The windows of the space's profile show it, as they show a space's request.
  const base::DictValue state = s().StateValue({kSpace}, {kSpace});
  const base::DictValue* request = state.FindDict("request");
  ASSERT_TRUE(request);
  EXPECT_EQ(*request->FindString("kind"), "history");
  EXPECT_EQ(*request->FindString("spaceId"), kSpace);
  EXPECT_FALSE(request->FindString("alwaysApp"));
  const std::string request_id = *request->FindString("id");
  EXPECT_FALSE(s().Decide(request_id, true, /*always=*/true));
  EXPECT_FALSE(history);
  ASSERT_TRUE(s().Decide(request_id, true));
  EXPECT_EQ(history, true);
  EXPECT_TRUE(s().Allowed(id, AgentHistorySpace(kSpace)));
  s().Hold(id, kTab, kSpace);
  ASSERT_TRUE(s().Stop(kTab));
  EXPECT_FALSE(s().Allowed(id, AgentHistorySpace(kSpace)));
  EXPECT_FALSE(s().Allowed(id, kSpace));
}

TEST_F(CluAgentSessionsTest, StopOnTheCardTakesEverySpaceBack) {
  constexpr char kSecond[] = "00000000-0000-4000-8000-0000000000c2";
  const std::string id = s().SessionFor("Codex", kApp);
  std::optional<bool> got, waits, paused;
  for (const char* space : {kSpace, kSecond}) {
    s().RequestSpace(id, space, "Work", Into(&got));
    s().Decide(*s().StateValue().FindStringByDottedPath("request.id"), true);
  }
  s().Hold(id, kTab, kSpace);
  s().Pause(id, kTab, AgentPause::kPurchase, "click", "e2", Into(&paused));
  s().RequestSpace(id, "third", "Home", Into(&waits));
  EXPECT_GT(s().SetWorking(id, kTab, "Clicking"), 0);
  const int stops = s().StopsOf(id);
  ASSERT_TRUE(s().StopSession(id));
  // What ran several calls for it sees that it was stopped.
  EXPECT_GT(s().StopsOf(id), stops);
  EXPECT_EQ(waits, false);
  EXPECT_EQ(paused, false);
  EXPECT_FALSE(s().Allowed(id, kSpace));
  EXPECT_FALSE(s().Allowed(id, kSecond));
  EXPECT_FALSE(s().IsHeld(kTab));
  EXPECT_TRUE(s().StateValue().FindList("working")->empty());
  EXPECT_FALSE(s().StopSession("junk"));
}

TEST_F(CluAgentSessionsTest, ASpaceClosedToAgentsEndsWhatTheyDoThere) {
  const std::string id = s().SessionFor("Codex", kApp);
  std::optional<bool> got, waits, paused;
  s().RequestSpace(id, kSpace, "Work", Into(&got));
  s().Decide(*s().StateValue().FindStringByDottedPath("request.id"), true);
  EXPECT_EQ(*s().StateValue().FindList("sessions")->front().GetDict().FindList("spaces"), base::ListValue().Append(kSpace));
  s().Hold(id, kTab, kSpace);
  s().Pause(id, kTab, AgentPause::kPurchase, "click", "e2", Into(&paused));
  s().RequestSpace(id, AgentHistorySpace(kSpace), "Work", Into(&waits));
  s().CloseSpace(kSpace);
  EXPECT_EQ(waits, false);
  EXPECT_EQ(paused, false);
  EXPECT_FALSE(s().Allowed(id, kSpace));
  EXPECT_FALSE(s().IsHeld(kTab));
  EXPECT_TRUE(s().StateValue().FindList("sessions")->front().GetDict().FindList("spaces")->empty());
}

TEST_F(CluAgentSessionsTest, WorkingSaysWhatTheAgentDoesNow) {
  const std::string id = s().SessionFor("Codex", kApp);
  std::optional<bool> got;
  s().RequestSpace(id, kSpace, "Work", Into(&got));
  s().Decide(*s().StateValue().FindStringByDottedPath("request.id"), true);
  s().Hold(id, kTab, kSpace);
  const int first = s().SetWorking(id, kTab, "Reading");
  const int second = s().SetWorking(id, kTab, "Clicking");
  // The first call's end leaves the newer one's words.
  s().ClearWorking(id, first);
  const base::DictValue state = s().StateValue({kSpace}, {});
  ASSERT_EQ(state.FindList("working")->size(), 1u);
  const base::DictValue& row = (*state.FindList("working"))[0].GetDict();
  EXPECT_EQ(*row.FindString("sessionId"), id);
  EXPECT_EQ(*row.FindString("tabId"), kTab);
  EXPECT_EQ(*row.FindString("text"), "Clicking");
  EXPECT_EQ(row.FindBool("paused"), false);
  // Another profile's window doesn't see it.
  EXPECT_TRUE(s().StateValue({"other"}, {}).FindList("working")->empty());
  s().ClearWorking(id, second);
  EXPECT_TRUE(s().StateValue().FindList("working")->empty());
  EXPECT_EQ(s().SetWorking("junk", kTab, "Reading"), 0);
}

}  // namespace
}  // namespace clu
