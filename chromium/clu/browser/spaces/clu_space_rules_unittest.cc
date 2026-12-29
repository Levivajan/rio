// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/spaces/clu_space_rules.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/strings/string_util.h"
#include "testing/gtest/include/gtest/gtest.h"

// The cases of src/shared/spaces.test.ts and the switch, reorder and swipe rules of src/main/spaces.
namespace clu {
namespace {

std::string Repeat(const std::string& part, int times) {
  std::string out;
  for (int i = 0; i < times; ++i) {
    out += part;
  }
  return out;
}

TEST(CluSpaceRulesTest, NormalizeNameStripsControlsAndCollapsesWhiteSpace) {
  EXPECT_EQ(NormalizeName(std::string("Wo\0rk\x07", 6)), "Work");
  EXPECT_EQ(NormalizeName("  Side\t\n  project \r\n"), "Side project");
  EXPECT_EQ(NormalizeName(std::string("a \0 b", 5)), "a b");
  EXPECT_EQ(NormalizeName("‮" "evilName"), "evilName");
  EXPECT_EQ(NormalizeName("C1\xC2\x85\xC2\x9F" "chars"), "C1chars");
}

TEST(CluSpaceRulesTest, NormalizeNameRefusesEmptyAndJunk) {
  EXPECT_EQ(NormalizeName(""), std::nullopt);
  EXPECT_EQ(NormalizeName("   \t\n "), std::nullopt);
  EXPECT_EQ(NormalizeName(std::string("\0\x01\x1f", 3)), std::nullopt);
  // Invalid UTF-8 reads as nothing.
  EXPECT_EQ(NormalizeName("\xff\xfe"), std::nullopt);
}

TEST(CluSpaceRulesTest, NormalizeNameCutsAt60Graphemes) {
  EXPECT_EQ(NormalizeName(std::string(10000, 'x')), std::string(60, 'x'));
  EXPECT_EQ(NormalizeName(std::string(59, 'a') + " b"), std::string(59, 'a'));
}

TEST(CluSpaceRulesTest, NormalizeNameNeverSplitsAnEmoji) {
  const std::string family = "\U0001F469‍\U0001F469‍\U0001F467‍\U0001F466";
  // 11 UTF-16 units each: the 240-unit cap stops at 21 whole families, below the 60-grapheme cap.
  EXPECT_EQ(NormalizeName(Repeat(family, 100)), Repeat(family, 21));
  const std::string flag = "\U0001F1E6\U0001F1F2";
  EXPECT_EQ(NormalizeName(Repeat(flag, 70)), Repeat(flag, 60));
  EXPECT_EQ(NormalizeName("Work \U0001F4BC"), "Work \U0001F4BC");
}

TEST(CluSpaceRulesTest, ParseEmojiAcceptsOneEmoji) {
  EXPECT_EQ(ParseEmoji("\U0001F4BC"), "\U0001F4BC");
  EXPECT_EQ(ParseEmoji("\U0001F469‍\U0001F4BB"), "\U0001F469‍\U0001F4BB");
  EXPECT_EQ(ParseEmoji("\U0001F1E6\U0001F1F2"), "\U0001F1E6\U0001F1F2");
  EXPECT_EQ(ParseEmoji("\U0001F44D\U0001F3FD"), "\U0001F44D\U0001F3FD");
  EXPECT_EQ(ParseEmoji("❤️"), "❤️");
  EXPECT_EQ(ParseEmoji(" \U0001F680 "), "\U0001F680");
}

TEST(CluSpaceRulesTest, ParseEmojiRefusesTextMarkupAndSeveralEmoji) {
  for (const char* junk :
       {"ab", "a", "<script>", "", "   ", "\U0001F4BC\U0001F680",
        "\U0001F1E6\U0001F1F2\U0001F1E6\U0001F1F2", "\U0001F1E6",
        "\U0001F4BC" "a", "1", "\xff"}) {
    EXPECT_EQ(ParseEmoji(junk), std::nullopt) << junk;
  }
  EXPECT_EQ(ParseEmoji(Repeat("\U0001F469‍\U0001F4BB", 3)), std::nullopt);
}

TEST(CluSpaceRulesTest, ColorsAndDefaultNames) {
  EXPECT_TRUE(IsSpaceColor("teal"));
  EXPECT_FALSE(IsSpaceColor("chartreuse"));
  EXPECT_FALSE(IsSpaceColor(""));
  EXPECT_EQ(SpaceColorHex("blue"), "#3b82f6");
  EXPECT_EQ(SpaceColorHex("junk"), "#64748b");
  EXPECT_EQ(NextDefaultName("Space", 2, {"Home"}), "Space 2");
  EXPECT_EQ(NextDefaultName("Space", 2, {"Home", "Space 2", "Space 3"}),
            "Space 4");
  EXPECT_EQ(NextDefaultName("Profile", -3, {}), "Profile 1");
}

TEST(CluSpaceRulesTest, SymbolsMatchTheContractList) {
  EXPECT_TRUE(IsSpaceSymbol("planet"));
  EXPECT_TRUE(IsSpaceSymbol("cup"));
  EXPECT_FALSE(IsSpaceSymbol("Planet"));
  EXPECT_FALSE(IsSpaceSymbol("planet.fill"));
  EXPECT_FALSE(IsSpaceSymbol(""));
  EXPECT_EQ(SpaceSymbolAt(0), "planet");
  EXPECT_EQ(SpaceSymbolAt(kSpaceSymbolCount - 1), "cup");
  EXPECT_EQ(SpaceSymbolAt(kSpaceSymbolCount), std::nullopt);
}

TEST(CluSpaceRulesTest, ClosestSpaceSymbolReadsDottedNames) {
  EXPECT_EQ(ClosestSpaceSymbol("planet"), "planet");
  EXPECT_EQ(ClosestSpaceSymbol("globe.americas.fill"), "globe");
  EXPECT_EQ(ClosestSpaceSymbol("cup.and.saucer.fill"), "cup");
  EXPECT_EQ(ClosestSpaceSymbol("square.and.pencil"), "pencil");
  EXPECT_EQ(ClosestSpaceSymbol("testtube.2"), "flask");
  EXPECT_EQ(ClosestSpaceSymbol("gamecontroller.fill"), "gamepad");
  EXPECT_EQ(ClosestSpaceSymbol("Briefcase.Fill"), "briefcase");
  // A name Rio has no glyph for still gets one.
  EXPECT_EQ(ClosestSpaceSymbol("person.crop.circle"), "star");
  EXPECT_EQ(ClosestSpaceSymbol(""), std::nullopt);
  EXPECT_EQ(ClosestSpaceSymbol("\xF0\x9F\xAA\x90"), std::nullopt);
  EXPECT_EQ(ClosestSpaceSymbol(std::string(65, 'a')), std::nullopt);
}

TEST(CluSpaceRulesTest, DeleteSpaceTextCountsWithPlurals) {
  const DeleteSpaceText text = MakeDeleteSpaceText("Work", 2, 3);
  EXPECT_EQ(text.title, "Delete your “Work” Space?");
  EXPECT_EQ(text.body,
            "Its 2 pinned tabs close and its 3 Today tabs move to Archive.");
  EXPECT_EQ(MakeDeleteSpaceText("Work", 1, 0).body, "Its 1 pinned tab closes.");
  EXPECT_EQ(MakeDeleteSpaceText("Work", 0, 1).body,
            "Its 1 Today tab moves to Archive.");
  EXPECT_EQ(MakeDeleteSpaceText("Work", 0, 0).body, "This space has no tabs.");
  EXPECT_EQ(MakeDeleteSpaceText("Work", -1, -4).body,
            "This space has no tabs.");
}

TEST(CluSpaceRulesTest, PickSpaceTargetOrder) {
  auto all = [](std::string_view) { return true; };
  // T3 unit: last active, then the first Today tab, then the first pinned tab, then none.
  EXPECT_EQ(PickSpaceTarget("t2", {"t1", "t2"}, {"p1"}, all), "t2");
  EXPECT_EQ(PickSpaceTarget("", {"t1", "t2"}, {"p1"}, all), "t1");
  EXPECT_EQ(PickSpaceTarget("", {}, {"p1", "p2"}, all), "p1");
  EXPECT_EQ(PickSpaceTarget("", {}, {}, all), std::nullopt);
  // A row another window shows is skipped.
  EXPECT_EQ(PickSpaceTarget("t2", {"t1", "t2"}, {"p1"},
                            [](std::string_view id) { return id != "t2"; }),
            "t1");
}

TEST(CluSpaceRulesTest, PagesToWakeAreTheShownPagesThatSleep) {
  using Ids = std::vector<std::string>;
  const std::set<std::string> discarded = {"t1", "t3", "t4"};
  auto asleep = [&](std::string_view id) {
    return discarded.contains(std::string(id));
  };
  // The space's page wakes as the space lands; its other sleeping rows stay asleep.
  EXPECT_EQ(PagesToWake("t1", {}, asleep), Ids({"t1"}));
  EXPECT_EQ(PagesToWake("t2", {}, asleep), Ids());
  // A split's sleeping panes wake with it, the shown row first, each once.
  EXPECT_EQ(PagesToWake("t1", {"t3", "t1", "t2", "t3"}, asleep),
            Ids({"t1", "t3"}));
  EXPECT_EQ(PagesToWake("t2", {"t2", "t4"}, asleep), Ids({"t4"}));
  // No shown row (the empty state) wakes nothing, and an empty id is no row.
  EXPECT_EQ(PagesToWake("", {"t1"}, asleep), Ids());
  EXPECT_EQ(PagesToWake("t2", {""}, [](std::string_view) { return true; }),
            Ids({"t2"}));
}

TEST(CluSpaceRulesTest, ResolveSwitchHasNoWrapAndIgnoresPastTheEnd) {
  const std::vector<std::string> order = {"a", "b", "c"};
  EXPECT_EQ(ResolveSwitch(order, "a", {.index = 2}), "c");
  // Ctrl+9 with 3 spaces does nothing.
  EXPECT_EQ(ResolveSwitch(order, "a", {.index = 8}), std::nullopt);
  // Cmd+Option+Left from space 1 does nothing; Right goes to space 2.
  EXPECT_EQ(ResolveSwitch(order, "a", {.step = -1}), std::nullopt);
  EXPECT_EQ(ResolveSwitch(order, "a", {.step = 1}), "b");
  EXPECT_EQ(ResolveSwitch(order, "c", {.step = 1}), std::nullopt);
  EXPECT_EQ(ResolveSwitch(order, "b", {.space_id = std::string("b")}),
            std::nullopt);
  EXPECT_EQ(ResolveSwitch(order, "b", {.space_id = std::string("zzz")}),
            std::nullopt);
  // A window on a space that is gone steps to the first.
  EXPECT_EQ(ResolveSwitch(order, "gone", {.step = 1}), "a");
}

TEST(CluSpaceRulesTest, ReorderClampsAndKeepsEveryId) {
  const std::vector<std::string> order = {"a", "b", "c"};
  EXPECT_EQ(ReorderSpaces(order, "c", -5),
            (std::vector<std::string>{"c", "a", "b"}));
  EXPECT_EQ(ReorderSpaces(order, "a", 999),
            (std::vector<std::string>{"b", "c", "a"}));
  EXPECT_EQ(ReorderSpaces(order, "b", 1), std::nullopt);
  EXPECT_EQ(ReorderSpaces(order, "x", 0), std::nullopt);
}

TEST(CluSpaceRulesTest, FallbackIsThePreviousSpaceElseTheNext) {
  const std::vector<std::string> order = {"a", "b", "c"};
  EXPECT_EQ(FallbackSpace(order, "b"), "a");
  EXPECT_EQ(FallbackSpace(order, "a"), "b");
  EXPECT_EQ(FallbackSpace({"a"}, "a"), std::nullopt);
}

TEST(CluSpaceRulesTest, SwipeFractionAndTarget) {
  const std::vector<std::string> order = {"a", "b", "c"};
  SwipeState s = ComputeSwipe(120, 240, order, "b");
  EXPECT_DOUBLE_EQ(s.fraction, 0.5);
  EXPECT_EQ(s.target_space_id, "c");
  s = ComputeSwipe(-480, 240, order, "b");
  EXPECT_DOUBLE_EQ(s.fraction, -1);
  EXPECT_EQ(s.target_space_id, "a");
  // Past the last space there is no target; a zero-width sidebar never divides by zero.
  EXPECT_EQ(ComputeSwipe(50, 240, order, "c").target_space_id, std::nullopt);
  EXPECT_DOUBLE_EQ(ComputeSwipe(5, 0, order, "a").fraction, 1);
  EXPECT_EQ(ComputeSwipe(0, 240, order, "a").target_space_id, std::nullopt);
}

// The strip showed "b" from "a", but Ctrl+2 landed on "b" (or a drag on "c") before the swipe's end: the swipe still
// goes to "b", never one step on from wherever the window is.
TEST(CluSpaceRulesTest, SwipeEndGoesToTheSpaceTheStripShowed) {
  const std::vector<std::string> order = {"a", "b", "c"};
  std::optional<SwitchTarget> end = SwipeEndTarget("b", 120);
  ASSERT_TRUE(end);
  EXPECT_EQ(ResolveSwitch(order, "a", *end), "b");
  EXPECT_EQ(ResolveSwitch(order, "b", *end), std::nullopt);
  EXPECT_EQ(ResolveSwitch(order, "c", *end), "b");
  // The space is gone: nothing switches.
  EXPECT_EQ(ResolveSwitch({"a", "c"}, "a", *end), std::nullopt);
  // No space named: one step toward the direction.
  end = SwipeEndTarget(std::nullopt, -3);
  ASSERT_TRUE(end);
  EXPECT_EQ(ResolveSwitch(order, "b", *end), "a");
  EXPECT_FALSE(SwipeEndTarget(std::nullopt, 0));
}

// A full-screen window that two other profiles' space windows joined quits as one window and comes back as one
// full-screen window, never one regular window per space.
TEST(CluSpaceRulesTest, PlanQuitSessionKeepsOneFullScreenWindowPerGroup) {
  const QuitSession session = PlanQuitSession(
      {"Default", "Profile 1", "Profile 2"},
      {{.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true},
       {.profile = "Profile 1", .group_id = "g", .full_screen = true},
       {.profile = "Profile 2", .group_id = "g", .hidden = true}});
  EXPECT_EQ(session.profiles, std::vector<std::string>{"Profile 1"});
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{{.profile = "Profile 1"}}));
  // The dropped profiles restore nothing, so none of their windows needs closing.
  EXPECT_TRUE(session.hidden_windows.empty());
}

