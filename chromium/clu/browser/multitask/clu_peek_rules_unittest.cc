// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_peek_rules.h"

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "url/gurl.h"

// The shouldPeek table on Chromium's inputs, the host rule and the card bounds.
namespace clu {
namespace {

PeekInput Click(PeekSource source, const char* from, const char* to) {
  PeekInput input;
  input.source = source;
  input.source_url = GURL(from);
  input.target_url = GURL(to);
  input.via = PeekVia::kNavigate;
  input.disposition = PeekDisposition::kCurrentTab;
  input.link_click = true;
  return input;
}

TEST(CluPeekRulesTest, HostsCompareAfterDroppingOneLeadingWww) {
  EXPECT_EQ(PeekHost(GURL("https://www.Example.com/a")), "example.com");
  EXPECT_EQ(PeekHost(GURL("https://www.www.example.com/")), "www.example.com");
  EXPECT_EQ(PeekHost(GURL("file:///tmp/a.html")), "");
  EXPECT_FALSE(HostsDiffer(GURL("https://www.example.com/a"),
                           GURL("https://example.com/b")));
  EXPECT_TRUE(HostsDiffer(GURL("https://mail.example.com/"),
                          GURL("https://docs.example.com/")));
  // The fixture server's pair is cross-site.
  EXPECT_TRUE(HostsDiffer(GURL("http://127.0.0.1:8000/links.html"),
                          GURL("http://localhost:8000/target.html")));
  EXPECT_FALSE(HostsDiffer(GURL("http://127.0.0.1:8000/a"),
                           GURL("http://127.0.0.1:9000/b")));
}

TEST(CluPeekRulesTest, ThePeekTable) {
  constexpr char kPinned[] = "http://127.0.0.1/links.html";
  constexpr char kOther[] = "http://localhost/target.html";
  constexpr char kSame[] = "http://127.0.0.1/target.html";

  // Pinned tab, cross-site link click: Peek.
  EXPECT_EQ(ShouldPeek(Click(PeekSource::kPinned, kPinned, kOther)),
            PeekDecision::kPeek);
  EXPECT_EQ(ShouldPeek(Click(PeekSource::kFavorite, kPinned, kOther)),
            PeekDecision::kPeek);
  // Pinned tab, same-site link click: navigate.
  EXPECT_EQ(ShouldPeek(Click(PeekSource::kPinned, kPinned, kSame)),
            PeekDecision::kChromium);
  // A normal tab's plain click navigates.
  EXPECT_EQ(ShouldPeek(Click(PeekSource::kNormal, kPinned, kOther)),
            PeekDecision::kChromium);

  // Pinned tab, cross-site form POST or GET form: navigate.
  PeekInput post = Click(PeekSource::kPinned, kPinned, kOther);
  post.post = true;
  EXPECT_EQ(ShouldPeek(post), PeekDecision::kChromium);
  PeekInput form = Click(PeekSource::kPinned, kPinned, kOther);
  form.form_submission = true;
  EXPECT_EQ(ShouldPeek(form), PeekDecision::kChromium);
  // A script redirect is no link click.
  PeekInput script = Click(PeekSource::kPinned, kPinned, kOther);
  script.link_click = false;
  EXPECT_EQ(ShouldPeek(script), PeekDecision::kChromium);

  // Shift-click in any tab: Peek, even to the same host.
  PeekInput shift = Click(PeekSource::kNormal, kPinned, kSame);
  shift.via = PeekVia::kOpenUrl;
  shift.disposition = PeekDisposition::kNewWindow;
  EXPECT_EQ(ShouldPeek(shift), PeekDecision::kPeek);
  // Cmd-click and Cmd+Shift-click keep their tabs.
  PeekInput cmd = shift;
  cmd.disposition = PeekDisposition::kBackgroundTab;
  EXPECT_EQ(ShouldPeek(cmd), PeekDecision::kChromium);
  cmd.disposition = PeekDisposition::kForegroundTab;
  EXPECT_EQ(ShouldPeek(cmd), PeekDecision::kChromium);
  // The context menu's Open Link in New Window (browser-initiated, with a
  // gesture) opens a window, from any tab and to any host.
  PeekInput menu = shift;
  menu.from_browser = true;
  EXPECT_EQ(ShouldPeek(menu), PeekDecision::kChromium);
  menu.source = PeekSource::kPinned;
  menu.target_url = GURL(kOther);
  EXPECT_EQ(ShouldPeek(menu), PeekDecision::kChromium);

  // target=_blank from a pinned tab to another host: Peek; to the same host or
  // from a normal tab: a tab.
  PeekInput blank = Click(PeekSource::kPinned, kPinned, kOther);
  blank.via = PeekVia::kNewContents;
  blank.disposition = PeekDisposition::kForegroundTab;
  EXPECT_EQ(ShouldPeek(blank), PeekDecision::kPeek);
  blank.target_url = GURL(kSame);
  EXPECT_EQ(ShouldPeek(blank), PeekDecision::kChromium);
  blank.target_url = GURL(kOther);
  blank.source = PeekSource::kNormal;
  EXPECT_EQ(ShouldPeek(blank), PeekDecision::kChromium);

  // A sized popup stays a popup.
  PeekInput sized = Click(PeekSource::kPinned, kPinned, kOther);
  sized.via = PeekVia::kNewContents;
  sized.disposition = PeekDisposition::kNewPopup;
  EXPECT_EQ(ShouldPeek(sized), PeekDecision::kChromium);
  sized.disposition = PeekDisposition::kNewWindow;
  sized.sized = true;
  EXPECT_EQ(ShouldPeek(sized), PeekDecision::kChromium);

  // javascript: and file: targets are never peeked.
  EXPECT_EQ(ShouldPeek(Click(PeekSource::kPinned, kPinned, "javascript:1")),
            PeekDecision::kChromium);
  PeekInput file = shift;
  file.target_url = GURL("file:///etc/hosts");
  EXPECT_EQ(ShouldPeek(file), PeekDecision::kChromium);
}

// Settings, Links: each switch off hands its links back to Chromium, and leaves
// the other kind alone.
TEST(CluPeekRulesTest, TheLinksSwitchesTurnEachKindOff) {
  constexpr char kPinned[] = "http://127.0.0.1/links.html";
  constexpr char kOther[] = "http://localhost/target.html";
  PeekInput click = Click(PeekSource::kPinned, kPinned, kOther);
  PeekInput shift = Click(PeekSource::kNormal, kPinned, kOther);
  shift.via = PeekVia::kOpenUrl;
  shift.disposition = PeekDisposition::kNewWindow;
  PeekInput blank = Click(PeekSource::kPinned, kPinned, kOther);
  blank.via = PeekVia::kNewContents;
  blank.disposition = PeekDisposition::kForegroundTab;

  click.peek_other_sites = false;
  blank.peek_other_sites = false;
  shift.peek_other_sites = false;
  EXPECT_EQ(ShouldPeek(click), PeekDecision::kChromium);
  EXPECT_EQ(ShouldPeek(blank), PeekDecision::kChromium);
  EXPECT_EQ(ShouldPeek(shift), PeekDecision::kPeek);

  click.peek_other_sites = blank.peek_other_sites = shift.peek_other_sites =
      true;
  shift.peek_on_shift_click = false;
  click.peek_on_shift_click = false;
  EXPECT_EQ(ShouldPeek(shift), PeekDecision::kChromium);
  EXPECT_EQ(ShouldPeek(click), PeekDecision::kPeek);
  PeekInput page_window = blank;
  page_window.disposition = PeekDisposition::kNewWindow;
  page_window.peek_on_shift_click = false;
  EXPECT_EQ(ShouldPeek(page_window), PeekDecision::kChromium);
}

TEST(CluPeekRulesTest, TheCardIsCenteredInThePageRect) {
  // 80.8% of 1000 is 808, under the 1100 cap. The card is 12 from the window's top and bottom: 2 inside a page card
  // inset 10, the whole page height for a page further down.
  EXPECT_EQ(PeekCardRect(gfx::Rect(200, 10, 1000, 780)),
            gfx::Rect(296, 12, 808, 776));
  EXPECT_EQ(PeekCardRect(gfx::Rect(200, 50, 1000, 700)),
            gfx::Rect(296, 50, 808, 700));
  // At a 1280 by 800 window (sidebar 213): 853 by 776.
  EXPECT_EQ(PeekCardRect(gfx::Rect(214, 10, 1056, 780)).size(),
            gfx::Size(853, 776));
  EXPECT_EQ(PeekCardRect(gfx::Rect(0, 0, 1000, 800)).y(), 12);
  // Wide pages cap at 1100.
  EXPECT_EQ(PeekCardRect(gfx::Rect(0, 0, 2000, 1000)).width(), 1100);
  // Tiny pages keep 360 by 240.
  const gfx::Rect tiny = PeekCardRect(gfx::Rect(0, 0, 200, 100));
  EXPECT_EQ(tiny.width(), 360);
  EXPECT_EQ(tiny.height(), 240);
}

TEST(CluPeekRulesTest, TheScrimKeepsThePeekWhileACaptureSelectsOnIt) {
  EXPECT_EQ(OverlayPeekCloseAction(PeekCloseFrom::kScrim, /*peek_open=*/false,
                                   /*capturing_peek_page=*/false),
            OverlayPeekClose::kNothing);
  EXPECT_EQ(OverlayPeekCloseAction(PeekCloseFrom::kScrim, /*peek_open=*/true,
                                   /*capturing_peek_page=*/false),
            OverlayPeekClose::kClose);
  // A drag begun beside the card reaches the scrim; the capture keeps its page.
  EXPECT_EQ(OverlayPeekCloseAction(PeekCloseFrom::kScrim, /*peek_open=*/true,
                                   /*capturing_peek_page=*/true),
            OverlayPeekClose::kKeepForCapture);
}

// Review of f-peek-capture: the rail's Close Peek is an explicit close, so it closes during a capture too (the
// capture ends with the page).
TEST(CluPeekRulesTest, TheRailCloseAlwaysClosesThePeek) {
  EXPECT_EQ(OverlayPeekCloseAction(PeekCloseFrom::kRail, /*peek_open=*/false,
                                   /*capturing_peek_page=*/false),
            OverlayPeekClose::kNothing);
  EXPECT_EQ(OverlayPeekCloseAction(PeekCloseFrom::kRail, /*peek_open=*/true,
                                   /*capturing_peek_page=*/false),
            OverlayPeekClose::kClose);
  EXPECT_EQ(OverlayPeekCloseAction(PeekCloseFrom::kRail, /*peek_open=*/true,
                                   /*capturing_peek_page=*/true),
            OverlayPeekClose::kClose);
}

// Review of f-peek-capture: a hover preview closes once the cursor leaves the link, unless a Capture selects on
// its page (the drag moves the cursor onto the card).
TEST(CluPeekRulesTest, AHoverPreviewStaysWhileACaptureSelectsOnIt) {
  EXPECT_FALSE(HoverPreviewClosesAt(gfx::Vector2d(0, 0), false));
  EXPECT_FALSE(HoverPreviewClosesAt(
      gfx::Vector2d(kHoverLinkReach, -kHoverLinkReach), false));
  EXPECT_TRUE(HoverPreviewClosesAt(gfx::Vector2d(kHoverLinkReach + 1, 0), false));
  EXPECT_TRUE(HoverPreviewClosesAt(gfx::Vector2d(0, -kHoverLinkReach - 1), false));
  EXPECT_TRUE(HoverPreviewClosesAt(gfx::Vector2d(-300, 0), false));
  EXPECT_FALSE(HoverPreviewClosesAt(gfx::Vector2d(-300, 0), true));
  EXPECT_FALSE(HoverPreviewClosesAt(gfx::Vector2d(100, 200), true));
}

// Once a Capture has selected on a hover preview, the watch measures from the
// card, so the preview stays while the pointer is on the card after the capture ends and closes once it leaves it.
TEST(CluPeekRulesTest, AfterACaptureAHoverPreviewMeasuresFromTheCard) {
  const gfx::Rect card(100, 50, 800, 600);
  EXPECT_FALSE(HoverPreviewLeftCard(card, card.CenterPoint()));
  EXPECT_FALSE(HoverPreviewLeftCard(card, gfx::Point(100, 50)));
  EXPECT_FALSE(HoverPreviewLeftCard(card, gfx::Point(899, 649)));
  EXPECT_FALSE(HoverPreviewLeftCard(
      card, gfx::Point(100 - kHoverLinkReach, 50 - kHoverLinkReach)));
  EXPECT_FALSE(HoverPreviewLeftCard(
      card, gfx::Point(899 + kHoverLinkReach - 1, 649 + kHoverLinkReach - 1)));
  EXPECT_TRUE(HoverPreviewLeftCard(card, gfx::Point(100 - kHoverLinkReach - 1, 300)));
  EXPECT_TRUE(HoverPreviewLeftCard(card, gfx::Point(500, 50 - kHoverLinkReach - 1)));
  EXPECT_TRUE(HoverPreviewLeftCard(card, gfx::Point(900 + kHoverLinkReach, 300)));
  EXPECT_TRUE(HoverPreviewLeftCard(card, gfx::Point(500, 650 + kHoverLinkReach)));
  EXPECT_TRUE(HoverPreviewLeftCard(card, gfx::Point(0, 0)));
  // No card (junk layout): any cursor away from the origin closes.
  EXPECT_TRUE(HoverPreviewLeftCard(gfx::Rect(), gfx::Point(500, 300)));
}

// Shift held over a link opens its hover preview over the link; the click that follows lands on the preview's scrim
// or card. That Shift press keeps the preview as the clicked Peek; a press without Shift, off the link, or on a Peek
// the user already clicked open does not.
TEST(CluPeekRulesTest, AShiftPressOnTheLinkKeepsItsHoverPreview) {
  const gfx::Point link(400, 300);
  EXPECT_TRUE(OnHoverLink(link, link));
  EXPECT_TRUE(OnHoverLink(link, gfx::Point(412, 288)));
  EXPECT_FALSE(OnHoverLink(link, gfx::Point(413, 300)));
  EXPECT_FALSE(OnHoverLink(link, gfx::Point(400, 287)));

  const auto keeps = [&](bool from_hover, bool left_button, bool shift, bool other_keys, const gfx::Point& cursor,
                          bool on_close) {
    return KeepsHoverPreview(from_hover, left_button, shift, other_keys, link, cursor, on_close);
  };
  EXPECT_TRUE(keeps(/*from_hover=*/true, /*left_button=*/true, /*shift=*/true, /*other_keys=*/false,
                    gfx::Point(405, 302), /*on_close=*/false));
  EXPECT_FALSE(keeps(true, true, /*shift=*/false, false, link, false));
  EXPECT_FALSE(keeps(true, true, true, false, gfx::Point(100, 300), false));
  EXPECT_FALSE(keeps(/*from_hover=*/false, true, true, false, link, false));
  // A link near the page's right edge can sit under the rail: Close Peek there still closes. Under Open as tab or
  // Open in split (still at opacity 0 for 108 ms) the caller passes on_close false, so the preview is kept.
  EXPECT_FALSE(keeps(true, true, true, false, link, /*on_close=*/true));
}

// Only the plain Shift+click is the click on the link: a right or middle button press with Shift (the context menu,
// Copy Link) and Control+Shift (the Mac context-menu click), Command+Shift or Option+Shift go to the page as before.
TEST(CluPeekRulesTest, AnotherButtonOrKeyWithShiftKeepsNoHoverPreview) {
  const gfx::Point link(400, 300);
  EXPECT_FALSE(KeepsHoverPreview(/*from_hover=*/true, /*left_button=*/false, /*shift=*/true, /*other_keys=*/false,
                                 link, link, /*on_close=*/false));
  EXPECT_FALSE(KeepsHoverPreview(/*from_hover=*/true, /*left_button=*/true, /*shift=*/true, /*other_keys=*/true,
                                 link, link, /*on_close=*/false));
  EXPECT_FALSE(KeepsHoverPreview(/*from_hover=*/true, /*left_button=*/false, /*shift=*/true, /*other_keys=*/true,
                                 link, link, /*on_close=*/false));
}

// The rail (Rail in PeekChrome.tsx): 13 right of the card, the first 34 button centered 24.25 below its top, three on
// a 43 pitch, pulled in to stay 4 inside a narrow window. Close Peek is the first button only.
TEST(CluPeekRulesTest, TheRailSitsRightOfTheCardInsideTheWindow) {
  const gfx::Rect card(100, 50, 800, 600);
  const gfx::Rect rail = PeekRailRect(card, 1280);
  EXPECT_EQ(rail.x(), 913);
  EXPECT_EQ(rail.width(), 34);
  EXPECT_EQ(rail.y(), 57);
  EXPECT_EQ(rail.bottom(), 178);
  EXPECT_TRUE(rail.Contains(gfx::Point(930, 74)));
  EXPECT_FALSE(card.Contains(rail.origin()));
  EXPECT_EQ(PeekRailRect(card, 920).x(), 920 - 34 - 4);

  const gfx::Rect close = PeekCloseButtonRect(card, 1280);
  EXPECT_EQ(close.x(), 913);
  EXPECT_EQ(close.width(), 34);
  EXPECT_EQ(close.y(), 57);
  EXPECT_EQ(close.bottom(), 92);
  EXPECT_TRUE(close.Contains(gfx::Point(930, 74)));
  // Open as tab (centered 43 lower) and Open in split are outside it.
  EXPECT_FALSE(close.Contains(gfx::Point(930, 117)));
  EXPECT_FALSE(close.Contains(gfx::Point(930, 160)));
  EXPECT_TRUE(rail.Contains(gfx::Point(930, 160)));
  EXPECT_EQ(PeekCloseButtonRect(card, 920).x(), 920 - 34 - 4);
}

TEST(CluPeekRulesTest, ASizedPopupKeepsThePeekItAnswersTo) {
  EXPECT_TRUE(PeekKeepsForPopup(PeekDisposition::kNewPopup, true));
  EXPECT_FALSE(PeekKeepsForPopup(PeekDisposition::kNewPopup, false));
  EXPECT_FALSE(PeekKeepsForPopup(PeekDisposition::kForegroundTab, true));
  EXPECT_FALSE(PeekKeepsForPopup(PeekDisposition::kNewWindow, false));
}

TEST(CluPeekRulesTest, EscGoesToThePageFirst) {
  const base::TimeTicks start = base::TimeTicks() + base::Seconds(100);
  PeekEscape esc;
  // The page sees the first Esc; left alone, it closes the Peek.
  EXPECT_FALSE(esc.Pressed(start, false, false));
  EXPECT_TRUE(esc.LeftByPage(false));

  // The page kept it (its own lightbox): a slow second Esc goes to the page again, a quick one closes the Peek.
  esc.Reset();
  EXPECT_FALSE(esc.Pressed(start, false, false));
  EXPECT_FALSE(esc.Pressed(start + base::Seconds(2), false, false));
  EXPECT_TRUE(esc.Pressed(start + base::Seconds(2) + base::Milliseconds(300), false, false));
  // Closing starts over.
  EXPECT_FALSE(esc.Pressed(start + base::Seconds(3), false, false));
}

TEST(CluPeekRulesTest, EscThatClosesADialogInThePageKeepsThePeek) {
  const base::TimeTicks start = base::TimeTicks() + base::Seconds(100);
  PeekEscape esc;
  EXPECT_FALSE(esc.Pressed(start, false, /*page_will_close=*/true));
  EXPECT_FALSE(esc.LeftByPage(false));
  // The dialog is gone: the next one closes the Peek.
  EXPECT_FALSE(esc.Pressed(start + base::Seconds(2), false, false));
  EXPECT_TRUE(esc.LeftByPage(false));
}

TEST(CluPeekRulesTest, AHeldEscIsOnePress) {
  const base::TimeTicks start = base::TimeTicks() + base::Seconds(100);
  PeekEscape esc;
  // A repeat of an Esc pressed before the Peek had the keys.
  EXPECT_FALSE(esc.Pressed(start, true, false));
  EXPECT_FALSE(esc.LeftByPage(true));
  // The page kept the press; its repeats, left alone, close nothing.
  EXPECT_FALSE(esc.Pressed(start, false, false));
  EXPECT_FALSE(esc.Pressed(start + base::Milliseconds(500), true, false));
  EXPECT_FALSE(esc.LeftByPage(true));
}

// A clicked Peek asks like a tab; a hover preview waits for the click that keeps it.
TEST(CluPeekRulesTest, OnlyAHoverPreviewHoldsACameraOrMicRequest) {
  EXPECT_EQ(MediaRequestInPeek(/*hover_preview=*/false), PeekMediaRequest::kAsk);
  EXPECT_EQ(MediaRequestInPeek(/*hover_preview=*/true),
            PeekMediaRequest::kHoldUntilKept);
}

// A window a hover preview's page opens would escape that hold, with an activation or
// without one. Only the browser's own UI opens one from a preview.
TEST(CluPeekRulesTest, AHoverPreviewOpensNoWindowThePageAskedFor) {
  EXPECT_FALSE(PeekMayOpenWindow(/*hover_preview=*/true, /*renderer_initiated=*/true));
  EXPECT_TRUE(PeekMayOpenWindow(/*hover_preview=*/true, /*renderer_initiated=*/false));
  EXPECT_TRUE(PeekMayOpenWindow(/*hover_preview=*/false, /*renderer_initiated=*/true));
  EXPECT_TRUE(PeekMayOpenWindow(/*hover_preview=*/false, /*renderer_initiated=*/false));
}

TEST(CluPeekRulesTest, APopupWithoutAGestureIsBlockedUnlessTheSiteMayOpenThem) {
  EXPECT_TRUE(PeekBlocksPopup(/*renderer_initiated=*/true, /*user_gesture=*/false, /*site_allowed=*/false));
  EXPECT_FALSE(PeekBlocksPopup(/*renderer_initiated=*/true, /*user_gesture=*/true, /*site_allowed=*/false));
  EXPECT_FALSE(PeekBlocksPopup(/*renderer_initiated=*/true, /*user_gesture=*/false, /*site_allowed=*/true));
  EXPECT_FALSE(PeekBlocksPopup(/*renderer_initiated=*/false, /*user_gesture=*/false, /*site_allowed=*/false));
}

}  // namespace
}  // namespace clu
