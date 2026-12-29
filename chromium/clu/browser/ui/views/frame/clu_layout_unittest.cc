// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

// The cases of src/shared/shell/layout.test.ts and tween.test.ts, so the frame WebUI and the browser agree on every
// rect.
namespace clu {
namespace {

const gfx::Size kSize(1280, 800);

ChromeState Chrome(int sidebar_width = kSidebarWidth,
                   bool sidebar_hidden = false,
                   bool focus_mode = false,
                   bool fullscreen = false) {
  return ChromeState{.sidebar_width = sidebar_width,
                     .sidebar_hidden = sidebar_hidden,
                     .focus_mode = focus_mode,
                     .fullscreen = fullscreen};
}

TEST(CluLayoutTest, CardSitsRightOfTheSidebar) {
  const ShellLayout l = ComputeShellLayout(kSize, Chrome());
  EXPECT_EQ(l.page_rect, gfx::Rect(214, 10, 1056, 780));
  EXPECT_EQ(l.sidebar_rect, gfx::Rect(0, 0, 214, 800));
  EXPECT_FALSE(l.hot_zone);
  EXPECT_EQ(l.radius, 6.5f);
  EXPECT_TRUE(l.traffic_lights);
  EXPECT_EQ(l.traffic_spacer, 66);
}

TEST(CluLayoutTest, TheLibraryWidensTheDockedSidebar) {
  ChromeState chrome = Chrome();
  chrome.library_open = true;
  ShellLayout l = ComputeShellLayout(kSize, chrome);
  EXPECT_EQ(l.sidebar_rect, gfx::Rect(0, 0, 417, 800));
  EXPECT_EQ(l.page_rect, gfx::Rect(417, 10, 853, 780));
  // A narrow window keeps 360 of page. Hidden, the floating sidebar shows the Library at its width and the card keeps
  // the window.
  l = ComputeShellLayout(gfx::Size(700, 800), chrome);
  EXPECT_EQ(l.effective_width, 340);
  chrome.sidebar_hidden = true;
  l = ComputeShellLayout(kSize, chrome);
  EXPECT_EQ(l.sidebar_rect.width(), 417);
  EXPECT_EQ(l.page_rect, gfx::Rect(10, 10, 1260, 780));
  // Focus mode floats the sidebar too: it shows the Library at the same width, and the page keeps its gutter.
  chrome.sidebar_hidden = false;
  chrome.focus_mode = true;
  l = ComputeShellLayout(kSize, chrome);
  EXPECT_EQ(l.sidebar_rect.width(), 417);
  EXPECT_EQ(l.page_rect, gfx::Rect(kFocusGutter, 0, 1280 - kFocusGutter, 800));
}

// The Spaces view asks for room for every card; the Library never goes under 417 nor past the page's 360.
TEST(CluLayoutTest, TheLibraryTakesTheWidthItsSpacesViewAsksFor) {
  ChromeState chrome = Chrome();
  chrome.library_open = true;
  chrome.library_width = 860;
  EXPECT_EQ(ComputeShellLayout(gfx::Size(1600, 800), chrome).effective_width,
            860);
  EXPECT_EQ(ComputeShellLayout(gfx::Size(1000, 800), chrome).effective_width,
            640);
  chrome.library_width = 100;
  EXPECT_EQ(ComputeShellLayout(gfx::Size(1600, 800), chrome).effective_width,
            417);
  chrome.library_open = false;
  chrome.library_width = 860;
  EXPECT_EQ(ComputeShellLayout(gfx::Size(1600, 800), chrome).effective_width,
            214);
}

TEST(CluLayoutTest, HiddenSidebarInsetsTheCardWithAHotZone) {
  const ShellLayout l =
      ComputeShellLayout(kSize, Chrome(kSidebarWidth, /*sidebar_hidden=*/true));
  EXPECT_EQ(l.page_rect, gfx::Rect(10, 10, 1260, 780));
  // The reveal zone is x 0 to 5, 5 included.
  EXPECT_EQ(l.hot_zone, gfx::Rect(0, 0, 6, 800));
  EXPECT_EQ(l.sidebar_rect, gfx::Rect(0, 0, 214, 800));
  EXPECT_EQ(l.radius, 6.5f);
  EXPECT_FALSE(l.traffic_lights);
}

// A page that goes full screen fills the screen; the window's own full screen keeps the sidebar and the card.
TEST(CluLayoutTest, APageInFullScreenFillsTheWindow) {
  ChromeState chrome = Chrome(kSidebarWidth, /*sidebar_hidden=*/false);
  chrome.fullscreen = true;
  const ShellLayout window_only = ComputeShellLayout(kSize, chrome);
  EXPECT_EQ(window_only.page_rect, gfx::Rect(214, 10, 1056, 780));
  EXPECT_EQ(window_only.radius, 6.5f);

  chrome.content_fullscreen = true;
  for (bool hidden : {false, true}) {
    chrome.sidebar_hidden = hidden;
    const ShellLayout l = ComputeShellLayout(kSize, chrome);
    EXPECT_EQ(l.page_rect, gfx::Rect(0, 0, 1280, 800));
    EXPECT_EQ(l.radius, 0.f);
    EXPECT_FALSE(l.hot_zone);
    EXPECT_FALSE(l.traffic_lights);
  }
  // Pending (the window not full screen yet): the shell stays until the window is.
  chrome.fullscreen = false;
  chrome.sidebar_hidden = false;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(214, 10, 1056, 780));
}

// macOS's full-screen bar is the menu bar (24 pt, 30 pt on some Macs, 37 or 38 pt on a display with a camera housing)
// over a clear window (104 pt tall under a 30 pt menu bar). The window keeps Rio's titlebar height there (2 *
// look::kTrafficLightCenterY, GetTitlebarHeight()), so AppKit centers the buttons 23.75 pt below the menu bar's edge,
// on the moved top row's line; without that, AppKit's titlebar puts them 16.5 pt below it, 7 pt above the row. The
// buttons' row is Rio's row, 47.5 pt.
struct MenuBar {
  float height;
  int row_shift;
  int bar_bottom;
};
constexpr float kButtonsBelowMenuBar = look::kTrafficLightCenterY;
constexpr MenuBar kMenuBars[] = {
    {24.f, 24, 72}, {30.f, 30, 78}, {37.f, 37, 85}, {38.f, 38, 86}};

ChromeState Revealed(const MenuBar& bar) {
  ChromeState chrome = Chrome(kSidebarWidth, false, false, /*fullscreen=*/true);
  chrome.titlebar_reveal = bar.row_shift;
  chrome.titlebar_cover = bar.bar_bottom;
  return chrome;
}

// The row moves by exactly the menu bar's height, read from the bar window's top edge, for every menu bar; the
// card under the buttons clears their row too. Never the bar window's bottom (134 pt there) or a fixed row.
TEST(CluLayoutTest, MeasuresTheRevealedBarForEachMenuBarHeight) {
  for (const MenuBar& bar : kMenuBars) {
    SCOPED_TRACE(bar.height);
    const float center = bar.height + kButtonsBelowMenuBar;
    const TitlebarReveal reveal = MeasureTitlebarReveal(bar.height, center);
    EXPECT_EQ(reveal.row_shift, bar.row_shift);
    EXPECT_EQ(reveal.bar_bottom, bar.bar_bottom);
    // The buttons center on the moved top row's controls (sidebar toggle, back, forward), as outside full screen.
    EXPECT_NEAR(center, reveal.row_shift + kTopRowCenter, 0.5f);
    // Never the bar window's bottom (the menu bar plus 104 pt).
    EXPECT_LT(reveal.bar_bottom, bar.height + 104);
    // The buttons sit wholly above the card's top (their 14 pt circles, half above and half below the center).
    EXPECT_GE(reveal.bar_bottom, center + 7);
    // Buttons not on the bar: only the menu bar covers anything.
    const TitlebarReveal no_buttons =
        MeasureTitlebarReveal(bar.height, std::nullopt);
    EXPECT_EQ(no_buttons.row_shift, bar.row_shift);
    EXPECT_EQ(no_buttons.bar_bottom, bar.row_shift);
  }
  // Mid-slide, the row follows the menu bar's edge at each step, and the buttons' row with it.
  EXPECT_EQ(MeasureTitlebarReveal(12.f, 12.f + kButtonsBelowMenuBar).row_shift,
            12);
  EXPECT_EQ(MeasureTitlebarReveal(12.f, 12.f + kButtonsBelowMenuBar).bar_bottom,
            60);
  // The slide's start: the bar window still above the window's top, its buttons coming in.
  EXPECT_EQ(MeasureTitlebarReveal(-20.f, 3.75f).row_shift, 0);
  EXPECT_EQ(MeasureTitlebarReveal(-20.f, 3.75f).bar_bottom, 28);
  EXPECT_EQ(MeasureTitlebarReveal(-50.f, -26.25f).bar_bottom, 0);
  // A notched display that places the window under the menu bar: nothing above the bar window's top in the window,
  // the buttons' row alone covers the card.
  EXPECT_EQ(MeasureTitlebarReveal(0.f, kButtonsBelowMenuBar).row_shift, 0);
  EXPECT_EQ(MeasureTitlebarReveal(0.f, kButtonsBelowMenuBar).bar_bottom, 48);
  // Junk and huge values.
  EXPECT_EQ(MeasureTitlebarReveal(std::nanf(""), std::nanf("")).row_shift, 0);
  EXPECT_EQ(MeasureTitlebarReveal(std::nanf(""), 40.f).bar_bottom, 0);
  // A junk button center counts as no buttons: only the menu bar covers the card.
  EXPECT_EQ(MeasureTitlebarReveal(30.f, std::nanf("")).bar_bottom, 30);
  EXPECT_EQ(MeasureTitlebarReveal(std::numeric_limits<float>::infinity(),
                                  std::nullopt)
                .row_shift,
            0);
  EXPECT_EQ(MeasureTitlebarReveal(5000.f, 5000.f).row_shift, 200);
  EXPECT_EQ(MeasureTitlebarReveal(5000.f, 5000.f).bar_bottom, 200);
}

// While macOS's bar shows, a hidden sidebar's card and focus mode's page move down by exactly what the bar
// covers, the menu bar and the buttons' row, and nothing on top of it. The docked sidebar's column moves down by the
// row shift (titlebar_reveal, the menu bar's height) and holds the buttons, and its card moves down by the same shift,
// so the menu bar covers none of it; the floating sidebar floats over the hidden layout.
// The floating sidebar's own row holds the window buttons on the revealed bar, so under it the card
// moves by the menu bar alone (30 for a 30 pt bar, not 67), as the docked card does. The buttons' row above the card
// is only for focus mode and a hidden sidebar with the floating sidebar away.
TEST(CluLayoutTest, UnderTheFloatingSidebarTheCardMovesByTheMenuBarAlone) {
  for (const MenuBar& bar : kMenuBars) {
    SCOPED_TRACE(bar.height);
    ChromeState chrome = Revealed(bar);
    chrome.sidebar_hidden = true;
    chrome.sidebar_peeking = true;
    ShellLayout l = ComputeShellLayout(kSize, chrome);
    EXPECT_EQ(l.page_rect,
              gfx::Rect(10, 10 + bar.row_shift, 1260, 780 - bar.row_shift));
    // The hidden layout stays: the hot zone, and no window buttons of the shell's own.
    EXPECT_EQ(l.hot_zone, gfx::Rect(0, 0, 6, 800));
    EXPECT_FALSE(l.traffic_lights);
    // Toolbar mode's band and the Developer Mode strip move by the menu bar too.
    chrome.toolbar = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
              48 + bar.row_shift);
    chrome.toolbar = false;
    chrome.dev_strip = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
              48 + bar.row_shift);
    chrome.dev_strip = false;
    // The floating sidebar going away brings the buttons' row back; focus mode always has it.
    chrome.sidebar_peeking = false;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), bar.bar_bottom);
    chrome.sidebar_peeking = true;
    chrome.focus_mode = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), bar.bar_bottom);
    chrome.focus_mode = false;
    // Docked, the flag changes nothing.
    chrome.sidebar_hidden = false;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
              ComputeShellLayout(kSize, Revealed(bar)).page_rect);
  }
  // Bar away, under a camera housing (no shift, the buttons on the bar), and junk: the card keeps its inset.
  ChromeState chrome = Chrome(kSidebarWidth, /*hidden=*/true, false,
                              /*fullscreen=*/true);
  chrome.sidebar_peeking = true;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), 10);
  chrome.titlebar_cover = 48;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), 10);
  chrome.titlebar_reveal = -40;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), 10);
  chrome.titlebar_reveal = 5000;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), 210);
  // Through AppKit's slide the card follows the row shift step for step.
  for (int shift : {0, 6, 15, 23, 30}) {
    chrome.titlebar_reveal = shift;
    chrome.titlebar_cover = shift + 48;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), 10 + shift);
  }
}