TEST(CluSpaceRulesTest, PlanQuitSessionKeepsWindowsOfTheirOwn) {
  // Two groups each show a window; a regular window restores as a regular window.
  const QuitSession session = PlanQuitSession(
      {"Default", "Profile 1"},
      {{.profile = "Default", .group_id = "a"},
       {.profile = "Profile 1", .group_id = "b", .full_screen = true}});
  EXPECT_EQ(session.profiles,
            (std::vector<std::string>{"Default", "Profile 1"}));
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{{.profile = "Profile 1"}}));
}

// The window that was in full screen comes back in full screen, not the first window of its
// profile session restore brings back.
TEST(CluSpaceRulesTest, PlanQuitSessionNamesTheFullScreenWindow) {
  const QuitSession session = PlanQuitSession(
      {"Default"},
      {{.profile = "Default", .group_id = "a", .ordinal = 0},
       {.profile = "Default", .group_id = "b", .full_screen = true,
        .ordinal = 1}});
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{
                {.profile = "Default", .ordinal = 1}}));
}

// Every full-screen window with a restore place comes back in full screen, two in one profile
// too, one entry per window; one with no place is skipped.
TEST(CluSpaceRulesTest,
     PlanQuitSessionRestoresEveryFullScreenWindowWithAPlace) {
  const QuitSession session = PlanQuitSession(
      {"Default", "Profile 1", "Profile 2"},
      {{.profile = "Default", .group_id = "a", .full_screen = true,
        .ordinal = 0},
       {.profile = "Default", .group_id = "b", .full_screen = true,
        .ordinal = 1},
       {.profile = "Profile 1", .group_id = "c", .full_screen = true,
        .ordinal = -1},
       {.profile = "Profile 2", .group_id = "d", .ordinal = 0},
       {.profile = "Profile 2", .group_id = "e", .full_screen = true,
        .ordinal = 1}});
  EXPECT_EQ(
      session.full_screen_windows,
      (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 0},
                                     {.profile = "Default", .ordinal = 1},
                                     {.profile = "Profile 2", .ordinal = 1}}));
}

