// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/notch/clu_notch_rules.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace clu {
namespace {

// A 14-inch MacBook Pro: 1512 x 982 points, a 32-point safe area, the notch 185 points wide.
NotchScreen Notched() {
  NotchScreen screen;
  screen.bounds = gfx::Rect(0, 0, 1512, 982);
  screen.work_area = gfx::Rect(0, 32, 1512, 950);
  screen.safe_area_top = 32;
  screen.aux_left_width = 664;
  screen.aux_right_width = 663;
  return screen;
}

// An external display to the right of it: no safe area, no auxiliary areas.
NotchScreen External() {
  NotchScreen screen;
  screen.bounds = gfx::Rect(1512, 0, 2560, 1440);
  screen.work_area = gfx::Rect(1512, 25, 2560, 1415);
  return screen;
}

TEST(CluNotchRulesTest, FindsTheNotchFromTheAuxiliaryAreas) {
  const NotchGeometry geometry = ComputeNotch(Notched());
  ASSERT_TRUE(geometry.has_notch);
  EXPECT_EQ(gfx::Rect(664, 0, 185, 32), geometry.notch);
  EXPECT_FALSE(ComputeNotch(External()).has_notch);
}

TEST(CluNotchRulesTest, JunkInsetsAreNoNotch) {
  NotchScreen tall = Notched();
  tall.safe_area_top = 400;
  EXPECT_FALSE(ComputeNotch(tall).has_notch);
  NotchScreen negative = Notched();
  negative.aux_right_width = -5;
  EXPECT_FALSE(ComputeNotch(negative).has_notch);
  NotchScreen overlap = Notched();
  overlap.aux_left_width = 1000;
  overlap.aux_right_width = 1000;
  EXPECT_FALSE(ComputeNotch(overlap).has_notch);
  // Insets with no auxiliary areas (a notchless Mac in a mode that reserves the top) draw no fake notch.
  NotchScreen inset_only = External();
  inset_only.safe_area_top = 24;
  EXPECT_FALSE(ComputeNotch(inset_only).has_notch);
  EXPECT_FALSE(ComputeNotch(NotchScreen()).has_notch);
}

TEST(CluNotchRulesTest, CommandPanelGrowsOutOfTheNotch) {
  const gfx::Rect panel = CommandPanelBounds(Notched());
  EXPECT_EQ(0, panel.y());
  EXPECT_EQ(kNotchCommandWidth, panel.width());
  EXPECT_EQ(kNotchCommandHeight, panel.height());
  EXPECT_EQ(ComputeNotch(Notched()).notch.CenterPoint().x(),
            panel.CenterPoint().x());
}

TEST(CluNotchRulesTest, CommandPanelDropsFromTopCenterWithoutANotch) {
  const NotchScreen screen = External();
  const gfx::Rect panel = CommandPanelBounds(screen);
  EXPECT_EQ(screen.work_area.y() + kNotchlessDropGap, panel.y());
  EXPECT_EQ(screen.work_area.CenterPoint().x(), panel.CenterPoint().x());
  // A tiny screen keeps the panel inside it.
  NotchScreen tiny;
  tiny.bounds = gfx::Rect(0, 0, 320, 200);
  const gfx::Rect small = CommandPanelBounds(tiny);
  EXPECT_TRUE(tiny.bounds.Contains(small));
}

TEST(CluNotchRulesTest, NowPlayingSitsBesideTheNotchOnly) {
  const gfx::Rect pill = NowPlayingPillBounds(Notched());
  EXPECT_EQ(gfx::Rect(664 - kNowPlayingWing, 0, 185 + 2 * kNowPlayingWing, 32),
            pill);
  const gfx::Rect expanded = NowPlayingExpandedBounds(Notched());
  EXPECT_TRUE(expanded.Contains(pill));
  EXPECT_EQ(kNowPlayingCardWidth, expanded.width());
  EXPECT_TRUE(NowPlayingPillBounds(External()).IsEmpty());
  EXPECT_TRUE(NowPlayingExpandedBounds(External()).IsEmpty());
}

TEST(CluNotchRulesTest, ChordDefaultsToCmdShiftOptionN) {
  const std::optional<CommandAccelerator> chord =
      NotchCommandBarChord(base::DictValue());
  ASSERT_TRUE(chord);
  EXPECT_EQ(ui::VKEY_N, chord->key);
  EXPECT_EQ(ui::EF_COMMAND_DOWN | ui::EF_SHIFT_DOWN | ui::EF_ALT_DOWN,
            chord->modifiers);
}

TEST(CluNotchRulesTest, ChordNeverTakesAKeyACommandAnswersTo) {
  // Cmd+Option+N is New Mini Window.
  base::DictValue custom;
  custom.Set(kNotchCommandBarShortcutId, "Cmd+Option+N");
  EXPECT_FALSE(NotchCommandBarChord(custom));
  // The user moved New Mini Window away: the chord is free for the notch.
  custom.Set("mini.new", "Ctrl+Option+M");
  std::optional<CommandAccelerator> chord = NotchCommandBarChord(custom);
  ASSERT_TRUE(chord);
  EXPECT_EQ(ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN, chord->modifiers);
  // A command given the default chord takes it from the notch.
  base::DictValue taken;
  taken.Set("mini.new", kNotchCommandBarDefaultChord);
  EXPECT_FALSE(NotchCommandBarChord(taken));
}

TEST(CluNotchRulesTest, FullScreenWindowsSitBelowTheNotch) {
  const NotchScreen screen = Notched();
  EXPECT_TRUE(IsFullScreenWindowRect(screen.bounds, screen));
  gfx::Rect below = screen.bounds;
  below.Inset(gfx::Insets::TLBR(screen.safe_area_top, 0, 0, 0));
  EXPECT_TRUE(IsFullScreenWindowRect(below, screen));
  // A smaller window, or junk, is no full screen.
  EXPECT_FALSE(IsFullScreenWindowRect(gfx::Rect(0, 40, 800, 600), screen));
  EXPECT_FALSE(IsFullScreenWindowRect(gfx::Rect(), screen));
  // Without a notch only the whole frame counts.
  const NotchScreen external = External();
  EXPECT_TRUE(IsFullScreenWindowRect(external.bounds, external));
  gfx::Rect lower = external.bounds;
  lower.Inset(gfx::Insets::TLBR(32, 0, 0, 0));
  EXPECT_FALSE(IsFullScreenWindowRect(lower, external));
}

TEST(CluNotchRulesTest, ChordFollowsShortcutsCustom) {
  base::DictValue custom;
  custom.Set(kNotchCommandBarShortcutId, "Ctrl+Option+K");
  std::optional<CommandAccelerator> chord = NotchCommandBarChord(custom);
  ASSERT_TRUE(chord);
  EXPECT_EQ(ui::VKEY_K, chord->key);
  EXPECT_EQ(ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN, chord->modifiers);

  // Null removes the key.
  custom.Set(kNotchCommandBarShortcutId, base::Value());
  EXPECT_FALSE(NotchCommandBarChord(custom));

  // Junk and a chord macOS keeps fall back to the default.
  custom.Set(kNotchCommandBarShortcutId, 7);
  chord = NotchCommandBarChord(custom);
  ASSERT_TRUE(chord);
  EXPECT_EQ(ui::VKEY_N, chord->key);
  for (const char* junk : {"Cmd+Q", "not a chord", "N", ""}) {
    custom.Set(kNotchCommandBarShortcutId, junk);
    chord = NotchCommandBarChord(custom);
    ASSERT_TRUE(chord) << junk;
    EXPECT_EQ(ui::VKEY_N, chord->key) << junk;
  }
}

TEST(CluNotchRulesTest, NowPlayingHidesInFullScreenAndWhileSharing) {
  NowPlayingInputs inputs;
  inputs.switch_on = true;
  inputs.has_notch = true;
  inputs.playing = true;
  EXPECT_TRUE(ShouldShowNowPlaying(inputs));

  NowPlayingInputs off = inputs;
  off.switch_on = false;
  EXPECT_FALSE(ShouldShowNowPlaying(off));
  NowPlayingInputs notchless = inputs;
  notchless.has_notch = false;
  EXPECT_FALSE(ShouldShowNowPlaying(notchless));
  NowPlayingInputs silent = inputs;
  silent.playing = false;
  EXPECT_FALSE(ShouldShowNowPlaying(silent));
  NowPlayingInputs full_screen = inputs;
  full_screen.full_screen = true;
  EXPECT_FALSE(ShouldShowNowPlaying(full_screen));
  NowPlayingInputs sharing = inputs;
  sharing.screen_sharing = true;
  EXPECT_FALSE(ShouldShowNowPlaying(sharing));
}

}  // namespace
}  // namespace clu