// Mid-slide the bar window's top trails the menu bar (the bar 12 pt down over an unmoved row, the
// buttons 8 pt off it), so the row follows the menu bar itself, AppKit's reveal amount times its full height, on every
// step; the card under the buttons still clears them where they are.
TEST(CluLayoutTest, MidSlideTheRowFollowsTheMenuBarByTheRevealAmount) {
  for (const MenuBar& bar : kMenuBars) {
    SCOPED_TRACE(bar.height);
    for (double reveal : {0.1, 0.4, 0.77, 0.93}) {
      SCOPED_TRACE(reveal);
      // The bar window 12 pt behind the menu bar.
      const float trailing = static_cast<float>(reveal) * bar.height - 12.f;
      const TitlebarReveal r = MeasureTitlebarReveal(
          trailing, trailing + kButtonsBelowMenuBar, reveal, bar.height);
      EXPECT_EQ(r.row_shift,
                static_cast<int>(std::lround(reveal * bar.height)));
      // Never less than the row shift, and clear of the buttons where they are.
      EXPECT_GE(r.bar_bottom, r.row_shift);
      EXPECT_GE(r.bar_bottom,
                static_cast<int>(std::lround(trailing + 2 * kButtonsBelowMenuBar)) - 1);
    }
    // At the end of the reveal and with the height unknown, the bar window's top is the edge, as before.
    EXPECT_EQ(MeasureTitlebarReveal(bar.height, bar.height + kButtonsBelowMenuBar,
                                    1.0, bar.height)
                  .row_shift,
              bar.row_shift);
    EXPECT_EQ(MeasureTitlebarReveal(7.f, 7.f + kButtonsBelowMenuBar, 0.5, 0.f)
                  .row_shift,
              7);
  }
  // A window under a camera housing (height 0 over it): the row never moves.
  EXPECT_EQ(MeasureTitlebarReveal(0.f, kButtonsBelowMenuBar, 0.5, 0.f).row_shift,
            0);
  // Junk reveal amounts and heights fall back to the bar window's top.
  EXPECT_EQ(MeasureTitlebarReveal(9.f, std::nullopt, std::nan(""), 30.f).row_shift,
            9);
  EXPECT_EQ(MeasureTitlebarReveal(9.f, std::nullopt, 0.5, std::nanf("")).row_shift,
            9);
  EXPECT_EQ(MeasureTitlebarReveal(9.f, std::nullopt, -3, 30.f).row_shift, 9);
  EXPECT_EQ(MeasureTitlebarReveal(9.f, std::nullopt, 0.5, 5000.f).row_shift, 200);
}