// Default W1 and W2, each in a full screen of its own on its own macOS space. Both come back in full
// screen, and nothing closes at launch.
TEST(CluSpaceRulesTest,
     PlanQuitSessionRestoresTwoFullScreenWindowsOfOneProfile) {
  const QuitSession session =
      PlanQuitSession({"Default"}, {{.profile = "Default",
                                     .group_id = "a",
                                     .full_screen = true,
                                     .ordinal = 0},
                                    {.profile = "Default",
                                     .group_id = "b",
                                     .full_screen = true,
                                     .ordinal = 1}});
  EXPECT_EQ(session.profiles, std::vector<std::string>{"Default"});
  EXPECT_EQ(
      session.full_screen_windows,
      (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 0},
                                     {.profile = "Default", .ordinal = 1}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_TRUE(session.joined_windows.empty());
}

TEST(CluSpaceRulesTest, PlanQuitSessionNeverLosesAProfileItStillShows) {
  // Profile 1 hides in group a but shows its own window in group b; a hidden window of a group nobody shows (a quit
  // mid-switch) and profiles with no Clu window stay too.
  const QuitSession session = PlanQuitSession(
      {"Default", "Profile 1", "Profile 2", "Profile 3"},
      {{.profile = "Default", .group_id = "a"},
       {.profile = "Profile 1", .group_id = "a", .hidden = true},
       {.profile = "Profile 1", .group_id = "b"},
       {.profile = "Profile 2", .group_id = "c", .hidden = true}});
  EXPECT_EQ(session.profiles,
            (std::vector<std::string>{"Default", "Profile 1", "Profile 2",
                                      "Profile 3"}));
  EXPECT_TRUE(session.full_screen_windows.empty());
}

// A profile that shows one window and hides another (switched to a space of another profile) stays,
// so session restore brings back both; the hidden one is named, by its place, to close as it comes back.
TEST(CluSpaceRulesTest, PlanQuitSessionNamesTheHiddenWindowsOfAKeptProfile) {
  // W1 (Default) hid for W2 (Work) in group g1; W3 (Work) hid for W4 (Default) in group g2.
  const QuitSession session = PlanQuitSession(
      {"Default", "Work"},
      {{.profile = "Default", .group_id = "g1", .hidden = true, .ordinal = 0},
       {.profile = "Work", .group_id = "g1", .ordinal = 0},
       {.profile = "Work", .group_id = "g2", .hidden = true, .ordinal = 1},
       {.profile = "Default", .group_id = "g2", .ordinal = 1}});
  EXPECT_EQ(session.profiles, (std::vector<std::string>{"Default", "Work"}));
  EXPECT_EQ(session.hidden_windows,
            (std::vector<SessionWindow>{{.profile = "Default", .ordinal = 0},
                                        {.profile = "Work", .ordinal = 1}}));
}

// A hidden window stays when nothing of its group comes back: the group's shown window has no restore place, its
// profile is not restored, or nobody shows the group. A hidden window with no place or no group is never named.
TEST(CluSpaceRulesTest, PlanQuitSessionKeepsAHiddenWindowWhoseGroupDoesNotComeBack) {
  const QuitSession session = PlanQuitSession(
      {"Default", "Work"},
      {{.profile = "Default", .group_id = "g1", .hidden = true, .ordinal = 0},
       {.profile = "Work", .group_id = "g1", .ordinal = -1},
       {.profile = "Default", .group_id = "g2", .ordinal = 1},
       {.profile = "Default", .group_id = "g3", .hidden = true, .ordinal = 2},
       {.profile = "Default", .group_id = "g4", .hidden = true, .ordinal = 3},
       {.profile = "Gone", .group_id = "g4", .ordinal = 0},
       {.profile = "Default", .group_id = "g2", .hidden = true, .ordinal = -1},
       {.profile = "Default", .group_id = "", .hidden = true, .ordinal = 4}});
  EXPECT_TRUE(session.hidden_windows.empty());
}

// The Default window in full screen, a Work window joined over it with the empty state of a new space; the
// quit gives each a place. Both come back: the Default window in full screen and the Work window rejoining it, so
// neither closes at launch and the Work window opens no full screen of its own.
TEST(CluSpaceRulesTest, PlanQuitSessionBringsBackAJoinedWindowAndItsHost) {
  const QuitSession session = PlanQuitSession(
      {"Default", "Work"},
      {{.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true, .ordinal = 0},
       {.profile = "Work", .group_id = "g", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles, (std::vector<std::string>{"Default", "Work"}));
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{
                {.profile = "Default", .ordinal = 0}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_EQ(session.joined_windows,
            (std::vector<JoinedWindow>{
                {.guest = {.profile = "Work", .ordinal = 0},
                 .host = {.profile = "Default", .ordinal = 0}}}));
}

// A third profile's window the switch hid (and took out of the full screen) still closes at launch, and its profile
// goes when it has no other window; the host and its guest come back as above, each at its own place.
TEST(CluSpaceRulesTest, PlanQuitSessionRejoinsOnlyTheHostOfTheFullScreen) {
  const QuitSession session = PlanQuitSession(
      {"Client", "Default", "Work"},
      {{.profile = "Client", .group_id = "g", .hidden = true, .ordinal = 0},
       {.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true, .ordinal = 1},
       {.profile = "Default", .group_id = "h", .ordinal = 0},
       {.profile = "Work", .group_id = "g", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles, (std::vector<std::string>{"Default", "Work"}));
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{
                {.profile = "Default", .ordinal = 1}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_EQ(session.joined_windows,
            (std::vector<JoinedWindow>{
                {.guest = {.profile = "Work", .ordinal = 0},
                 .host = {.profile = "Default", .ordinal = 1}}}));
}

// Without a place for one of the two, or with the host's profile missing from Local State, nothing rejoins. A host
// with no place leaves the guest standing for the group in a full screen of its own; a guest with no place keeps the
// hidden host's profile, so the group never comes back with no window.
TEST(CluSpaceRulesTest, PlanQuitSessionRejoinsOnlyWhenBothComeBack) {
  QuitSession session = PlanQuitSession(
      {"Default", "Work"},
      {{.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true, .ordinal = -1},
       {.profile = "Work", .group_id = "g", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles, std::vector<std::string>{"Work"});
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{{.profile = "Work", .ordinal = 0}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_TRUE(session.joined_windows.empty());

  session = PlanQuitSession(
      {"Default", "Work"},
      {{.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true, .ordinal = 0},
       {.profile = "Work", .group_id = "g", .full_screen = true,
        .joined = true, .ordinal = -1}});
  EXPECT_EQ(session.profiles, (std::vector<std::string>{"Default", "Work"}));
  EXPECT_TRUE(session.full_screen_windows.empty());
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_TRUE(session.joined_windows.empty());

  session = PlanQuitSession(
      {"Work"},
      {{.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true, .ordinal = 0},
       {.profile = "Work", .group_id = "g", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles, std::vector<std::string>{"Work"});
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{{.profile = "Work", .ordinal = 0}}));
  EXPECT_TRUE(session.joined_windows.empty());
}

// A host beside another full-screen window of its profile still rejoins. Default W1 in a full
// screen of its own, Default H hidden under Work G, which joined H's full screen. All three come back: W1 and H in
// full screen, G rejoining H, and nothing closes at launch.
TEST(CluSpaceRulesTest,
     PlanQuitSessionRejoinsAHostBesideAnotherFullScreenWindow) {
  const QuitSession session = PlanQuitSession(
      {"Default", "Work"},
      {{.profile = "Default", .group_id = "h", .full_screen = true,
        .ordinal = 0},
       {.profile = "Default", .group_id = "g", .hidden = true,
        .full_screen = true, .ordinal = 1},
       {.profile = "Work", .group_id = "g", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles, (std::vector<std::string>{"Default", "Work"}));
  EXPECT_EQ(
      session.full_screen_windows,
      (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 0},
                                     {.profile = "Default", .ordinal = 1}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_EQ(session.joined_windows,
            (std::vector<JoinedWindow>{
                {.guest = {.profile = "Work", .ordinal = 0},
                 .host = {.profile = "Default", .ordinal = 1}}}));
}

// Two full-screen windows of their own plus a joined pair, all in Default but the guest: three Default windows in full
// screen and the guest rejoining the third.
TEST(CluSpaceRulesTest,
     PlanQuitSessionRestoresTwoFullScreenWindowsAndAJoinedPair) {
  const QuitSession session =
      PlanQuitSession({"Default", "Work"}, {{.profile = "Default",
                                             .group_id = "a",
                                             .full_screen = true,
                                             .ordinal = 0},
                                            {.profile = "Default",
                                             .group_id = "b",
                                             .full_screen = true,
                                             .ordinal = 1},
                                            {.profile = "Default",
                                             .group_id = "g",
                                             .hidden = true,
                                             .full_screen = true,
                                             .ordinal = 2},
                                            {.profile = "Work",
                                             .group_id = "g",
                                             .full_screen = true,
                                             .joined = true,
                                             .ordinal = 0}});
  EXPECT_EQ(session.profiles, (std::vector<std::string>{"Default", "Work"}));
  EXPECT_EQ(
      session.full_screen_windows,
      (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 0},
                                     {.profile = "Default", .ordinal = 1},
                                     {.profile = "Default", .ordinal = 2}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_EQ(session.joined_windows,
            (std::vector<JoinedWindow>{
                {.guest = {.profile = "Work", .ordinal = 0},
                 .host = {.profile = "Default", .ordinal = 2}}}));
}

// Every pair rejoins, however many hosts a profile has. (b) Two Default hosts, each under a guest of another profile.
// (c) A Work window that is a guest in one pair and a Work window that is the host of another.
TEST(CluSpaceRulesTest, PlanQuitSessionRejoinsEveryPair) {
  QuitSession session = PlanQuitSession(
      {"Default", "Work", "Client"},
      {{.profile = "Default", .group_id = "g1", .hidden = true,
        .full_screen = true, .ordinal = 0},
       {.profile = "Default", .group_id = "g2", .hidden = true,
        .full_screen = true, .ordinal = 1},
       {.profile = "Work", .group_id = "g1", .full_screen = true,
        .joined = true, .ordinal = 0},
       {.profile = "Client", .group_id = "g2", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles,
            (std::vector<std::string>{"Default", "Work", "Client"}));
  EXPECT_EQ(
      session.full_screen_windows,
      (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 0},
                                     {.profile = "Default", .ordinal = 1}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_EQ(session.joined_windows,
            (std::vector<JoinedWindow>{
                {.guest = {.profile = "Work", .ordinal = 0},
                 .host = {.profile = "Default", .ordinal = 0}},
                {.guest = {.profile = "Client", .ordinal = 0},
                 .host = {.profile = "Default", .ordinal = 1}}}));

  session = PlanQuitSession(
      {"Default", "Work", "Client"},
      {{.profile = "Default", .group_id = "a", .full_screen = true,
        .ordinal = 0},
       {.profile = "Default", .group_id = "g1", .hidden = true,
        .full_screen = true, .ordinal = 1},
       {.profile = "Work", .group_id = "g1", .full_screen = true,
        .joined = true, .ordinal = 0},
       {.profile = "Work", .group_id = "g2", .hidden = true,
        .full_screen = true, .ordinal = 1},
       {.profile = "Client", .group_id = "g2", .full_screen = true,
        .joined = true, .ordinal = 0}});
  EXPECT_EQ(session.profiles,
            (std::vector<std::string>{"Default", "Work", "Client"}));
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 0},
                                           {.profile = "Default", .ordinal = 1},
                                           {.profile = "Work", .ordinal = 1}}));
  EXPECT_TRUE(session.hidden_windows.empty());
  EXPECT_EQ(
      session.joined_windows,
      (std::vector<JoinedWindow>{{.guest = {.profile = "Work", .ordinal = 0},
                                  .host = {.profile = "Default", .ordinal = 1}},
                                 {.guest = {.profile = "Client", .ordinal = 0},
                                  .host = {.profile = "Work", .ordinal = 1}}}));
}

// The guest joins only once the host's launch enter transition has completed. AppKit sets the
// full-screen style bit when the transition starts, so a guest that joined then took the host's windowed frame.
TEST(CluSpaceRulesTest,
     NextRejoinStepWaitsForTheHostsEnterTransitionToComplete) {
  // The host's spaces have not loaded, it is queued, or its transition runs (style bit set or not).
  EXPECT_EQ(NextRejoinStep({.host_entering = true}), RejoinStep::kWait);
  // Its FullscreenController change came, and it is in its own full screen at its final bounds.
  EXPECT_EQ(NextRejoinStep({.host_entered = true}), RejoinStep::kJoin);
}

// The wait ends when the host's launch ends without a toggle (a Cmd+N window erased its
// profile's entries, the FullscreenAllowed policy is off, its turn hit the time limit) or the toggle failed. A later
// full screen of the host (the green button, Ctrl+Cmd+F, a video) is no launch transition, so it never takes the guest.
TEST(CluSpaceRulesTest,
     NextRejoinStepDropsWhenTheHostsLaunchEndsWithoutAFullScreen) {
  EXPECT_EQ(NextRejoinStep({}), RejoinStep::kDrop);
  // The pair's entry went when the guest's wait began, and the launch's restores have ended: nothing is left to match.
  const JoinedWindow pair = {.guest = {.profile = "Work", .ordinal = 0},
                             .host = {.profile = "Default", .ordinal = 0}};
  EXPECT_TRUE(JoinedLaunchEntryEnds(pair, {"Default", "Work"},
                                    /*guest_back=*/false, /*host_back=*/true));
}

// A pair the user changed during the wait stays as the user left it. The guest or host was
// switched away or is fading (the host took a Client guest of its own), was minimized, or a window closed; or the guest
// went into a full screen, its own or another window's.
TEST(CluSpaceRulesTest, NextRejoinStepDropsAPairTheUserChangedDuringTheWait) {
  for (const bool host_entering : {false, true}) {
    for (const bool host_entered : {false, true}) {
      EXPECT_EQ(NextRejoinStep({.host_entering = host_entering,
                                .host_entered = host_entered,
                                .moved = true}),
                RejoinStep::kDrop);
      EXPECT_EQ(NextRejoinStep({.host_entering = host_entering,
                                .host_entered = host_entered,
                                .guest_full_screen = true}),
                RejoinStep::kDrop);
      EXPECT_EQ(NextRejoinStep({.closed = true,
                                .host_entering = host_entering,
                                .host_entered = host_entered}),
                RejoinStep::kDrop);
    }
  }
}

// One window of a pair missing at launch. The entry stays while either profile's launch
// restore runs, then goes once both have ended with a window missing, so a later restore of either profile (History,
// the Dock) never takes the missing window's place. A pair with both windows back waits for the later one's spaces.
TEST(CluSpaceRulesTest,
     JoinedLaunchEntryEndsOnceBothRestoresEndWithAWindowMissing) {
  const JoinedWindow pair = {.guest = {.profile = "Work", .ordinal = 0},
                             .host = {.profile = "Default", .ordinal = 1}};
  EXPECT_FALSE(JoinedLaunchEntryEnds(pair, {}, false, false));
  EXPECT_FALSE(JoinedLaunchEntryEnds(pair, {"Default"}, false, true));
  EXPECT_FALSE(JoinedLaunchEntryEnds(pair, {"Work", "Client"}, true, false));
  EXPECT_TRUE(JoinedLaunchEntryEnds(pair, {"Default", "Work"}, false, true));
  EXPECT_TRUE(JoinedLaunchEntryEnds(pair, {"Default", "Work"}, true, false));
  EXPECT_TRUE(JoinedLaunchEntryEnds(pair, {"Default", "Work"}, false, false));
  EXPECT_FALSE(JoinedLaunchEntryEnds(pair, {"Default", "Work"}, true, true));
}

TEST(CluSpaceRulesTest, PlanQuitSessionDropsJunk) {
  // Empty and repeated names in Local State, a window with no profile name, a hidden window with no group.
  const QuitSession session = PlanQuitSession(
      {"", "Default", "Default", "Profile 1"},
      {{.profile = "", .group_id = "a", .full_screen = true},
       {.profile = "Default", .group_id = "a", .full_screen = true},
       {.profile = "Profile 1", .group_id = "", .hidden = true}});
  EXPECT_EQ(session.profiles,
            (std::vector<std::string>{"Default", "Profile 1"}));
  EXPECT_EQ(session.full_screen_windows,
            (std::vector<FullScreenWindow>{{.profile = "Default"}}));
  EXPECT_TRUE(PlanQuitSession({}, {}).profiles.empty());
  // A host and a guest of one profile are no cross-profile pair: the launch would drop it, so the guest stands for the
  // group in a full screen of its own and the host closes at launch.
  const QuitSession same = PlanQuitSession({"Default"}, {{.profile = "Default",
                                                          .group_id = "g",
                                                          .hidden = true,
                                                          .full_screen = true,
                                                          .ordinal = 0},
                                                         {.profile = "Default",
                                                          .group_id = "g",
                                                          .full_screen = true,
                                                          .joined = true,
                                                          .ordinal = 1}});
  EXPECT_TRUE(same.joined_windows.empty());
  EXPECT_EQ(
      same.full_screen_windows,
      (std::vector<FullScreenWindow>{{.profile = "Default", .ordinal = 1}}));
  EXPECT_EQ(same.hidden_windows,
            (std::vector<SessionWindow>{{.profile = "Default", .ordinal = 0}}));
}

TEST(CluSpaceRulesTest, EachWindowsSpaceSurvivesItsListAndJunkIsSkipped) {
  const std::vector<WindowSpace> windows = {
      {.window = {.profile = "Default", .ordinal = 0}, .space_id = "home"},
      {.window = {.profile = "Default", .ordinal = 1}, .space_id = "work"},
      {.window = {.profile = "Profile 1", .ordinal = 0}, .space_id = "side"}};
  base::ListValue list = WindowSpacesValue(windows);
  list.Append("junk");
  list.Append(base::DictValue().Set("profile", "Default").Set("window", 2));
  list.Append(base::DictValue()
                  .Set("profile", "Default")
                  .Set("window", -1)
                  .Set("space", "home"));
  EXPECT_EQ(ReadWindowSpaces(list), windows);
  EXPECT_EQ(SpaceOfWindow(windows, {.profile = "Default", .ordinal = 1}),
            "work");
  EXPECT_EQ(SpaceOfWindow(windows, {.profile = "Profile 1", .ordinal = 1}),
            std::nullopt);
}

// A Blank Window shows no space, and keeps its place in the list all the same.
TEST(CluSpaceRulesTest, ABlankWindowKeepsItsPlaceAmongTheWindowSpaces) {
  const std::vector<WindowSpace> windows = {
      {.window = {.profile = "Default", .ordinal = 0}, .space_id = "home"},
      {.window = {.profile = "Default", .ordinal = 1},
       .space_id = kBlankWindowSpace}};
  EXPECT_EQ(SpaceOfWindow(ReadWindowSpaces(WindowSpacesValue(windows)),
                          {.profile = "Default", .ordinal = 1}),
            kBlankWindowSpace);
}

}  // namespace
}  // namespace clu