TEST(CluLayoutTest, TheRevealedBarMovesTheCardByExactlyWhatItCovers) {
  for (const MenuBar& bar : kMenuBars) {
    SCOPED_TRACE(bar.height);
    ChromeState chrome = Revealed(bar);

    // Sidebar shown: the card moves down with the column, its top below the menu bar.
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
              gfx::Rect(214, 10 + bar.row_shift, 1056, 780 - bar.row_shift));
    EXPECT_GE(ComputeShellLayout(kSize, chrome).page_rect.y(),
              static_cast<int>(bar.height) + kCardInset);
    // Toolbar mode and the Developer Mode strip: the band and the card move by exactly the menu bar too.
    chrome.toolbar = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
              48 + bar.row_shift);
    chrome.toolbar = false;
    chrome.dev_strip = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
              48 + bar.row_shift);
    chrome.dev_strip = false;

    // Sidebar hidden with the floating sidebar away: the card's top is the bar's bottom edge, its bottom inset stays.
    chrome.sidebar_hidden = true;
    ShellLayout l = ComputeShellLayout(kSize, chrome);
    EXPECT_EQ(l.page_rect,
              gfx::Rect(10, bar.bar_bottom, 1260, 790 - bar.bar_bottom));
    EXPECT_EQ(l.hot_zone, gfx::Rect(0, 0, 6, 800));
    EXPECT_FALSE(l.traffic_lights);
    // The buttons sit wholly above the card.
    EXPECT_LE(bar.height + kButtonsBelowMenuBar + 7, l.page_rect.y());

    // Focus mode: the page moves down by the same edge.
    chrome.sidebar_hidden = false;
    chrome.focus_mode = true;
    l = ComputeShellLayout(kSize, chrome);
    EXPECT_EQ(l.page_rect,
              gfx::Rect(4, bar.bar_bottom, 1276, 800 - bar.bar_bottom));
    EXPECT_EQ(l.hot_zone, gfx::Rect(0, 0, 4, 800));

    // The row's move alone never moves the card.
    chrome.titlebar_cover = 0;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
              gfx::Rect(4, 0, 1276, 800));
    chrome.focus_mode = false;
    chrome.sidebar_hidden = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
              gfx::Rect(10, 10, 1260, 780));
  }

  ChromeState chrome = Revealed(kMenuBars[0]);
  chrome.sidebar_hidden = true;
  // Junk edges clamp to 0..200, and a short window never gets a negative height.
  chrome.titlebar_cover = -40;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(10, 10, 1260, 780));
  chrome.titlebar_cover = 5000;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), 200);
  EXPECT_EQ(ComputeShellLayout(gfx::Size(600, 100), chrome).page_rect.height(),
            0);

  // A page's full screen fills the window with the bar showing too.
  chrome.titlebar_cover = 72;
  chrome.content_fullscreen = true;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(0, 0, 1280, 800));
  chrome.content_fullscreen = false;

  // Toolbar mode and the Developer Mode strip: the band sits under the bar, so the card moves down by the bar's edge
  // and the band (72 + 38) and the buttons stay above the band.
  chrome.toolbar = true;
  ShellLayout l = ComputeShellLayout(kSize, chrome);
  EXPECT_EQ(l.page_rect, gfx::Rect(10, 110, 1260, 680));
  EXPECT_LE(kMenuBars[0].height + kButtonsBelowMenuBar + 7,
            l.page_rect.y() - kToolbarHeight);
  chrome.toolbar = false;
  chrome.dev_strip = true;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(10, 110, 1260, 680));

  // With the sidebar shown its row holds the buttons, and the band beside it moves down by the row's shift, the card
  // under it.
  chrome.sidebar_hidden = false;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(214, 72, 1056, 718));

  // The bar gone: the band and card go back to the top.
  chrome.sidebar_hidden = true;
  chrome.titlebar_reveal = 0;
  chrome.titlebar_cover = 0;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(10, 48, 1260, 742));
}

// Through the bar's slide down and back up, the card follows its edge point for point, never jumping by a row.
TEST(CluLayoutTest, TheCardFollowsTheBarsEdgeThroughItsSlide) {
  ChromeState chrome = Chrome(kSidebarWidth, /*sidebar_hidden=*/true, false,
                              /*fullscreen=*/true);
  const auto top_at = [&](int edge) {
    chrome.titlebar_cover = edge;
    return ComputeShellLayout(kSize, chrome).page_rect.y();
  };
  int previous = top_at(0);
  for (int edge = 1; edge <= 85; ++edge) {
    const int y = top_at(edge);
    EXPECT_EQ(y, std::max(10, edge));
    EXPECT_LE(y - previous, 1) << "edge " << edge;
    previous = y;
  }
  for (int edge = 84; edge >= 0; --edge) {
    EXPECT_EQ(top_at(edge), std::max(10, edge));
  }

  // Focus mode follows the edge from the window's top.
  chrome.sidebar_hidden = false;
  chrome.focus_mode = true;
  EXPECT_EQ(top_at(6), 6);
  EXPECT_EQ(top_at(85), 85);

  // Toolbar mode: the band and card follow it once the edge passes the card inset.
  chrome.focus_mode = false;
  chrome.sidebar_hidden = true;
  chrome.toolbar = true;
  EXPECT_EQ(top_at(4), 48);
  EXPECT_EQ(top_at(30), 68);
  EXPECT_EQ(top_at(72), 110);
}

// With the sidebar shown, the card, and toolbar mode's band or the Developer Mode strip over it, move down by the row's
// shift (24 pt under a 24 pt menu bar, 37 under a 37 pt one), so the menu bar never covers them.
TEST(CluLayoutTest, TheDockedBandMovesWithTheRevealedRow) {
  for (const MenuBar& bar : kMenuBars) {
    SCOPED_TRACE(bar.height);
    ChromeState chrome = Revealed(bar);
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
              kCardInset + bar.row_shift);
    chrome.toolbar = true;
    const int top = kCardInset + kToolbarHeight + bar.row_shift;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
              gfx::Rect(214, top, 1056, 790 - top));
    chrome.toolbar = false;
    chrome.dev_strip = true;
    EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), top);
  }

  ChromeState chrome = Revealed(kMenuBars[0]);
  // Junk shifts clamp to 0..200 without a band too.
  chrome.titlebar_reveal = -40;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), kCardInset);
  chrome.titlebar_reveal = 5000;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(), kCardInset + 200);
  chrome.toolbar = true;
  chrome.titlebar_reveal = 0;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
            kCardInset + kToolbarHeight);
  // Junk shifts clamp to 0..200, and a short window never gets a negative height.
  chrome.titlebar_reveal = -40;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
            kCardInset + kToolbarHeight);
  chrome.titlebar_reveal = 5000;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect.y(),
            kCardInset + kToolbarHeight + 200);
  EXPECT_EQ(ComputeShellLayout(gfx::Size(600, 100), chrome).page_rect.height(),
            0);
}

TEST(CluLayoutTest, FocusModeRunsEdgeToEdge) {
  const ShellLayout l = ComputeShellLayout(
      kSize, Chrome(kSidebarWidth, false, /*focus_mode=*/true));
  EXPECT_EQ(l.page_rect, gfx::Rect(4, 0, 1276, 800));
  EXPECT_EQ(l.radius, 0.f);
  EXPECT_EQ(l.hot_zone, gfx::Rect(0, 0, 4, 800));
  EXPECT_FALSE(l.traffic_lights);
}

TEST(CluLayoutTest, ToolbarModeMovesTheCardUnderTheBand) {
  ChromeState chrome = Chrome();
  chrome.toolbar = true;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(214, 48, 1056, 742));
  chrome.sidebar_hidden = true;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(10, 48, 1260, 742));
  chrome.focus_mode = true;
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).page_rect,
            gfx::Rect(4, 0, 1276, 800));
  chrome.focus_mode = false;
  EXPECT_EQ(ComputeShellLayout(gfx::Size(400, 30), chrome).page_rect.height(),
            0);
}

TEST(CluLayoutTest, NarrowWindowClampsTheEffectiveWidth) {
  const ChromeState chrome = Chrome(400);
  const ShellLayout narrow = ComputeShellLayout(gfx::Size(700, 600), chrome);
  EXPECT_EQ(narrow.effective_width, 315);
  EXPECT_EQ(narrow.sidebar_rect.width(), 315);
  EXPECT_EQ(narrow.page_rect, gfx::Rect(315, 10, 375, 580));
  EXPECT_EQ(ComputeShellLayout(kSize, chrome).effective_width, 400);
  EXPECT_EQ(ComputeShellLayout(gfx::Size(kMinWindowWidth, 400), chrome)
                .effective_width,
            200);
}

TEST(CluLayoutTest, JunkStoredWidthFallsBackAndClamps) {
  EXPECT_EQ(StoredSidebarWidth(std::numeric_limits<double>::quiet_NaN()), 214);
  EXPECT_EQ(StoredSidebarWidth(std::numeric_limits<double>::infinity()), 214);
  EXPECT_EQ(StoredSidebarWidth(50), 164);
  EXPECT_EQ(StoredSidebarWidth(9000), 500);
  EXPECT_EQ(StoredSidebarWidth(321.6), 322);
  EXPECT_EQ(StoredSidebarWidth(-1e300), 164);
  EXPECT_EQ(EffectiveSidebarWidth(260, -5), 164);
}

TEST(CluLayoutTest, FullScreenKeepsTheTrafficSpacer) {
  const ShellLayout full =
      ComputeShellLayout(kSize, Chrome(kSidebarWidth, false, false, true));
  EXPECT_EQ(full.traffic_spacer, kTrafficSpacer);
  EXPECT_EQ(full.page_rect, gfx::Rect(214, 10, 1056, 780));
}

TEST(CluLayoutTest, JunkSizesNeverGiveNegativeRects) {
  for (const gfx::Size& size :
       {gfx::Size(-5, -5), gfx::Size(3, 3), gfx::Size(100, 0)}) {
    for (const ChromeState& chrome :
         {Chrome(), Chrome(kSidebarWidth, true), Chrome(kSidebarWidth, false, true)}) {
      const ShellLayout l = ComputeShellLayout(size, chrome);
      for (const gfx::Rect& r : {l.page_rect, l.sidebar_rect,
                                 l.hot_zone.value_or(gfx::Rect())}) {
        EXPECT_GE(r.x(), 0);
        EXPECT_GE(r.y(), 0);
        EXPECT_GE(r.width(), 0);
        EXPECT_GE(r.height(), 0);
      }
    }
  }
}

// The tween math with the 180 ms of tween.test.ts.
constexpr int kTestTweenMs = 180;

TEST(CluLayoutTest, SidebarDocksIn85MsAndHidesIn80) {
  EXPECT_EQ(kSidebarShowMs, 85);
  EXPECT_EQ(kSidebarHideMs, 80);
}

// Progress comes from (now - start) / ms at any moment, so a 120 Hz display draws a new card position every
// 8.3 ms where the old 16 ms ticks drew the same one twice.
TEST(CluLayoutTest, TweenProgressIsContinuousAndEndsOnTheTarget) {
  const gfx::Rect from(260, 10, 1010, 780);
  const gfx::Rect to(10, 10, 1260, 780);
  const SidebarAnim anim{.from = 10, .to = 260, .start_at_ms = 1000, .ms = kTestTweenMs};
  EXPECT_EQ(TweenProgress(anim, 999), 0);
  EXPECT_EQ(TweenProgress(anim, 1000), 0);
  // Two 120 Hz frames inside what was one 16 ms tick land on different progress.
  EXPECT_GT(TweenProgress(anim, 1016 + 8.33), TweenProgress(anim, 1016));
  EXPECT_NEAR(TweenProgress(anim, 1090), 1 - std::pow(0.5, 3), 1e-9);
  // Ease-out: progress rises on every 120 Hz frame. Rounded to whole DIPs, the last frames may land on the same x.
  double last = 0;
  int last_x = from.x();
  for (double now = 1000 + 1000.0 / 120; now < 1180; now += 1000.0 / 120) {
    const double p = TweenProgress(anim, now);
    EXPECT_GT(p, last) << now;
    last = p;
    const gfx::Rect frame = LerpRect(from, to, p);
    EXPECT_LE(frame.x(), last_x);
    last_x = frame.x();
  }
  EXPECT_EQ(TweenProgress(anim, 1180), 1);
  EXPECT_EQ(TweenProgress(anim, 99999), 1);
  EXPECT_EQ(LerpRect(from, to, TweenProgress(anim, 1180)), to);
  // Reduced motion (ms 0) and a junk clock land at once.
  EXPECT_EQ(TweenProgress(SidebarAnim{.start_at_ms = 1000, .ms = 0}, 0), 1);
  EXPECT_EQ(TweenProgress(anim, std::nan("")), 1);
}

// The Library's tween is exponential over kLibraryMs, as easeOutExp in tween.ts: half way by about 30 ms,
// 90% by about 100 ms, exactly on the target on its last tick, and still rising on every tick before it.
TEST(CluLayoutTest, LibraryTweenIsExponentialAndEndsOnTheTarget) {
  const SidebarAnim anim{.from = 214, .to = 417, .start_at_ms = 0, .ms = kLibraryMs, .exponential = true};
  EXPECT_EQ(CurveOf(anim), TweenCurve::kExp);
  EXPECT_EQ(CurveOf(SidebarAnim{.from = 417, .to = 214, .exponential = true}), TweenCurve::kExp);
  EXPECT_NEAR(TweenProgress(anim, 32),
              (1 - std::exp(-32.0 / kLibraryTauMs)) /
                  (1 - std::exp(-static_cast<double>(kLibraryMs) /
                                kLibraryTauMs)),
              1e-9);
  EXPECT_GT(TweenProgress(anim, 32), 0.5);
  EXPECT_GT(TweenProgress(anim, 96), 0.89);
  EXPECT_GT(EaseAt(32.0 / kLibraryMs, kLibraryMs, TweenCurve::kExp), EaseAt(32.0 / kLibraryMs, kLibraryMs));
  double last = 0;
  for (double now = 1000.0 / 120; now < kLibraryMs; now += 1000.0 / 120) {
    EXPECT_GT(TweenProgress(anim, now), last) << now;
    last = TweenProgress(anim, now);
  }
  EXPECT_EQ(TweenProgress(anim, kLibraryMs), 1);
}

// The hide moves the card edge 41% by 25 ms, 61% by 50, 88% by 63, all of it by 80; nearly even, where the dock
// eases out.
TEST(CluLayoutTest, HidingFollowsTheSampledCurve) {
  const SidebarAnim hide{.from = 260, .to = 10, .start_at_ms = 0, .ms = kSidebarHideMs};
  EXPECT_EQ(CurveOf(hide), TweenCurve::kHide);
  // The same samples the 16 ms ticks read, now any moment between them too.
  constexpr std::array<double, 5> expected = {0.2624, 0.466, 0.594, 0.88706, 1};
  for (int i = 1; i <= 5; ++i) {
    EXPECT_NEAR(TweenProgress(hide, i * 16), expected[static_cast<size_t>(i - 1)], 0.001) << i;
  }
  double last = 0;
  for (double now = 1000.0 / 120; now < kSidebarHideMs; now += 1000.0 / 120) {
    EXPECT_GT(TweenProgress(hide, now), last) << now;
    last = TweenProgress(hide, now);
  }
  // At 48 ms the hide has done about 59%, the dock's ease-out about 94%.
  EXPECT_LT(TweenProgress(hide, 48),
            EaseAt(48.0 / kSidebarHideMs, kSidebarHideMs) - 0.3);
  EXPECT_EQ(TweenProgress(hide, 0), 0);
}

// The downloads bubble hangs from the sidebar's downloads button only while the docked
// sidebar shows it; anything else hangs it from the card.
TEST(CluLayoutTest, TheDownloadsBubbleHangsFromTheButtonOnlyWhileItShows) {
  const ShellLayout docked = ComputeShellLayout(kSize, Chrome());
  const gfx::Rect button(176, 762, 28, 28);
  EXPECT_EQ(DownloadsButtonAnchor(docked, button, /*tweening=*/false), button);
  // No report, an empty rect, a rect outside the sidebar (over the card, junk), a running tween.
  EXPECT_EQ(DownloadsButtonAnchor(docked, std::nullopt, false), std::nullopt);
  EXPECT_EQ(DownloadsButtonAnchor(docked, gfx::Rect(176, 762, 0, 0), false),
            std::nullopt);
  EXPECT_EQ(DownloadsButtonAnchor(docked, gfx::Rect(600, 400, 28, 28), false),
            std::nullopt);
  EXPECT_EQ(DownloadsButtonAnchor(docked, gfx::Rect(200, 762, 28, 28), false),
            std::nullopt);
  EXPECT_EQ(DownloadsButtonAnchor(docked, gfx::Rect(-40, 762, 28, 28), false),
            std::nullopt);
  EXPECT_EQ(DownloadsButtonAnchor(docked, button, /*tweening=*/true),
            std::nullopt);
  // A hidden sidebar and focus mode show no button.
  EXPECT_EQ(DownloadsButtonAnchor(
                ComputeShellLayout(kSize, Chrome(kSidebarWidth, true)), button,
                false),
            std::nullopt);
  EXPECT_EQ(
      DownloadsButtonAnchor(
          ComputeShellLayout(kSize, Chrome(kSidebarWidth, false, true)), button,
          false),
      std::nullopt);
}

// A playing video in full screen fills its window edge to edge with square corners in every state the window
// was in, including a window under a camera housing (1728 by 1080, the menu bar's band above it) with macOS's bar
// shown. The window's own corners are the patched AppKit frame's (browser_native_widget_window_mac.mm).
TEST(CluLayoutTest, AVideoInFullScreenHasNoInsetCornerOrBand) {
  const gfx::Size under_housing(1728, 1080);
  for (const gfx::Size& size : {kSize, under_housing}) {
    for (int variant = 0; variant < 7; ++variant) {
      ChromeState chrome = Chrome(kSidebarWidth, /*sidebar_hidden=*/variant % 2 == 1);
      chrome.fullscreen = true;
      chrome.content_fullscreen = true;
      chrome.focus_mode = variant == 2;
      chrome.toolbar = variant == 3;
      chrome.dev_strip = variant == 4;
      chrome.sidebar_peeking = variant == 5;
      chrome.library_open = variant == 6;
      chrome.titlebar_reveal = 38;
      chrome.titlebar_cover = 72;
      const ShellLayout l = ComputeShellLayout(size, chrome);
      EXPECT_EQ(l.page_rect, gfx::Rect(size)) << variant;
      EXPECT_EQ(l.radius, 0.f) << variant;
      EXPECT_FALSE(l.hot_zone) << variant;
      EXPECT_FALSE(l.traffic_lights) << variant;
    }
  }
  // Leaving the page's full screen gives the card back exactly: inset, rounded, beside the sidebar.
  ChromeState chrome = Chrome(kSidebarWidth, /*sidebar_hidden=*/false);
  chrome.fullscreen = true;
  const ShellLayout back = ComputeShellLayout(kSize, chrome);
  EXPECT_EQ(back.page_rect, gfx::Rect(214, 10, 1056, 780));
  EXPECT_EQ(back.radius, 6.5f);
}

// The pill sits 2 x 24 in the middle of the 10 DIP gap, on the pane's vertical center; 24 x 2 for stacked panes;
// nothing for an empty area.
TEST(CluLayoutTest, SplitHandlePillCentersInTheGap) {
  EXPECT_EQ(SplitHandleRect(gfx::Size(10, 780), /*side_by_side=*/true),
            gfx::Rect(4, 378, 2, 24));
  EXPECT_EQ(SplitHandleRect(gfx::Size(1000, 10), /*side_by_side=*/false),
            gfx::Rect(488, 4, 24, 2));
  EXPECT_TRUE(SplitHandleRect(gfx::Size(0, 780), true).IsEmpty());
  EXPECT_TRUE(SplitHandleRect(gfx::Size(), false).IsEmpty());
}

}  // namespace
}  // namespace clu
